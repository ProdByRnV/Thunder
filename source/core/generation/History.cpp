#include "History.h"

#include "core/state/ShapeCurveState.h"
#include "core/state/StateIds.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace thunder::generation
{

namespace ids = state::ids;

namespace
{
juce::String toString (std::string_view text)
{
    return juce::String::fromUTF8 (text.data(), static_cast<int> (text.size()));
}

std::string_view groupId (params::Group group) noexcept
{
    for (const auto& def : params::kGroupDefs)
        if (def.group == group)
            return def.id;
    return {};
}

std::size_t audioBytes (const LayerSet& set) noexcept
{
    std::size_t bytes = 0;
    for (const auto& c : set.candidates)
        bytes += static_cast<std::size_t> (c->audio.getNumChannels()) *
                 static_cast<std::size_t> (c->audio.getNumSamples()) * sizeof (float);
    return bytes;
}

// The values of the parameters that `wanted` picks, one property each. With
// Shape's goes the drawn shape.
template<typename Wanted>
juce::ValueTree writeValues (const juce::Identifier& type, const params::ParamSnapshot& values, Wanted&& wanted)
{
    juce::ValueTree tree{type};
    for (const auto& def : params::kParamDefs)
        if (wanted (def))
            tree.setProperty (juce::Identifier (toString (def.id)), values.get (def.param), nullptr);
    if (wanted (params::paramDef (params::ParamId::shapeCustom)))
        if (const auto curve = state::shapeCurveToTree (values.shapeCurve); curve.isValid())
            tree.appendChild (curve, nullptr);
    return tree;
}

// Missing, unreadable or unknown values keep their defaults; the rest are
// brought into range.
params::ParamSnapshot readValues (const juce::ValueTree& tree)
{
    auto values = params::ParamSnapshot::defaults();
    for (const auto& def : params::kParamDefs)
        if (const auto* value = tree.getPropertyPointer (juce::Identifier (toString (def.id))))
            if (const auto v = static_cast<float> (*value); std::isfinite (v))
                values.values[params::toIndex (def.param)] = std::clamp (v, def.min, def.max);
    values.shapeCurve =
        state::shapeCurveFromTree (tree.getChildWithName (ids::shapeCurve)).value_or (params::ShapeCurve{});
    return values;
}

// What of `current` shapes a set: the key, and the modules it left alone.
bool shapes (const params::ParamDef& def, const Locks& locks) noexcept
{
    return def.group == params::Group::Key || (moduleIndex (def.group).has_value() && locks.isLocked (def.group));
}

juce::ValueTree writeSet (const LayerSet& set)
{
    juce::ValueTree tree{ids::generatedSet};
    writeSettings (set.settings, tree);
    tree.appendChild (writeValues (ids::generatedFrom, set.current,
                                   [&set] (const params::ParamDef& def) { return shapes (def, set.settings.locks); }),
                      nullptr);
    return tree;
}

std::shared_ptr<LayerSet> readSet (const juce::ValueTree& tree)
{
    const auto settings = readSettings (tree);
    if (!settings)
        return nullptr;

    auto set = std::make_shared<LayerSet>();
    set->settings = *settings;
    set->current = readValues (tree.getChildWithName (ids::generatedFrom));
    return set;
}
} // namespace

// ---- Saved settings
// --------------------------------------------------------------------------------------------------

juce::String locksToText (const Locks& locks)
{
    juce::StringArray names;
    for (const auto module : kModules)
        if (locks.isLocked (module))
            names.add (toString (groupId (module)));
    return names.joinIntoString (" ");
}

Locks locksFromText (const juce::String& text)
{
    Locks locks;
    const auto names = juce::StringArray::fromTokens (text, " ", {});
    for (const auto module : kModules)
        locks.set (module, names.contains (toString (groupId (module))));
    return locks;
}

void writeSettings (const SetSettings& settings, juce::ValueTree& tree)
{
    tree.setProperty (ids::generationSeed, static_cast<int> (settings.seed), nullptr);
    tree.setProperty (ids::generationIntensity, settings.intensity, nullptr);
    tree.setProperty (ids::generationLocks, locksToText (settings.locks), nullptr);
}

std::optional<SetSettings> readSettings (const juce::ValueTree& tree)
{
    const auto seed = seedFromText (tree.getProperty (ids::generationSeed).toString());
    if (!seed)
        return std::nullopt;

    SetSettings settings;
    settings.seed = *seed;
    if (const auto v = static_cast<float> (tree.getProperty (ids::generationIntensity, settings.intensity));
        std::isfinite (v))
        settings.intensity = std::clamp (v, 0.0f, 1.0f);
    settings.locks = locksFromText (tree.getProperty (ids::generationLocks).toString());
    return settings;
}

// ---- LayerSet
// --------------------------------------------------------------------------------------------------------

std::uint32_t newSetId() noexcept
{
    static std::atomic<std::uint32_t> last{0};
    return ++last;
}

double LayerSet::sampleRate() const noexcept
{
    return isInMemory() && candidates.front()->source != nullptr ? candidates.front()->source->sampleRate : 0.0;
}

bool LayerSet::fits (const params::ParamSnapshot& now) const noexcept
{
    // The drawn shape counts where it plays.
    if (settings.locks.isLocked (params::Group::Shape) && current.isOn (params::ParamId::shapeCustom) &&
        !(now.shapeCurve == current.shapeCurve))
        return false;

    return std::all_of (params::kParamDefs.begin(), params::kParamDefs.end(),
                        [&] (const params::ParamDef& def)
                        {
                            return !shapes (def, settings.locks) ||
                                   std::abs (now.get (def.param) - current.get (def.param)) <=
                                       1.0e-4f * (def.max - def.min);
                        });
}

// ---- History
// ---------------------------------------------------------------------------------------------------------

juce::String History::Step::describe() const
{
    if (set != nullptr)
        return "new layers (seed " + seedToText (set->settings.seed) + ")";
    return "applying " + (applied.name.isEmpty() ? juce::String ("a layer") : applied.name);
}

void History::push (Step step)
{
    steps.resize (done);
    steps.push_back (std::move (step));
    if (static_cast<int> (steps.size()) > kMaxSteps)
    {
        if (steps.front().set != nullptr)
            first = steps.front().set;
        steps.erase (steps.begin());
    }
    done = steps.size();
}

void History::add (std::shared_ptr<LayerSet> set)
{
    if (set == nullptr)
        return;
    push ({std::move (set), {}});
    forgetOldAudio();
}

void History::add (AppliedSound applied)
{
    push ({nullptr, std::move (applied)});
}

History::Step* History::toUndo() noexcept
{
    return done > 0 ? &steps[done - 1] : nullptr;
}

History::Step* History::toRedo() noexcept
{
    return done < steps.size() ? &steps[done] : nullptr;
}

void History::undo() noexcept
{
    if (done > 0)
        --done;
}

void History::redo() noexcept
{
    if (done < steps.size())
        ++done;
}

std::shared_ptr<LayerSet> History::getShown() const noexcept
{
    for (auto i = done; i > 0; --i)
        if (steps[i - 1].set != nullptr)
            return steps[i - 1].set;
    return first;
}

std::shared_ptr<LayerSet> History::find (std::uint32_t id) const noexcept
{
    if (first != nullptr && first->id == id)
        return first;
    for (const auto& step : steps)
        if (step.set != nullptr && step.set->id == id)
            return step.set;
    return nullptr;
}

void History::forgetOldAudio (std::size_t maxBytes)
{
    // Every set with how many steps it is from now.
    struct Kept
    {
        std::size_t distance;
        LayerSet* set;
    };
    std::vector<Kept> kept;
    if (first != nullptr)
        kept.push_back ({done, first.get()});
    for (std::size_t i = 0; i < steps.size(); ++i)
        if (steps[i].set != nullptr)
            kept.push_back ({i + 1 > done ? i + 1 - done : done - (i + 1), steps[i].set.get()});
    std::stable_sort (kept.begin(), kept.end(), [] (const Kept& a, const Kept& b) { return a.distance < b.distance; });

    const auto shown = getShown();
    auto total = shown != nullptr ? audioBytes (*shown) : 0;
    for (const auto& k : kept)
    {
        if (k.set == shown.get())
            continue;
        const auto bytes = audioBytes (*k.set);
        if (total + bytes > maxBytes)
            k.set->candidates.clear();
        else
            total += bytes;
    }
}

void History::writeTo (juce::ValueTree& parent) const
{
    parent.setProperty (ids::generationDone, static_cast<int> (done), nullptr);
    if (first != nullptr)
    {
        auto tree = writeSet (*first);
        tree.setProperty (ids::generatedFirst, true, nullptr);
        parent.appendChild (tree, nullptr);
    }

    for (const auto& step : steps)
    {
        if (step.set != nullptr)
        {
            parent.appendChild (writeSet (*step.set), nullptr);
            continue;
        }

        const auto& a = step.applied;
        const auto changed = [&a] (const params::ParamDef& def)
        { return moduleIndex (def.group).has_value() && !a.locks.isLocked (def.group); };
        juce::ValueTree tree{ids::appliedSound};
        tree.setProperty (ids::appliedName, a.name, nullptr);
        tree.setProperty (ids::generationLocks, locksToText (a.locks), nullptr);
        tree.appendChild (writeValues (ids::appliedBefore, a.before, changed), nullptr);
        tree.appendChild (writeValues (ids::appliedAfter, a.after, changed), nullptr);
        parent.appendChild (tree, nullptr);
    }
}

History History::readFrom (const juce::ValueTree& parent)
{
    History history;
    const auto savedDone = static_cast<int> (parent.getProperty (ids::generationDone, 0));
    auto position = 0;
    for (const auto& child : parent)
    {
        const auto isFirst = child.hasType (ids::generatedSet) && static_cast<bool> (child[ids::generatedFirst]);
        const auto wasDone = isFirst || position < savedDone;
        if (!isFirst)
            ++position;

        Step step;
        if (child.hasType (ids::generatedSet))
        {
            step.set = readSet (child);
            if (step.set == nullptr)
                continue;
        }
        else if (child.hasType (ids::appliedSound) && child.getChildWithName (ids::appliedBefore).isValid() &&
                 child.getChildWithName (ids::appliedAfter).isValid())
        {
            step.applied.name = child.getProperty (ids::appliedName).toString().substring (0, 64);
            step.applied.locks = locksFromText (child.getProperty (ids::generationLocks).toString());
            step.applied.before = readValues (child.getChildWithName (ids::appliedBefore));
            step.applied.after = readValues (child.getChildWithName (ids::appliedAfter));
        }
        else
        {
            continue;
        }

        if (isFirst)
        {
            history.first = step.set;
            continue;
        }
        if (history.getNumSteps() == kMaxSteps)
            break;
        history.steps.push_back (std::move (step));
        if (wasDone)
            history.done = history.steps.size();
    }
    return history;
}

} // namespace thunder::generation
