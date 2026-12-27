#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>
#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "a11y/SpokenFormat.h"
#include "analysis/modules/Stereo.h"
#include "lenses/DynamicsLens.h"
#include "lenses/LoudnessLens.h"
#include "lenses/ScopeLens.h"

namespace
{
constexpr int kSampleRate = 48000;
constexpr int kHop = kSampleRate / 10;

long long pushStereo (telescope::TelescopeProcessor& proc, int samples)
{
    int phase = 0;
    return telescope::test::pushExact (proc, samples, kSampleRate, [&] (juce::AudioBuffer<float>& buf, int n)
    {
        constexpr int period = kSampleRate / 1000;
        for (int i = 0; i < n; ++i)
        {
            const float l = 0.25f * std::sin (juce::MathConstants<float>::twoPi * (float) phase / (float) period);
            buf.setSample (0, i, l);
            buf.setSample (1, i, -0.5f * l);
            phase = (phase + 1) % period;
        }
    });
}

juce::String reading (const telescope::Lens& lens, const char* name)
{
    for (int row = 0; row < lens.a11yRowCount (0); ++row)
        if (lens.a11yRowName (0, row) == telescope::a11ytext::T (name))
            return lens.a11yRowValue (0, row);
    FAIL ("Missing reading: " << name);
    return {};
}
}

TEST_CASE ("telescope: background stereo measures without capturing scope frames", "[telescope][background-stereo]")
{
    using Catch::Matchers::WithinAbs;
    telescope::TelescopeProcessor proc;
    proc.setEnabledModules (telescope::kAlwaysOnModules);
    proc.prepareToPlay (kSampleRate, 512);
    const auto pushed = pushStereo (proc, kSampleRate);
    telescope::test::waitDigested (proc, pushed, kSampleRate);

    const auto frame = proc.analysis().read();
    REQUIRE (frame.enabledModules == telescope::kLoudness);
    REQUIRE (frame.stereoHasSignal);
    CHECK_THAT (frame.corr, WithinAbs (-1.0, 0.001));
    CHECK_THAT (frame.width, WithinAbs (3.0, 0.001));
    CHECK_THAT (frame.balanceDb, WithinAbs (-6.0206, 0.001));
    CHECK_THAT (frame.monoLossDb, WithinAbs (-10.0, 0.001));
    CHECK_THAT (frame.stereoWindowSec, WithinAbs (0.3, 0.001));
    CHECK (proc.scope().read().xyCount == 0);

    std::vector<float> history;
    REQUIRE (proc.shortCorrelationHistory().snapshot (history, telescope::ShortCorrelationHistory::kCapacity) == 10);
    for (float corr : history)
        CHECK_THAT (corr, WithinAbs (-1.0, 0.001));
    REQUIRE (proc.correlationHistory().copyLatest (history, 1) == 1);
    CHECK_THAT (history.front(), WithinAbs (-1.0, 0.001));

    proc.setEnabledModules (telescope::kAlwaysOnModules | telescope::kStereo);
    const auto next = pushStereo (proc, kHop);
    telescope::test::waitDigested (proc, pushed + next, kSampleRate);
    CHECK (proc.scope().read().xyCount == telescope::ScopeFrame::kMaxXy);
    CHECK (proc.analysis().read().stereoWindowSec == frame.stereoWindowSec);
    proc.releaseResources();
}

TEST_CASE ("telescope: background stereo marks a silent window", "[telescope][background-stereo]")
{
    telescope::TelescopeProcessor proc;
    proc.setEnabledModules (telescope::kAlwaysOnModules);
    proc.setStereoWindowMs (100);
    proc.prepareToPlay (kSampleRate, 512);
    const auto signal = pushStereo (proc, kHop);
    const auto silence = telescope::test::pushExact (proc, kHop, kSampleRate, [] (juce::AudioBuffer<float>&, int) {});
    telescope::test::waitDigested (proc, signal + silence, kSampleRate);
    proc.releaseResources();

    CHECK_FALSE (proc.analysis().read().stereoHasSignal);
    std::vector<float> history;
    REQUIRE (proc.shortCorrelationHistory().snapshot (history, 2) == 2);
    CHECK_THAT (history.front(), Catch::Matchers::WithinAbs (-1.0, 0.001));
    CHECK (history.back() == telescope::ShortCorrelationHistory::kSilent);

    const telescope::ScopeLens scope (proc);
    CHECK (scope.a11yPictureValue() == telescope::a11ytext::T ("no signal"));
    CHECK (reading (scope, "Correlation") == telescope::a11ytext::T ("no signal"));
}

TEST_CASE ("telescope: lenses expose live readings before their first timer tick", "[telescope][background-stereo][a11y]")
{
    telescope::TelescopeProcessor proc;
    proc.setEnabledModules (telescope::kAlwaysOnModules);
    proc.prepareToPlay (kSampleRate, 512);
    constexpr int seconds = 8;
    const auto pushed = pushStereo (proc, seconds * kSampleRate);
    telescope::test::waitDigested (proc, pushed, kSampleRate);
    proc.releaseResources();

    const auto frame = proc.analysis().read();
    REQUIRE (proc.scope().read().xyCount == 0);
    REQUIRE (frame.psrValid);
    REQUIRE (frame.plrValid);
    REQUIRE (frame.crestValid);
    REQUIRE (frame.loudness.integratedValid);

    const telescope::ScopeLens scope (proc);
    CHECK (reading (scope, "Correlation") == telescope::spoken::correlation (frame.corr));
    CHECK (reading (scope, "Width") == telescope::spoken::trimmed (frame.width, 2));
    CHECK (reading (scope, "Balance") == telescope::spoken::balance (frame.balanceDb));
    CHECK (reading (scope, "Mono loss") == telescope::spoken::trimmed (frame.monoLossDb, 1) + telescope::a11ytext::T (" dB"));
    CHECK (scope.a11yPictureValue().contains (telescope::spoken::duration (seconds)));

    const telescope::DynamicsLens dynamics (proc);
    CHECK (reading (dynamics, "PLR") == telescope::spoken::trimmed (frame.plr, 1) + telescope::a11ytext::T (" dB"));
    CHECK (reading (dynamics, "PSR").startsWith (telescope::spoken::trimmed (frame.psr, 1) + telescope::a11ytext::T (" dB")));
    CHECK (reading (dynamics, "Crest factor") == telescope::spoken::dB (frame.crestDb, 1));

    const telescope::LoudnessLens loudness (proc);
    CHECK (reading (loudness, "Integrated") == telescope::spoken::trimmed (frame.loudness.integrated, 1) + telescope::a11ytext::T (" LUFS"));
    const auto history = loudness.a11yHistoryValue();
    CHECK (history.isNotEmpty());
    CHECK (history != telescope::a11ytext::T ("no history yet"));
}

TEST_CASE ("telescope: lightweight and full stereo readings are bit-identical", "[telescope][stereo][background-stereo]")
{
    telescope::Stereo lightweight, full;
    lightweight.prepare (kSampleRate);
    full.prepare (kSampleRate);

    std::array<float, kHop> left {}, right {};
    const auto bits = [] (float value) { return std::bit_cast<std::uint32_t> (value); };
    for (int hop = 0; hop < 6; ++hop)
    {
        CAPTURE (hop);
        for (std::size_t i = 0; i < left.size(); ++i)
        {
            const float phase = juce::MathConstants<float>::twoPi * (float) i / 48.0f;
            left[i]  = 0.25f * std::sin (phase);
            right[i] = 0.15f * std::cos (phase) + (0.03f * (float) hop - 0.1f) * left[i];
        }
        lightweight.process (left.data(), right.data(), kHop, false);
        full.process (left.data(), right.data(), kHop, true);

        const auto light = lightweight.result();
        const auto captured = full.result();
        REQUIRE (light.hasSignal);
        REQUIRE (captured.hasSignal);
        CHECK (bits (light.corr)       == bits (captured.corr));
        CHECK (bits (light.width)      == bits (captured.width));
        CHECK (bits (light.balanceDb)  == bits (captured.balanceDb));
        CHECK (bits (light.monoLossDb) == bits (captured.monoLossDb));
    }
    CHECK (lightweight.scope().xyCount == 0);
    CHECK (full.scope().xyCount == telescope::ScopeFrame::kMaxXy);
}
