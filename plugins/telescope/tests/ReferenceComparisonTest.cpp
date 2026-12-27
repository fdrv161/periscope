#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "TestSignals.h"
#include "TestWav.h"
#include "a11y/ReferenceCompare.h"
#include "lenses/DynamicsLens.h"
#include "lenses/LoudnessLens.h"
#include "lenses/ScopeLens.h"
#include "lenses/TonalBalanceLens.h"
#include "lenses/VerdictLens.h"

namespace
{
using namespace telescope;
using Catch::Matchers::WithinAbs;
constexpr double kRate = 48000.0;
constexpr int kSamples = 4 * (int) kRate;

float sine997 (juce::int64 sample)
{
    return (float) (0.25 * std::sin (juce::MathConstants<double>::twoPi * 997.0 * (double) sample / kRate));
}

juce::File sineFile (const char* name, bool antiphase, int channels = 2)
{
    return test::writeWav (name, kRate, channels, kSamples, [=] (juce::int64 i)
    {
        const float s = sine997 (i);
        return std::pair { s, antiphase ? -s : s };
    });
}

juce::File silenceFile (const char* name)
{
    return test::writeWav (name, kRate, 2, kSamples, [] (juce::int64) { return std::pair { 0.0f, 0.0f }; });
}

AnalysisFrame playFile (TelescopeProcessor& proc, const juce::File& wav, float gain = 1.0f)
{
    double rate = 0.0;
    const auto audio = test::readWavStereo (wav, rate);
    REQUIRE (rate == kRate);
    REQUIRE (audio.getNumSamples() == kSamples);
    proc.setEnabledModules (kAlwaysOnModules);
    proc.prepareToPlay (rate, 512);
    int offset = 0;
    const auto pushed = test::pushExact (proc, audio.getNumSamples(), rate, [&] (juce::AudioBuffer<float>& buf, int n)
    {
        for (int ch = 0; ch < 2; ++ch) buf.copyFrom (ch, 0, audio, ch, offset, n);
        buf.applyGain (gain);
        offset += n;
    });
    test::waitDigested (proc, pushed, rate);
    auto frame = proc.analysis().read();
    REQUIRE (frame.droppedSamples == 0u);
    proc.releaseResources();
    return frame;
}

ReferenceSummary loadReference (TelescopeProcessor& proc, const juce::File& wav)
{
    const auto rev = proc.referenceRevision();
    proc.loadReference (wav);
    REQUIRE (test::waitUntil ([&] { return ! proc.referenceBusy() && proc.referenceRevision() != rev; }, 60000));
    return proc.referenceSummary();
}

void checkFinite (const ReferenceSummary& s)
{
    for (float v : { s.integratedLufs, s.shortTermMax, s.lra, s.truePeakDbtp, s.plrDb, s.psrDb, s.crestDb,
                     s.corr, s.width, s.balanceDb, s.monoLossDb })
        CHECK (std::isfinite (v));
}

int rowNamed (const Lens& lens, int group, const char* name)
{
    for (int row = 0; row < lens.a11yRowCount (group); ++row)
        if (lens.a11yRowName (group, row) == name) return row;
    FAIL ("Missing row: " << name);
    return -1;
}

juce::String valueNamed (const Lens& lens, int group, const char* name)
{
    return lens.a11yRowValue (group, rowNamed (lens, group, name));
}
}

TEST_CASE ("CrestIdentityTest: offline crest equals live crest from the same WAV", "[telescope][reference-comparison]")
{
    const auto wav = sineFile ("reference_crest_sine.wav", false, 1);
    FileAnalyzer analyzer;
    analyzer.start (wav);
    REQUIRE (test::waitUntil ([&] { return ! analyzer.busy(); }, 60000));
    const auto offline = analyzer.result();

    TelescopeProcessor proc;
    const auto live = playFile (proc, wav);
    REQUIRE (offline.valid);
    REQUIRE (offline.crestValid);
    REQUIRE (live.crestValid);
    CHECK (std::bit_cast<std::uint32_t> (offline.crestDb) == std::bit_cast<std::uint32_t> (live.crestDb));
    CHECK_THAT (offline.crestDb, WithinAbs (0.0, 0.05));

    analyzer.start (silenceFile ("reference_crest_silence.wav"));
    REQUIRE (test::waitUntil ([&] { return ! analyzer.busy(); }, 60000));
    const auto silent = analyzer.result();
    REQUIRE (silent.valid);
    CHECK_FALSE (silent.crestValid);
}

TEST_CASE ("ReferenceSummaryTest: dynamics and stereo survive the reference lifecycle", "[telescope][reference-comparison]")
{
    TelescopeProcessor proc;
    CHECK_FALSE (proc.referenceSummary().valid);

    const auto checkSignal = [] (const ReferenceSummary& s)
    {
        REQUIRE (s.valid);
        checkFinite (s);
        CHECK (s.stereoValid);
        CHECK (s.psrValid);
        CHECK (s.plrValid);
        CHECK (s.crestValid);
        CHECK (s.plrDb == s.truePeakDbtp - s.integratedLufs);
    };
    const auto checkStereo = [] (const ReferenceSummary& s, double corr, double width, double balance, double loss)
    {
        CHECK_THAT (s.corr, WithinAbs (corr, 0.001));
        CHECK_THAT (s.width, WithinAbs (width, 0.001));
        CHECK_THAT (s.balanceDb, WithinAbs (balance, 0.001));
        CHECK_THAT (s.monoLossDb, WithinAbs (loss, 0.001));
    };

    const auto mono = loadReference (proc, sineFile ("reference_summary_mono.wav", false, 1));
    checkSignal (mono);
    checkStereo (mono, 1.0, 0.0, 0.0, 0.0);
    CHECK_THAT (mono.psrDb, WithinAbs (mono.plrDb, 0.05));
    CHECK_THAT (mono.crestDb, WithinAbs (0.0, 0.05));

    test::Pink pinkL (test::kPinkSeedA), pinkR (test::kPinkSeedB);
    const auto pink = loadReference (proc, test::writeWav ("reference_summary_pink.wav", kRate, 2, kSamples,
        [&] (juce::int64) { return std::pair { pinkL.next() * 0.5f, pinkR.next() * 0.25f }; }));
    checkSignal (pink);
    CHECK_THAT (pink.corr, WithinAbs (0.0, 0.1));
    CHECK_THAT (pink.width, WithinAbs (1.0, 0.15));
    CHECK_THAT (pink.balanceDb, WithinAbs (-6.02, 0.7));
    CHECK_THAT (pink.monoLossDb, WithinAbs (-3.01, 0.5));
    CHECK (pink.crestDb > 0.0f);

    const auto opposite = loadReference (proc, sineFile ("reference_summary_antiphase.wav", true));
    checkSignal (opposite);
    checkStereo (opposite, -1.0, 10.0, 0.0, -60.0);

    const auto silent = loadReference (proc, silenceFile ("reference_summary_silence.wav"));
    REQUIRE (silent.valid);
    checkFinite (silent);
    CHECK_FALSE (silent.stereoValid);
    CHECK_FALSE (silent.psrValid);
    CHECK_FALSE (silent.plrValid);
    CHECK_FALSE (silent.crestValid);
    checkStereo (silent, 0.0, 0.0, 0.0, 0.0);

    proc.clearReference();
    CHECK_FALSE (proc.referenceSummary().valid);
    const auto missing = test::tempDir().getChildFile ("reference_summary_missing.wav");
    missing.deleteFile();
    const auto missingSummary = loadReference (proc, missing);
    CHECK_FALSE (missingSummary.valid);
    checkFinite (missingSummary);
}

TEST_CASE ("ReferenceComparisonA11yTest: lenses speak a comparison only for a valid reference", "[telescope][reference-comparison][a11y]")
{
    const juce::ScopedValueSetter<int> language (a11ytext::currentLanguage(), (int) a11ytext::en);
    TelescopeProcessor proc;
    const auto wav = sineFile ("reference_comparison_a11y.wav", false);
    const auto frame = playFile (proc, wav, 0.5f);
    REQUIRE (frame.loudness.integratedValid);
    REQUIRE (frame.psrValid);
    REQUIRE (frame.stereoHasSignal);

    VerdictLens verdict (proc);
    const TonalBalanceLens tonal (proc);
    const LoudnessLens loudness (proc);
    const DynamicsLens dynamics (proc);
    const ScopeLens scope (proc);
    const auto integrated = valueNamed (loudness, 0, "Integrated");
    const auto psr = valueNamed (dynamics, 0, "PSR");
    const auto corr = valueNamed (scope, 0, "Correlation");
    CHECK_FALSE (integrated.contains ("vs ref"));
    CHECK_FALSE (psr.contains ("vs ref"));
    CHECK_FALSE (corr.contains ("vs ref"));

    const auto ref = loadReference (proc, wav);
    REQUIRE (ref.valid);
    REQUIRE (verdict.a11yGroupCount() == 7);
    CHECK (verdict.a11yGroupName (5) == "Reference comparison");
    CHECK (verdict.a11yGroupName (6) == "Actions");
    CHECK (verdict.a11yRowCount (5) == 11);
    CHECK (valueNamed (verdict, 5, "Reference") == wav.getFileName());
    CHECK (valueNamed (verdict, 5, "Loudness").contains ("reference louder by 6 dB"));
    CHECK (valueNamed (verdict, 5, "True peak max").contains ("minus 6 dB vs ref"));
    CHECK (valueNamed (verdict, 5, "PSR").contains ("vs target"));
    CHECK (tonal.a11yGroupName (1) == "Comparison with the reference");
    for (const auto* metric : { "Loudness", "Loudness range", "PLR", "True peak max", "PSR", "Crest factor",
                                "Correlation", "Width", "Balance", "Mono loss" })
        CHECK (valueNamed (tonal, 1, metric).contains ("reference"));
    CHECK (valueNamed (loudness, 0, "Integrated").endsWith ("minus 6 LU vs ref"));
    CHECK (valueNamed (loudness, 0, "Loudness range").endsWith ("LU vs ref"));
    CHECK (valueNamed (loudness, 0, "True peak max").endsWith ("minus 6 dB vs ref"));
    CHECK (valueNamed (dynamics, 0, "PLR").endsWith ("dB vs ref"));
    CHECK (valueNamed (dynamics, 0, "Crest factor").endsWith ("dB vs ref"));
    CHECK (valueNamed (dynamics, 0, "PSR").contains ("vs target"));
    CHECK (valueNamed (dynamics, 0, "PSR").endsWith ("dB vs ref"));
    CHECK (valueNamed (scope, 0, "Correlation").endsWith ("0 vs ref"));
    CHECK (valueNamed (scope, 0, "Width").endsWith ("0 vs ref"));
    CHECK (valueNamed (scope, 0, "Mono loss").endsWith ("0 dB vs ref"));

    using referenceCompare::Unit;
    CHECK (referenceCompare::shortDelta (0.8f, 0.0f, Unit::db) == ", +0.8 dB vs ref");
    CHECK (referenceCompare::shortDelta (0.0f, 1.2f, Unit::lu) == ", minus 1.2 LU vs ref");
    CHECK (referenceCompare::shortDelta (std::numeric_limits<float>::quiet_NaN(), 0.0f, Unit::db).isEmpty());
    CHECK (referenceCompare::psrTargetDelta (0.0f, std::numeric_limits<float>::infinity()).isEmpty());

    const auto mix = sineFile ("reference_comparison_own_mix.wav", true);
    proc.loadVerdictFile (mix);
    REQUIRE (test::waitUntil ([&] { return ! proc.verdictFileBusy(); }, 60000));
    CHECK (valueNamed (verdict, 5, "Correlation").contains ("your mix -1, reference 1"));
    CHECK (valueNamed (verdict, 5, "Reference") == wav.getFileName());
    CHECK (rowNamed (verdict, 6, "Load reference file") == VerdictLens::kNumControls);
    const int remove = rowNamed (verdict, 6, "Remove reference");
    CHECK (verdict.a11yIsActivatable (6, remove));
    CHECK (verdict.a11yActivate (6, remove) == "Reference removed");
    CHECK (proc.verdictFilePath() == mix.getFullPathName());
    CHECK (valueNamed (verdict, 5, "Reference") == "no reference loaded");
    CHECK (valueNamed (loudness, 0, "Integrated") == integrated);
    CHECK (valueNamed (dynamics, 0, "PSR") == psr);
    CHECK (valueNamed (scope, 0, "Correlation") == corr);
    CHECK (valueNamed (tonal, 1, "Loudness") == "no reference loaded");
    for (const auto* metric : { "Loudness range", "True peak max" })
        CHECK_FALSE (valueNamed (loudness, 0, metric).contains ("vs ref"));
    for (const auto* metric : { "PLR", "Crest factor" })
        CHECK_FALSE (valueNamed (dynamics, 0, metric).contains ("vs ref"));
    for (const auto* metric : { "Width", "Mono loss" })
        CHECK_FALSE (valueNamed (scope, 0, metric).contains ("vs ref"));
}

TEST_CASE ("StateCompatibilityTest: legacy state and host parameter IDs are unchanged", "[telescope][reference-comparison][settings]")
{
    TelescopeProcessor proc;
    auto legacy = proc.apvts.copyState();
    for (const auto* key : { TelescopeProcessor::kPsrTarget, TelescopeProcessor::kRefPath,
                             TelescopeProcessor::kVerdictFilePath, TelescopeProcessor::kRefFrom,
                             TelescopeProcessor::kRefTo })
        legacy.removeProperty (key, nullptr);
    legacy.setProperty (TelescopeProcessor::kStereoWindowMs, 100, nullptr);
    const auto xml = legacy.createXml();
    REQUIRE (xml != nullptr);
    juce::MemoryBlock state;
    juce::AudioProcessor::copyXmlToBinary (*xml, state);

    proc.setPsrTargetDb (12.5f);
    proc.setStateInformation (state.getData(), (int) state.getSize());
    CHECK (proc.psrTargetDb() == TelescopeProcessor::kDefaultPsrTargetDb);
    CHECK (proc.stereoWindowMs() == 100);
    CHECK_FALSE (proc.referenceSummary().valid);
    CHECK_FALSE (proc.verdictFileSummary().valid);

    proc.setPsrTargetDb (12.5f);
    proc.getStateInformation (state);
    TelescopeProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    CHECK (restored.psrTargetDb() == 12.5f);
    CHECK (restored.stereoWindowMs() == 100);
    CHECK_FALSE (restored.referenceSummary().valid);

    juce::StringArray ids;
    for (const auto* parameter : restored.getParameters())
    {
        const auto* ranged = dynamic_cast<const juce::RangedAudioParameter*> (parameter);
        REQUIRE (ranged != nullptr);
        ids.add (ranged->getParameterID());
    }
    const juce::StringArray expected { "bypass", "lens", "target", "preset", "inGain", "output", "monoSafe" };
    CHECK (ids == expected);
}
