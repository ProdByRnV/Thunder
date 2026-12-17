// Candidate layers (PRD FR-GEN-003/004/009/010; ROADMAP T-1.3-01…03): whole
// bars of the source rendered in the background, tried out in time with the
// song, applied to the plugin and saved as WAV files.

#include "support/LayerRender.h"
#include "support/Realtime.h"
#include "support/TestHost.h"

#include "core/capture/CaptureNaming.h"
#include "core/generation/AuditionPlayer.h"
#include "core/generation/Candidate.h"
#include "core/generation/CandidateWorker.h"
#include "core/generation/SourceLoop.h"
#include "core/source/SourceLoader.h"
#include "core/source/SourceRef.h"
#include "core/state/UserSettings.h"
#include "plugin/ThunderProcessor.h"
#include "plugin/params/ParameterLayout.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <functional>
#include <set>
#include <string>

using namespace thunder;
using namespace thunder::generation;
using Catch::Matchers::WithinAbs;
using params::ParamId;
using Phase = CandidateWorker::Phase;

namespace
{
constexpr double kRate = 48000.0;

const test::Tune& tune()
{
    static const test::Tune t{{60, 63, 67, 70, 68, 67, 63, 62}, 0.5, 0.002, 0.2, 6};
    return t;
}

// `bars` bars of the tune at 120 BPM, as a finished source.
std::shared_ptr<source::SourceBuffer> makeSource (double bars = 2.0, double rate = kRate)
{
    auto s = std::make_shared<source::SourceBuffer>();
    s->audio = test::asStereo (test::playTune (tune(), rate, bars * 2.0));
    s->sampleRate = rate;
    s->name = "Tune.wav";
    source::finishSource (*s);
    return s;
}

std::shared_ptr<const SourceLoop> makeLoop (double bars = 2.0)
{
    auto loop = makeSourceLoop (*makeSource (bars), {}, kRate);
    REQUIRE (loop != nullptr);
    return loop;
}

GeneratedSound makeSound (std::uint32_t seed)
{
    static const auto melody = makeSource()->melody;
    Request r;
    r.melody = melody;
    r.seed = seed;
    return generation::generate (r);
}

// A candidate whose audio says where it is being read: the layer rises by 0.4
// over the loop from `from`; the melody is the negative of that.
std::shared_ptr<const Candidate> makeRamp (float from = 0.0f, int bars = 1, double songStart = 0.0, double rate = kRate)
{
    auto loop = std::make_shared<SourceLoop>();
    loop->sampleRate = rate;
    loop->bars = bars;
    loop->songStart = songStart;
    const auto frames = static_cast<int> (bars * 2.0 * rate);
    loop->audio.setSize (2, frames);
    auto c = std::make_shared<Candidate>();
    c->audio.setSize (2, frames);
    for (int ch = 0; ch < 2; ++ch)
        for (int i = 0; i < frames; ++i)
        {
            const auto v = from + 0.4f * static_cast<float> (i) / static_cast<float> (frames);
            c->audio.setSample (ch, i, v);
            loop->audio.setSample (ch, i, -v);
        }
    c->source = loop;
    return c;
}

TransportState songAt (double ppq, double bpm = 120.0)
{
    TransportState t;
    t.bpm = bpm;
    t.isPlaying = true;
    t.hasHostInfo = true;
    t.ppqPosition = ppq;
    t.ppqLastBarStart = std::floor (ppq / 4.0) * 4.0;
    return t;
}

// Plays `seconds` through the player over a live layer of 1 and dry signal of
// 0.5. Returns the layer (left), and the dry signal in `dry`.
std::vector<float> play (AuditionPlayer& player, TransportState& transport, double seconds,
                         std::vector<float>* dry = nullptr)
{
    constexpr int kChunk = 256;
    std::vector<float> out;
    const auto total = static_cast<int> (seconds * kRate);
    juce::AudioBuffer<float> layer (2, kChunk), melody (2, kChunk);
    for (int done = 0; done < total; done += kChunk)
    {
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < kChunk; ++i)
            {
                layer.setSample (ch, i, 1.0f);
                melody.setSample (ch, i, 0.5f);
            }
        if (player.begin (transport, kChunk))
            player.mixInto (layer.getArrayOfWritePointers(), melody.getArrayOfWritePointers(), kChunk);
        out.insert (out.end(), layer.getReadPointer (0), layer.getReadPointer (0) + kChunk);
        if (dry != nullptr)
            dry->insert (dry->end(), melody.getReadPointer (0), melody.getReadPointer (0) + kChunk);
        transport = transport.advancedBy (kChunk, kRate);
    }
    return out;
}

float largestStep (const std::vector<float>& s)
{
    auto step = 0.0f;
    for (std::size_t i = 1; i < s.size(); ++i)
        step = std::max (step, std::abs (s[i] - s[i - 1]));
    return step;
}

bool waitFor (const std::function<bool()>& condition)
{
    for (int i = 0; i < 12000 && !condition(); ++i)
        juce::Thread::sleep (10);
    return condition();
}

struct TempFolder
{
    juce::File folder = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("ThunderCandidateTests-" + juce::Uuid().toString());

    TempFolder() { folder.createDirectory(); }
    ~TempFolder() { folder.deleteRecursively(); }
};
} // namespace

// ---------------------------------------------------------------------------
// The source's loop
// ---------------------------------------------------------------------------

TEST_CASE ("A source becomes a loop of whole bars", "[unit][candidates]")
{
    const auto barsOf = [] (double seconds, double silence = 0.0)
    {
        source::SourceBuffer s;
        s.sampleRate = kRate;
        s.audio = test::asStereo (test::playTune (tune(), kRate, seconds));
        s.audio.setSize (2, s.audio.getNumSamples() + static_cast<int> (silence * kRate), true, true);
        const auto loop = makeSourceLoop (s, {}, kRate);
        REQUIRE (loop != nullptr);
        CHECK (loop->getNumFrames() == loop->bars * 96000); // 2 s a bar at 120 BPM
        CHECK (loop->audio.getNumChannels() == 2);
        return loop->bars;
    };

    CHECK (barsOf (8.0) == 4);
    CHECK (barsOf (7.99) == 4);      // an editor's rounding
    CHECK (barsOf (8.05, 1.0) == 4); // a short tail after the last bar, then silence
    CHECK (barsOf (9.0) == 5);       // real music in the fifth bar
    CHECK (barsOf (0.5) == 1);       // at least one
    CHECK (barsOf (70.0) == 16);     // at most 16
}

TEST_CASE ("A loop uses the capture's tempo, or the song's for a file", "[unit][candidates]")
{
    auto s = makeSource (2.0);
    const SongTempo song{90.0, 3, 4};

    const auto file = makeSourceLoop (*s, song, kRate);
    REQUIRE (file != nullptr);
    CHECK_THAT (file->bpm, WithinAbs (90.0, 1.0e-9));
    CHECK (file->timeSigNumerator == 3);
    CHECK (file->getNumFrames() == file->bars * 96000); // 3 beats at 90 BPM are 2 s
    CHECK_THAT (file->songStart, WithinAbs (0.0, 1.0e-9));

    s->fromCapture = true;
    s->bpm = 120.0;
    s->bars = 2;
    s->songStart = 12.0;
    const auto captured = makeSourceLoop (*s, song, 44100.0);
    REQUIRE (captured != nullptr);
    CHECK_THAT (captured->bpm, WithinAbs (120.0, 1.0e-9));
    CHECK (captured->timeSigNumerator == 4);
    CHECK (captured->bars == 2);
    CHECK (captured->getNumFrames() == 2 * 88200);
    CHECK_THAT (captured->songStart, WithinAbs (12.0, 1.0e-9));
    CHECK_THAT (captured->transportAt (88200).ppqPosition, WithinAbs (16.0, 1.0e-9));
    CHECK_THAT (captured->transportAt (88200).ppqLastBarStart, WithinAbs (16.0, 1.0e-9));
}

TEST_CASE ("A silent source makes no loop", "[unit][candidates]")
{
    source::SourceBuffer s;
    s.sampleRate = kRate;
    CHECK (makeSourceLoop (s, {}, kRate) == nullptr);
    s.audio.setSize (1, 96000);
    s.audio.clear();
    CHECK (makeSourceLoop (s, {}, kRate) == nullptr);
}

TEST_CASE ("Resampling keeps what fits and drops what doesn't", "[unit][candidates]")
{
    const auto levelAfter = [] (double hz, double from, double to)
    {
        juce::AudioBuffer<float> in (1, static_cast<int> (from));
        const auto tone = test::sine (hz, from, 1.0, 0.5f);
        in.copyFrom (0, 0, tone.data(), in.getNumSamples());
        const auto out = resample (in, from, to, 0.0, static_cast<int> (to));
        auto sum = 0.0;
        const auto a = out.getNumSamples() / 4, b = 3 * out.getNumSamples() / 4;
        for (int i = a; i < b; ++i)
            sum += static_cast<double> (out.getSample (0, i)) * static_cast<double> (out.getSample (0, i));
        return 10.0 * std::log10 (2.0 * sum / (b - a) / 0.25 + 1.0e-12);
    };

    CHECK_THAT (levelAfter (1000.0, 44100.0, 48000.0), WithinAbs (0.0, 0.05));
    CHECK_THAT (levelAfter (15000.0, 44100.0, 48000.0), WithinAbs (0.0, 0.1));
    CHECK_THAT (levelAfter (1000.0, 96000.0, 44100.0), WithinAbs (0.0, 0.05));
    CHECK (levelAfter (30000.0, 96000.0, 44100.0) < -60.0);

    // In the right place: an impulse stays where it was in time.
    juce::AudioBuffer<float> click (1, 44100);
    click.clear();
    click.setSample (0, 22050, 1.0f);
    const auto out = resample (click, 44100.0, 48000.0, 0.0, 48000);
    auto peak = 0;
    for (int i = 0; i < out.getNumSamples(); ++i)
        if (std::abs (out.getSample (0, i)) > std::abs (out.getSample (0, peak)))
            peak = i;
    CHECK (peak == 24000);
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------

TEST_CASE ("A candidate is a loop of the source's length that repeats without a click", "[unit][candidates]")
{
    const auto loop = makeLoop();
    for (const auto seed : {1u, 2u, 3u, 4u, 5u, 6u})
    {
        const auto sound = makeSound (seed);
        INFO (sound.character << " " << seed);
        const auto c = renderCandidate (sound, {}, loop, params::Quality::Standard);
        REQUIRE (c != nullptr);
        REQUIRE (c->audio.getNumSamples() == loop->getNumFrames());
        CHECK (c->peaks.size() == Candidate::kPeakCount);

        const auto* data = c->audio.getReadPointer (0);
        const std::vector<float> s (data, data + c->audio.getNumSamples());
        REQUIRE (test::allFinite (s));
        CHECK (c->audio.getRMSLevel (0, 0, c->audio.getNumSamples()) > 0.001f);
        CHECK (c->audio.getMagnitude (0, c->audio.getNumSamples()) <= 0.967f); // −0.3 dBFS

        // The step from the last sample to the first is one the layer makes anyway.
        CHECK (std::abs (s.front() - s.back()) <= largestStep (s));
    }
}

TEST_CASE ("The same sound and source give the same candidate", "[unit][candidates]")
{
    const auto loop = makeLoop (1.0);
    const auto sound = makeSound (7);
    const auto a = renderCandidate (sound, {}, loop, params::Quality::Standard);
    const auto b = renderCandidate (sound, {}, loop, params::Quality::Standard);
    REQUIRE (a != nullptr);
    REQUIRE (b != nullptr);
    auto same = true;
    for (int i = 0; i < a->audio.getNumSamples(); ++i)
        same = same && juce::exactlyEqual (a->audio.getSample (0, i), b->audio.getSample (0, i)) &&
               juce::exactlyEqual (a->audio.getSample (1, i), b->audio.getSample (1, i));
    CHECK (same);
}

TEST_CASE ("Candidates are rendered at unity level without the performance controls", "[unit][candidates]")
{
    auto sound = makeSound (3);
    sound.sound.set (ParamId::outputGain, -12.0f);
    sound.sound.set (ParamId::layerLevel, 6.0f);
    sound.sound.set (ParamId::stormAmount, 80.0f);
    sound.sound.set (ParamId::strikeClap, 1.0f);
    const auto s = renderSettings (sound);
    CHECK (s.getChoice<params::OutputMode> (ParamId::outputMode) == params::OutputMode::LayerOnly);
    for (const auto id : {ParamId::outputGain, ParamId::layerLevel, ParamId::stormAmount, ParamId::strikeClap})
        CHECK_THAT (s.get (id), WithinAbs (0.0, 1.0e-6));
    CHECK_THAT (s.get (ParamId::spaceMix), WithinAbs (sound.sound.get (ParamId::spaceMix), 1.0e-6));
}

// ---------------------------------------------------------------------------
// The worker
// ---------------------------------------------------------------------------

TEST_CASE ("The worker makes a set of different candidates", "[unit][candidates]")
{
    CandidateWorker worker;
    CandidateWorker::Job job;
    job.source = makeSource (1.0);
    job.request.seed = 48213;
    worker.generate (job);
    CHECK (worker.getStatus().phase == Phase::Rendering);
    CHECK (worker.getStatus().slots.size() == 4);

    auto last = 0.0f;
    auto rising = true;
    REQUIRE (waitFor (
        [&]
        {
            const auto s = worker.getStatus();
            rising = rising && s.progress >= last;
            last = s.progress;
            return s.phase != Phase::Rendering;
        }));
    CHECK (rising);

    const auto status = worker.getStatus();
    REQUIRE (status.phase == Phase::Ready);
    CHECK_THAT (status.progress, WithinAbs (1.0, 1.0e-6));
    std::set<juce::String> characters;
    for (const auto& slot : status.slots)
    {
        REQUIRE (slot.candidate != nullptr);
        CHECK (slot.candidate->audio.getNumSamples() == 96000);
        CHECK (slot.candidate->source == status.slots.front().candidate->source); // one copy of the melody
        characters.insert (slot.candidate->sound.character);
    }
    CHECK (characters.size() == 4);
    CHECK (status.slots.front().candidate->sound.seed == 48213);
}

TEST_CASE ("Cancelling or failing keeps the last complete set", "[unit][candidates]")
{
    CandidateWorker worker;
    CandidateWorker::Job job;
    worker.generate (job);
    CHECK (worker.getStatus().phase == Phase::Failed);
    CHECK (worker.getStatus().failure == CandidateWorker::Failure::NoSource);
    CHECK (CandidateWorker::describe (worker.getStatus().failure).isNotEmpty());

    job.source = makeSource (1.0);
    job.count = 1;
    worker.generate (job);
    REQUIRE (waitFor ([&] { return worker.getStatus().phase == Phase::Ready; }));
    const auto first = worker.getStatus().slots.front().candidate;

    auto longer = job;
    longer.source = makeSource (16.0);
    longer.count = 4;
    worker.generate (longer);
    CHECK (worker.getStatus().slots.size() == 4);
    worker.cancel();
    CHECK (worker.getStatus().phase == Phase::Ready); // at once, not when the threads notice
    REQUIRE (worker.getStatus().slots.size() == 1);
    CHECK (worker.getStatus().slots.front().candidate == first);

    auto silent = std::make_shared<source::SourceBuffer>();
    silent->sampleRate = kRate;
    silent->audio.setSize (2, 96000);
    silent->audio.clear();
    job.source = silent;
    worker.generate (job);
    REQUIRE (waitFor ([&] { return worker.getStatus().phase == Phase::Failed; }));
    CHECK (worker.getStatus().failure == CandidateWorker::Failure::SilentSource);
    REQUIRE (worker.getStatus().slots.size() == 1);
    CHECK (worker.getStatus().slots.front().candidate == first);
}

TEST_CASE ("A newer request replaces the one running", "[unit][candidates]")
{
    CandidateWorker worker;
    CandidateWorker::Job job;
    job.source = makeSource (1.0);
    job.count = 2;
    for (std::uint32_t seed = 100; seed < 110; ++seed)
    {
        job.request.seed = seed;
        worker.generate (job);
        juce::Thread::sleep (5);
    }
    REQUIRE (waitFor ([&] { return worker.getStatus().phase == Phase::Ready; }));
    CHECK (worker.getStatus().slots.front().candidate->sound.seed == 109);

    worker.generate (job); // destroyed while it works: no hang, no crash
}

TEST_CASE ("Candidates follow the DAW's sample rate", "[unit][candidates]")
{
    CandidateWorker worker;
    worker.renderAgainAt (44100.0); // nothing to do
    CHECK (worker.getStatus().phase == Phase::Idle);

    CandidateWorker::Job job;
    job.source = makeSource (1.0);
    job.count = 1;
    worker.generate (job);
    REQUIRE (waitFor ([&] { return worker.getStatus().phase == Phase::Ready; }));
    const auto first = worker.getStatus().slots.front().candidate;
    worker.renderAgainAt (kRate);
    CHECK (worker.getStatus().slots.front().candidate == first);

    worker.renderAgainAt (44100.0);
    worker.renderAgainAt (kRate); // and back at once, as around an export
    CHECK (worker.getStatus().phase == Phase::Ready);
    CHECK (worker.getStatus().slots.front().candidate == first);

    worker.renderAgainAt (44100.0);
    REQUIRE (waitFor ([&] { return worker.getStatus().phase == Phase::Ready; }));
    const auto second = worker.getStatus().slots.front().candidate;
    CHECK (second->audio.getNumSamples() == 88200);
    CHECK (second->sound.sound.values == first->sound.sound.values);
}

// ---------------------------------------------------------------------------
// Auditioning
// ---------------------------------------------------------------------------

TEST_CASE ("An auditioned candidate is in time with the song", "[unit][candidates]")
{
    AuditionPlayer player;
    player.prepare (kRate, 256);
    const auto c = makeRamp (0.1f, 2, 8.0); // two bars, captured from bar 3
    player.play (c);

    // Bar 6 is its second bar.
    auto song = songAt (20.0);
    std::vector<float> dry;
    const auto out = play (player, song, 1.0, &dry);
    auto inTime = true;
    for (std::size_t i = 480; i < out.size(); ++i)
    {
        const auto expected = c->audio.getSample (0, 96000 + static_cast<int> (i));
        inTime = inTime && std::abs (out[i] - expected) < 1.0e-5f && std::abs (dry[i] + expected) < 1.0e-5f;
    }
    CHECK (inTime);

    // The fade in from the live layer takes 10 ms and has no step.
    const std::vector<float> start (out.begin(), out.begin() + 600);
    CHECK_THAT (start.front(), WithinAbs (1.0, 0.01));
    CHECK (largestStep (start) < 0.01f);

    // The song jumps: so does it, with a crossfade.
    song = songAt (40.5);
    const auto jumped = play (player, song, 0.5);
    CHECK_THAT (jumped[4800], WithinAbs (c->audio.getSample (0, 12000 + 4800), 1.0e-5));
    CHECK (largestStep (jumped) < 0.01f);

    // A host that rounds its position doesn't disturb it.
    song = songAt (48.0);
    play (player, song, 0.5);
    song.ppqPosition += 0.004;
    const auto rounded = play (player, song, 0.5);
    CHECK (largestStep (rounded) < 1.0e-4f);
}

TEST_CASE ("With the song stopped or at another tempo a candidate loops by itself", "[unit][candidates]")
{
    for (const auto playing : {false, true})
    {
        AuditionPlayer player;
        player.prepare (kRate, 256);
        const auto c = makeRamp (0.1f, 1);
        player.play (c);
        auto song = songAt (3.0, 97.0);
        song.isPlaying = playing;
        const auto out = play (player, song, 2.5);
        CHECK_THAT (out[48000], WithinAbs (c->audio.getSample (0, 48000), 1.0e-5));
        CHECK_THAT (out[96000 + 12000], WithinAbs (c->audio.getSample (0, 12000), 1.0e-5)); // round again
        CHECK (player.getPosition() > 0.0f);

        // The song at its tempo puts it in time.
        song = songAt (2.0);
        const auto synced = play (player, song, 0.25);
        CHECK_THAT (synced[4800], WithinAbs (c->audio.getSample (0, 48000 + 4800), 1.0e-5));
    }
}

TEST_CASE ("Switching candidates is instant, keeps the place and never clicks", "[unit][candidates]")
{
    AuditionPlayer player;
    player.prepare (kRate, 256);
    const auto a = makeRamp (0.0f), b = makeRamp (0.3f);
    TransportState stopped;
    player.play (a);
    play (player, stopped, 0.5);
    player.play (b);
    CHECK (player.getPlaying() == b);
    const auto out = play (player, stopped, 0.1);
    CHECK_THAT (out[480], WithinAbs (b->audio.getSample (0, 24064 + 480), 0.001)); // 24064 = 94 chunks of 256
    CHECK (largestStep (out) < 0.01f);

    // Faster than it can fade: the last one wins.
    for (int i = 0; i < 20; ++i)
    {
        player.play (a);
        player.play (b);
        play (player, stopped, 0.006);
    }
    play (player, stopped, 0.05);
    CHECK (play (player, stopped, 0.01).back() > 0.29f);

    // Back to the live layer, and the candidates are freed.
    player.stop();
    const auto back = play (player, stopped, 0.1);
    CHECK (largestStep (back) < 0.01f);
    CHECK_THAT (back.back(), WithinAbs (1.0, 1.0e-6));
    CHECK (player.getPosition() < 0.0f);
    player.collectGarbage();
    CHECK (a.use_count() == 1);
    CHECK (b.use_count() == 1);
}

TEST_CASE ("Exports and other sample rates play the live layer", "[unit][candidates]")
{
    AuditionPlayer player;
    player.prepare (kRate, 256);
    TransportState stopped;

    player.play (makeRamp (0.1f, 1, 0.0, 44100.0));
    CHECK (largestStep (play (player, stopped, 0.1)) < 1.0e-9f);

    player.play (makeRamp (0.1f));
    play (player, stopped, 0.1);
    player.setOfflineRender (true);
    const auto exported = play (player, stopped, 0.1);
    CHECK_THAT (exported.front(), WithinAbs (1.0, 1.0e-9));
    CHECK (largestStep (exported) < 1.0e-9f);
    player.setOfflineRender (false);
    CHECK (play (player, stopped, 0.1).back() < 0.5f);
}

TEST_CASE ("Auditioning does not allocate or block", "[realtime][candidates]")
{
    auto engine = std::make_unique<ThunderEngine>();
    engine->prepare (kRate);
    auto& player = engine->getAudition();
    const std::vector<std::shared_ptr<const Candidate>> all{makeRamp (0.0f), makeRamp (0.2f), nullptr};
    juce::AudioBuffer<float> audio (2, 512);
    const auto settings = params::ParamSnapshot::defaults();
    test::RealtimeReport total;
    for (int round = 0; round < 30; ++round)
    {
        player.play (all[static_cast<std::size_t> (round) % all.size()]);
        player.setSolo (round % 2 == 0);
        audio.clear();
        auto* const* channels = audio.getArrayOfWritePointers();
        const auto transport = songAt (round * 1.5);
        const auto report = test::runInRealtimeSection ([&] { engine->process (channels, 512, transport, settings); });
        total.allocations += report.allocations;
        total.deallocations += report.deallocations;
    }
    CHECK (total.allocations == 0);
    CHECK (total.deallocations == 0);
}

// ---------------------------------------------------------------------------
// In the plugin
// ---------------------------------------------------------------------------

namespace
{
// A plugin with a dropped two-bar source and one set of candidates.
struct Session
{
    TempFolder temp;
    test::TestPlayHead head;
    ThunderProcessor processor;
    std::vector<std::shared_ptr<const Candidate>> candidates;

    explicit Session (const Locks& locks = {}, int count = 1)
    {
        processor.setSettingsFile (temp.folder.getChildFile ("Settings.xml"));
        auto settings = state::UserSettings::load (processor.getSettingsFile());
        settings.capturesFolder = temp.folder.getChildFile ("Captures");
        settings.save (processor.getSettingsFile());

        const auto file = temp.folder.getChildFile ("Tune.wav");
        {
            std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
            auto writer = capture::createWavWriter (stream, kRate, capture::CaptureFormat::Float32);
            REQUIRE (writer != nullptr);
            const auto audio = test::asStereo (test::playTune (tune(), kRate, 4.0));
            REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()));
        }

        head.playing = false;
        processor.setPlayHead (&head);
        processor.prepareToPlay (kRate, 512);
        processor.loadSourceFile (file);
        REQUIRE (waitFor ([&] { return processor.getAnalysisWorker().getSourceStatus().buffer != nullptr; }));

        processor.getWorkbench().setSeed (321);
        for (const auto module : kModules)
            processor.getWorkbench().setLocked (module, locks.isLocked (module));
        processor.generateCandidates (count);
        REQUIRE (waitFor ([&] { return processor.getWorkbench().getStatus().phase == Phase::Ready; }));
        for (const auto& slot : processor.getWorkbench().getStatus().slots)
            candidates.push_back (slot.candidate);
    }

    void set (ParamId id, float value)
    {
        setParameterThroughHost (processor.getValueTreeState(), params::paramDef (id), value);
    }

    float get (ParamId id)
    {
        const std::string name (params::paramDef (id).id);
        return processor.getValueTreeState().getRawParameterValue (name)->load();
    }

    // The source's loop played by the DAW over and over; returns the output.
    juce::AudioBuffer<float> playSourceLoop (double seconds, bool withInput = true)
    {
        const auto& loop = candidates.front()->source->audio;
        constexpr int kBlock = 480;
        const auto total = static_cast<int> (seconds * kRate);
        juce::AudioBuffer<float> out (2, total), block (2, kBlock);
        juce::MidiBuffer midi;
        head.playing = true;
        for (int done = 0; done < total; done += kBlock)
        {
            const auto position = done % loop.getNumSamples();
            head.ppq = position / 24000.0;
            block.clear();
            for (int ch = 0; ch < 2 && withInput; ++ch)
                block.copyFrom (ch, 0, loop, ch, position, kBlock);
            processor.processBlock (block, midi);
            for (int ch = 0; ch < 2; ++ch)
                out.copyFrom (ch, done, block, ch, 0, kBlock);
        }
        return out;
    }
};

// How far apart two signals are (left channel), in dB relative to the first.
double differenceDb (const juce::AudioBuffer<float>& a, int aStart, const juce::AudioBuffer<float>& b, int bStart,
                     int count, float gain = 1.0f)
{
    auto difference = 0.0, level = 1.0e-12;
    for (int i = 0; i < count; ++i)
    {
        const auto x = static_cast<double> (a.getSample (0, aStart + i));
        const auto d = x - static_cast<double> (gain * b.getSample (0, bStart + i));
        difference += d * d;
        level += x * x;
    }
    return 10.0 * std::log10 (difference / level + 1.0e-12);
}
} // namespace

TEST_CASE ("What is auditioned is what applying gives", "[unit][candidates][plugin]")
{
    Session s ({}, 2);
    const auto& c = s.candidates.front();
    const auto frames = c->audio.getNumSamples();
    const auto latency = s.processor.getLatencySamples();

    // Solo: exactly the candidate, where the song is, one latency later, even
    // though nothing plays into Thunder.
    s.processor.getAudition().setSolo (true);
    s.processor.auditionCandidate (c);
    const auto tried = s.playSourceLoop (4.0, false);
    CHECK (differenceDb (tried, 48000 + latency, c->audio, 48000, 96000) < -80.0);

    // In context its melody plays too (the limiter may touch the peaks).
    s.processor.getAudition().setSolo (false);
    const auto inContext = s.playSourceLoop (4.0, false);
    juce::AudioBuffer<float> both (c->audio);
    for (int ch = 0; ch < 2; ++ch)
        both.addFrom (ch, 0, c->source->audio, ch, 0, frames);
    CHECK (differenceDb (inContext, 48000 + latency, both, 48000, 96000) < -40.0);

    // Nothing in the project changes until it is applied ...
    CHECK_FALSE (s.processor.getPresetManager().isModified());
    s.processor.applyCandidate (*c);
    CHECK (s.processor.getPresetManager().isModified());
    CHECK (s.processor.getAudition().getPlaying() == nullptr);
    for (const auto& def : params::kParamDefs)
    {
        INFO (std::string (def.id));
        CHECK_THAT (s.get (def.param),
                    WithinAbs (c->sound.sound.get (def.param), 1.0e-3 + 1.0e-4 * std::abs (def.max)));
    }

    // ... and then the live layer sounds like it: the same level once settled.
    s.set (ParamId::outputMode, static_cast<float> (params::enumIndex (params::OutputMode::LayerOnly)));
    const auto live = s.playSourceLoop (20.0);
    const auto level = [&] (const juce::AudioBuffer<float>& a, int from)
    { return juce::Decibels::gainToDecibels (a.getRMSLevel (0, from, frames)); };
    CHECK_THAT (level (live, live.getNumSamples() - frames), WithinAbs (level (c->audio, 0), 1.0));
}

TEST_CASE ("Layer Level and Output Gain work on an auditioned candidate", "[unit][candidates][plugin]")
{
    Session s;
    const auto& c = s.candidates.front();
    s.processor.getAudition().setSolo (true);
    s.processor.auditionCandidate (c);
    s.set (ParamId::layerLevel, -4.0f);
    s.set (ParamId::outputGain, -2.0f);
    const auto out = s.playSourceLoop (4.0, false);
    CHECK (differenceDb (out, 48000 + s.processor.getLatencySamples(), c->audio, 48000, 96000,
                         juce::Decibels::decibelsToGain (-6.0f)) < -80.0);
}

TEST_CASE ("Applying leaves locked modules and the user's own controls alone", "[unit][candidates][plugin]")
{
    Locks locks;
    locks.set (params::Group::Tone, true);
    locks.set (params::Group::Space, true);
    Session s (locks);

    // Changed after the candidate was made: still the user's.
    s.set (ParamId::hpFreq, 777.0f);
    s.set (ParamId::spaceDecay, 12.0f);
    s.set (ParamId::mix, 35.0f);
    s.set (ParamId::layerLevel, -3.0f);
    s.set (ParamId::keyRoot, 5.0f);
    s.set (ParamId::stormAmount, 25.0f);
    s.processor.applyCandidate (*s.candidates.front());

    CHECK_THAT (s.get (ParamId::hpFreq), WithinAbs (777.0, 0.5));
    CHECK_THAT (s.get (ParamId::spaceDecay), WithinAbs (12.0, 0.01));
    CHECK_THAT (s.get (ParamId::mix), WithinAbs (35.0, 0.01));
    CHECK_THAT (s.get (ParamId::layerLevel), WithinAbs (-3.0, 0.01));
    CHECK_THAT (s.get (ParamId::keyRoot), WithinAbs (5.0, 0.01));
    CHECK_THAT (s.get (ParamId::stormAmount), WithinAbs (25.0, 0.01));
}

TEST_CASE ("A candidate is saved as a WAV to drag into the DAW", "[unit][candidates][plugin]")
{
    using ExportPhase = CandidateWorker::ExportPhase;
    Session s;
    const auto& c = s.candidates.front();
    CHECK (s.processor.getCandidateExport (c).phase == ExportPhase::None);
    const auto save = [&]
    {
        s.processor.exportCandidate (c);
        REQUIRE (waitFor ([&] { return s.processor.getCandidateExport (c).phase != ExportPhase::Writing; }));
        REQUIRE (s.processor.getCandidateExport (c).phase == ExportPhase::Ready);
        return s.processor.getCandidateExport (c).file;
    };

    s.set (ParamId::layerLevel, -6.0f);
    const auto file = save();
    CHECK (file.existsAsFile());
    CHECK (file.getParentDirectory() == s.processor.getCapturesFolder());
    const auto name = capture::sanitiseForFileName (c->sound.character + " " + seedToText (c->sound.seed));
    CHECK (file.getFileName().startsWith ("Thunder_" + name + "_C-min_120bpm_2bars_"));
    {
        const auto loaded = source::loadFile (file);
        REQUIRE (loaded.buffer != nullptr);
        REQUIRE (loaded.buffer->audio.getNumSamples() == c->audio.getNumSamples());
        CHECK (differenceDb (loaded.buffer->audio, 0, c->audio, 0, c->audio.getNumSamples(),
                             juce::Decibels::decibelsToGain (-6.0f)) < -80.0);
    }

    // The same again is the same file; at another level, or gone, a new one.
    CHECK (save() == file);
    CHECK (file.getParentDirectory().getNumberOfChildFiles (juce::File::findFiles) == 1);
    s.set (ParamId::layerLevel, 12.0f);
    s.set (ParamId::outputGain, 24.0f);
    const auto loud = save();
    CHECK (loud != file);
    {
        const auto loaded = source::loadFile (loud);
        REQUIRE (loaded.buffer != nullptr);
        CHECK_THAT (loaded.buffer->audio.getMagnitude (0, loaded.buffer->audio.getNumSamples()),
                    WithinAbs (juce::Decibels::decibelsToGain (-0.3f), 0.001));
    }
    REQUIRE (loud.deleteFile());
    CHECK (save().existsAsFile());
}

TEST_CASE ("A captures folder that can't be used fails the save, nothing else", "[unit][candidates]")
{
    TempFolder temp;
    const auto blocker = temp.folder.getChildFile ("file");
    REQUIRE (blocker.replaceWithText ("not a folder"));
    const auto loop = makeLoop (1.0);
    const auto c = renderCandidate (makeSound (1), {}, loop, params::Quality::Eco);
    REQUIRE (c != nullptr);
    CHECK (exportCandidate (*c, {blocker.getChildFile ("sub"), capture::CaptureFormat::Int24, 0.0f}) == juce::File());
}

TEST_CASE ("A source remembers where in the song it was captured", "[unit][candidates][capture][state]")
{
    capture::CaptureController controller;
    controller.prepare (kRate, 100);
    controller.allocateQueue();
    controller.arm (1, capture::CaptureSource::Input);
    controller.handleRequests();
    const std::vector<float> silence (256, 0.0f);
    const float* channels[] = {silence.data(), silence.data()};
    const auto settings = params::ParamSnapshot::defaults();
    auto song = songAt (9.99831); // the next bar line falls between two samples
    for (int i = 0; i < 400; ++i)
    {
        controller.process (channels, channels, channels, 256, song, settings);
        song = song.advancedBy (256, kRate);
    }
    capture::CaptureBlock block;
    REQUIRE (controller.getQueue().pop (&block, 1) == 1);
    REQUIRE (block.kind == capture::CaptureBlock::Kind::Start);
    CHECK_THAT (block.start.songStart, WithinAbs (12.0, 1.0e-9));

    source::SourceRef ref;
    ref.path = "C:/x.wav";
    ref.bpm = 120.0;
    ref.bars = 1;
    ref.songStart = 12.0;
    CHECK_THAT (source::SourceRef::fromValueTree (ref.toValueTree()).songStart, WithinAbs (12.0, 1.0e-9));
    auto older = ref.toValueTree();
    older.removeProperty ("songStart", nullptr);
    CHECK_THAT (source::SourceRef::fromValueTree (older).songStart, WithinAbs (0.0, 1.0e-9));
}
