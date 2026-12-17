// What the layer generator's rules sound like in numbers (ROADMAP T-1.2-06):
// generated layers for several kinds of melody, rendered through the engine and
// measured against the melody. Hidden: run with ThunderTests "[generatormeasure]".

#include "support/LayerRender.h"

#include "core/analysis/MelodyAnalyzer.h"
#include "core/generation/CandidateWorker.h"
#include "core/generation/Generator.h"
#include "core/source/SourceLoader.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <map>
#include <string>
#include <vector>

using namespace thunder;
using params::ParamId;

namespace
{
constexpr double kRate = 48000.0;

struct Source
{
    const char* name;
    test::Tune tune;
};

const std::vector<Source>& sources()
{
    static const std::vector<Source> all{
        {"Plucked tune", {{60, 63, 67, 70, 68, 67, 63, 62}, 0.5, 0.002, 0.2, 6}},
        {"Fast arpeggio", {{60, 67, 72, 75, 79, 75, 72, 67}, 0.125, 0.002, 0.12, 8}},
        {"Slow pad line", {{63, 67, 65, 62}, 2.0, 0.4, 0.0, 5}},
        {"High bells", {{84, 87, 91, 86}, 0.5, 0.002, 0.4, 3}},
        {"Low riff", {{36, 36, 39, 43, 41, 39}, 0.5, 0.002, 0.3, 8}},
    };
    return all;
}

// The share of the energy below `hz`, in dB.
double lowShare (const juce::AudioBuffer<float>& audio, double hz)
{
    juce::AudioBuffer<float> low (audio);
    const auto c = juce::IIRCoefficients::makeLowPass (kRate, hz);
    double all = 0.0, below = 0.0;
    for (int ch = 0; ch < 2; ++ch)
    {
        juce::IIRFilter a, b;
        a.setCoefficients (c);
        b.setCoefficients (c);
        a.processSamples (low.getWritePointer (ch), low.getNumSamples());
        b.processSamples (low.getWritePointer (ch), low.getNumSamples());
        for (int i = 0; i < audio.getNumSamples(); ++i)
        {
            const double x = audio.getSample (ch, i), y = low.getSample (ch, i);
            all += x * x;
            below += y * y;
        }
    }
    return 10.0 * std::log10 ((below + 1.0e-12) / (all + 1.0e-12));
}
} // namespace

TEST_CASE ("Generated layers for several melodies", "[.][generatormeasure]")
{
    std::cout << std::fixed << std::setprecision (1);
    for (const auto& s : sources())
    {
        const auto input = test::playTune (s.tune, kRate, 8.0);
        const auto stereo = test::asStereo (input);
        const auto m = analysis::MelodyAnalyzer::analyse (stereo, kRate);
        const auto f = generation::Features::from (m, {0, params::Scale::NaturalMinor});
        std::cout << "\n== " << s.name << ": " << m.notesPerSecond << " notes/s, " << m.lowNote << "-" << m.highNote
                  << ", " << m.brightnessHz << " Hz, " << m.loudnessLufs << " LUFS; features";
        for (const auto v : f.values)
            std::cout << " " << std::setprecision (2) << v << std::setprecision (1);
        std::cout << (f.keyFits ? ", key fits" : ", key doesn't fit") << "\n";

        for (const auto intensity : {0.1f, 0.5f, 1.0f})
        {
            generation::Request r;
            r.melody = m;
            r.intensity = intensity;

            std::map<juce::String, int> count;
            for (r.seed = 0; r.seed < 1000; ++r.seed)
                ++count[generation::generate (r).character];
            std::cout << " intensity " << static_cast<int> (std::lround (100.0f * intensity)) << "%:";
            for (const auto& [name, n] : count)
                std::cout << " " << name << " " << 0.1 * n << "%";
            std::cout << "\n";

            r.seed = 48213;
            for (const auto seed : generation::candidateSeeds (r, 6))
            {
                r.seed = seed;
                auto sound = generation::generate (r);
                sound.sound.set (ParamId::outputMode, 1.0f);
                const auto layer = test::renderLayer (input, sound.sound, kRate);
                juce::AudioBuffer<float> settled (2, layer.getNumSamples() - 96000); // after Auto Gain has settled
                for (int ch = 0; ch < 2; ++ch)
                    settled.copyFrom (ch, 0, layer, ch, 96000, settled.getNumSamples());
                const auto heard = analysis::MelodyAnalyzer::analyse (settled, kRate);
                std::cout << "   " << std::setw (7) << seed << " " << std::left << std::setw (11)
                          << sound.character.toStdString() << std::right << " loudness " << std::setw (5)
                          << heard.loudnessLufs - m.loudnessLufs << " LU  peak " << std::setw (5)
                          << juce::Decibels::gainToDecibels (layer.getMagnitude (0, layer.getNumSamples()))
                          << " dB  below 120 Hz " << std::setw (5) << lowShare (settled, 120.0) << " dB  bright "
                          << std::setw (6) << heard.brightnessHz << " Hz\n";
            }
        }
    }
}

// How long a set of candidates takes, and how well their loops join (ROADMAP
// T-1.3-01). Hidden: run with ThunderTests "[candidatemeasure]".
TEST_CASE ("Candidate rendering time and loop joins", "[.][candidatemeasure]")
{
    const auto makeSource = [] (const test::Tune& tune, int bars)
    {
        auto s = std::make_shared<source::SourceBuffer>();
        s->audio = test::asStereo (test::playTune (tune, kRate, bars * 2.0));
        s->sampleRate = kRate;
        source::finishSource (*s);
        return s;
    };

    for (const auto bars : {2, 4, 8, 16})
    {
        generation::CandidateWorker worker;
        generation::CandidateWorker::Job job;
        job.source = makeSource (sources().front().tune, bars);
        const auto start = juce::Time::getMillisecondCounterHiRes();
        worker.generate (job);
        while (worker.getStatus().phase == generation::CandidateWorker::Phase::Rendering)
            juce::Thread::sleep (2);
        std::cout << bars << " bars: 4 candidates in "
                  << juce::roundToInt (juce::Time::getMillisecondCounterHiRes() - start) << " ms\n";
    }

    // The step over the join, against the 99.9th percentile of the steps around
    // it (the last and first 20 ms): above 1 stands out.
    for (const auto& source : sources())
    {
        generation::Request request;
        const auto buffer = makeSource (source.tune, 2);
        request.melody = buffer->melody;
        const auto loop = generation::makeSourceLoop (*buffer, {}, kRate);
        std::cout << source.name << ":";
        for (std::uint32_t seed = 1; seed <= 12; ++seed)
        {
            request.seed = seed * 7919u;
            const auto c =
                generation::renderCandidate (generation::generate (request), {}, loop, params::Quality::Standard);
            const auto n = c->audio.getNumSamples();
            const auto* d = c->audio.getReadPointer (0);
            std::vector<float> steps;
            for (int i = 1; i < 960; ++i)
            {
                steps.push_back (std::abs (d[i] - d[i - 1]));
                steps.push_back (std::abs (d[n - i] - d[n - i - 1]));
            }
            std::sort (steps.begin(), steps.end());
            const auto usual = steps[steps.size() * 999 / 1000];
            std::cout << " " << std::fixed << std::setprecision (2) << std::abs (d[0] - d[n - 1]) / (usual + 1.0e-6f);
        }
        std::cout << "\n";
    }
}
