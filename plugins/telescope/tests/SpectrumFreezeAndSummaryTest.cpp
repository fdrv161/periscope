#include <catch2/catch_test_macros.hpp>
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "lenses/SpectrumLens.h"
#include <regex>

namespace
{
constexpr double kSampleRate = 48000.0;

struct TestSpectrumLens final : telescope::SpectrumLens
{
    using SpectrumLens::SpectrumLens;
    using SpectrumLens::advanceFrame;
};

struct SpectrumRig
{
    telescope::TelescopeProcessor proc;
    TestSpectrumLens lens { proc };
    long long samples = 0;

    SpectrumRig()
    {
        telescope::a11ytext::setLanguage ("en");
        proc.prepareToPlay (kSampleRate, 512);
        proc.setEnabledModules (telescope::kSpectrum | telescope::kAlwaysOnModules);
        auto settings = proc.spectrumSettings();
        settings.channel = telescope::Spectrum::left;
        settings.avgMode = telescope::Spectrum::avgNone;
        settings.peakHold = false;
        settings.slopeDbPerOct = 0.0f;
        proc.setSpectrumSettings (settings);
        proc.setSpectrumSmoothIndex (0);
        lens.setSize (800, 480);
    }

    ~SpectrumRig() { proc.releaseResources(); }

    void feed (double hz, double amplitude = 0.25)
    {
        long long phase = 0;
        samples += telescope::test::pushExact (proc, (long long) kSampleRate, kSampleRate,
            [&] (juce::AudioBuffer<float>& buf, int n)
            {
                for (int i = 0; i < n; ++i, ++phase)
                {
                    const float v = (float) (amplitude * std::sin (juce::MathConstants<double>::twoPi * hz * phase / kSampleRate));
                    buf.setSample (0, i, v);
                    buf.setSample (1, i, v);
                }
            });
        telescope::test::waitDigested (proc, samples, kSampleRate);
        lens.pumpFrames (1);
    }

    int freezeRow() const { return lens.a11yRowCount (2) - 1; }
};

juce::StringArray readRows (const telescope::Lens& lens, int group, int first = 0)
{
    juce::StringArray rows;
    for (int row = first; row < lens.a11yRowCount (group); ++row)
        rows.add (lens.a11yRowName (group, row) + ": " + lens.a11yRowValue (group, row));
    return rows;
}
}

TEST_CASE ("Spectrum freeze holds the probe, features and bands as live analysis continues", "[telescope][a11y][spectrum]")
{
    juce::StringArray announcements;
    SpectrumRig rig;
    rig.lens.onA11yAnnounce = [&] (const juce::String& msg) { announcements.add (msg); };
    rig.feed (440.0);
    REQUIRE (rig.lens.a11yToggleFreeze() == "Spectrum frozen");
    const auto probe = rig.lens.a11yRowValue (0, 0);
    const auto features = readRows (rig.lens, 0, 4);
    const auto bands = readRows (rig.lens, 1);
    REQUIRE (features.size() > 0);
    CHECK (features[0].startsWith ("Peak 1"));
    CHECK (rig.lens.a11yQuickSummary().startsWith ("Frozen."));

    const auto frame = rig.proc.spectrum().read().frameIndex;
    const auto loudnessBefore = rig.proc.analysis().read().loudness;
    REQUIRE (loudnessBefore.integratedValid);
    rig.feed (1760.0, 0.75);
    CHECK (rig.proc.spectrum().read().frameIndex > frame);
    CHECK_FALSE (rig.proc.isAnalysisPaused());
    const auto loudnessAfter = rig.proc.analysis().read().loudness;
    CHECK (loudnessAfter.integratedValid);
    CHECK (loudnessAfter.integrated > loudnessBefore.integrated + 1.0f);
    CHECK_FALSE (rig.lens.advanceFrame());
    CHECK (rig.lens.a11yRowValue (0, 0) == probe);
    CHECK (readRows (rig.lens, 0, 4) == features);
    CHECK (readRows (rig.lens, 1) == bands);

    REQUIRE (rig.lens.a11yToggleFreeze() == "Spectrum unfrozen");
    rig.lens.pumpFrames (1);
    CHECK (rig.lens.a11yRowValue (0, 0) != probe);
    CHECK (readRows (rig.lens, 1) != bands);
    CHECK_FALSE (rig.lens.a11yQuickSummary().startsWith ("Frozen."));
    CHECK (announcements.isEmpty());
}

TEST_CASE ("Spectrum freeze keeps raw data across display changes and resize", "[telescope][a11y][spectrum]")
{
    SpectrumRig rig;
    rig.feed (440.0);
    REQUIRE (rig.lens.a11yToggleFreeze() == "Spectrum frozen");
    const auto probe = rig.lens.a11yRowValue (0, 0);
    auto settings = rig.proc.spectrumSettings();
    settings.slopeDbPerOct = 3.0f;
    rig.proc.setSpectrumSettings (settings);
    rig.lens.pumpFrames (1);
    const auto tilted = rig.lens.a11yRowValue (0, 0);
    CHECK (tilted != probe);

    rig.proc.setSpectrumSmoothIndex (telescope::TelescopeProcessor::kNumSpectrumSmoothOptions - 1);
    rig.lens.pumpFrames (1);
    const auto smoothed = rig.lens.a11yRowValue (0, 0);
    CHECK (smoothed != tilted);
    settings.rangeDbIndex = 0;
    rig.proc.setSpectrumSettings (settings);
    const auto bands = readRows (rig.lens, 1);
    rig.feed (1760.0);
    CHECK (readRows (rig.lens, 1) != bands);
    CHECK (rig.lens.a11yRowValue (2, rig.freezeRow()) == "On");

    const auto resizedProbe = rig.lens.a11yRowValue (0, 0);
    rig.lens.setSize (960, 520);
    CHECK (rig.lens.a11yRowValue (0, 0) == resizedProbe);
    for (int i = 0; i <= rig.lens.settleHoldFrames(); ++i) rig.lens.tickForTest();
    CHECK_FALSE (rig.lens.tickForTest());
    CHECK_FALSE (rig.lens.advanceFrame());
}

TEST_CASE ("Turning masking off keeps the frozen spectrum without announcing", "[telescope][a11y][spectrum]")
{
    juce::StringArray announcements;
    SpectrumRig rig;
    rig.lens.onA11yAnnounce = [&] (const juce::String& msg) { announcements.add (msg); };
    auto settings = rig.proc.spectrumSettings();
    settings.masking = true;
    rig.proc.setSpectrumSettings (settings);
    rig.feed (440.0);
    REQUIRE (rig.lens.a11yToggleFreeze() == "Spectrum frozen");
    REQUIRE (rig.lens.a11yRowName (0, 3) == "Masking");
    CHECK (rig.lens.a11yRowValue (0, 3) != "Off");
    const auto probe = rig.lens.a11yRowValue (0, 0);

    settings.masking = false;
    rig.proc.setSpectrumSettings (settings);
    CHECK (rig.lens.advanceFrame());
    CHECK (rig.lens.a11yRowValue (2, rig.freezeRow()) == "On");
    CHECK (rig.lens.a11yRowValue (0, 3) == "Off");
    CHECK (rig.lens.a11yRowValue (0, 0) == probe);
    CHECK_FALSE (rig.lens.advanceFrame());
    CHECK (announcements.isEmpty());
}

TEST_CASE ("Spectrum freeze needs a frame and releases on engine discontinuities", "[telescope][a11y][spectrum]")
{
    juce::StringArray announcements;
    SpectrumRig rig;
    rig.lens.onA11yAnnounce = [&] (const juce::String& msg) { announcements.add (msg); };
    rig.lens.pumpFrames (1);
    const int row = rig.freezeRow();
    CHECK (rig.lens.a11yRowName (2, row) == "Freeze");
    CHECK (rig.lens.a11yRowHelp (2, row).isNotEmpty());
    CHECK (rig.lens.a11yIsActivatable (2, row));
    CHECK (rig.lens.a11yIsAdjustable (2, row));
    CHECK (rig.lens.a11yActivate (2, row) == "No spectrum data yet");
    CHECK_FALSE (rig.lens.a11yAdjust (2, row, 1));
    CHECK (rig.lens.a11yRowValue (2, row) == "Off");

    rig.feed (440.0);
    REQUIRE (rig.lens.a11yAdjust (2, row, 1));
    REQUIRE (rig.lens.a11yRowValue (2, row) == "On");

    SECTION ("Reset")
    {
        rig.proc.resetAnalysis();
        REQUIRE (telescope::test::waitUntil ([&] { return ! rig.proc.spectrum().read().hasData; }, 5000));
    }
    SECTION ("Sample rate")
    {
        rig.proc.releaseResources();
        rig.proc.prepareToPlay (44100.0, 512);
        REQUIRE (rig.proc.spectrum().read().sr == 44100.0);
    }
    SECTION ("Engine settings")
    {
        auto settings = rig.proc.spectrumSettings();
        settings.window = telescope::Spectrum::blackmanHarris4;
        rig.proc.setSpectrumSettings (settings);
    }
    SECTION ("Enable masking")
    {
        auto settings = rig.proc.spectrumSettings();
        REQUIRE_FALSE (settings.masking);
        settings.masking = true;
        rig.proc.setSpectrumSettings (settings);
    }
    SECTION ("Change channel")
    {
        auto settings = rig.proc.spectrumSettings();
        settings.channel = telescope::Spectrum::right;
        rig.proc.setSpectrumSettings (settings);
    }
    SECTION ("Change FFT order")
    {
        auto settings = rig.proc.spectrumSettings();
        settings.fftOrder = telescope::Spectrum::kMinFftOrder;
        rig.proc.setSpectrumSettings (settings);
    }

    rig.lens.pumpFrames (1);
    CHECK (rig.lens.a11yRowValue (2, row) == "Off");
    CHECK_FALSE (rig.lens.a11yQuickSummary().startsWith ("Frozen."));
    rig.lens.pumpFrames (1);
    REQUIRE (announcements.size() == 1);
    CHECK (announcements[0] == telescope::a11ytext::T ("Spectrum unfrozen"));
}

TEST_CASE ("Reading shortcuts do not move the grid cursor or leave edit mode", "[telescope][a11y]")
{
    struct Source final : telescope::a11yui::GridSource
    {
        int adjustments = 0;
        int groupCount() const override { return 2; }
        int rowCount (int) const override { return 3; }
        juce::String groupName (int) const override { return "Group"; }
        juce::String rowName (int, int) const override { return "Row"; }
        juce::String rowValue (int, int) const override { return juce::String (adjustments); }
        bool isAdjustable (int, int) const override { return true; }
        bool adjust (int, int, int step) override { adjustments += step; return true; }
    } source;

    telescope::a11yui::A11yGrid grid;
    grid.setSource (&source);
    grid.setCursor (1, 1, false);
    int summaries = 0, freezes = 0;
    grid.onQuickSummary = [&] { ++summaries; return juce::String ("Summary"); };
    grid.onFreezeToggle = [&] { ++freezes; return juce::String ("Freeze"); };
    auto* const focus = juce::Component::getCurrentlyFocusedComponent();
    const auto shortcuts = [&]
    {
        CHECK (grid.keyPressed (juce::KeyPress (juce::KeyPress::F2Key)));
        CHECK (grid.keyPressed (juce::KeyPress (juce::KeyPress::F3Key)));
        CHECK (grid.group() == 1);
        CHECK (grid.row() == 1);
        CHECK (juce::Component::getCurrentlyFocusedComponent() == focus);
    };
    shortcuts();
    REQUIRE (grid.keyPressed (juce::KeyPress (juce::KeyPress::returnKey)));
    shortcuts();
    CHECK (summaries == 2);
    CHECK (freezes == 2);
    CHECK (source.adjustments == 0);
    REQUIRE (grid.keyPressed (juce::KeyPress (juce::KeyPress::upKey)));
    CHECK (source.adjustments == telescope::a11yui::kStep);
    CHECK (grid.row() == 1);

    CHECK_FALSE (grid.keyPressed (juce::KeyPress (juce::KeyPress::F2Key, juce::ModifierKeys::shiftModifier, 0)));
    CHECK_FALSE (grid.keyPressed (juce::KeyPress (juce::KeyPress::F3Key, juce::ModifierKeys::ctrlModifier, 0)));
    CHECK (summaries == 2);
    CHECK (freezes == 2);
}

TEST_CASE ("All editor panes consume F2 and F3 on every lens", "[telescope][a11y]")
{
    using namespace telescope;
    TelescopeProcessor proc;
    strings::setLanguage (proc.apvts.state, "en");
    proc.setUiLensIndex (0);
    std::unique_ptr<juce::AudioProcessorEditor> editor (proc.createEditor());
    auto* tel = dynamic_cast<TelescopeEditor*> (editor.get());
    REQUIRE (tel != nullptr);

    std::vector<a11yui::A11yGrid*> panes;
    const auto findPanes = [&panes] (const auto& self, juce::Component& component) -> void
    {
        if (auto* grid = dynamic_cast<a11yui::A11yGrid*> (&component)) panes.push_back (grid);
        for (auto* child : component.getChildren()) self (self, *child);
    };
    findPanes (findPanes, *tel);
    REQUIRE (panes.size() == 3);
    a11ytext::setLanguage ("en");
    a11yui::A11yGrid* list = nullptr;
    for (auto* pane : panes)
        if (pane->contextName && pane->contextName() == "Lenses") list = pane;
    REQUIRE (list != nullptr);

    for (int i = 0; i < kNumLenses; ++i)
    {
        INFO ("Lens " << kLensNames[i]);
        if (i > 0) REQUIRE (list->keyPressed (juce::KeyPress (juce::KeyPress::downKey)));
        REQUIRE (tel->activeLens()->id() == (LensId) i);
        for (auto* pane : panes)
        {
            const int group = pane->group(), row = pane->row();
            REQUIRE (pane->onQuickSummary);
            REQUIRE (pane->onFreezeToggle);
            const auto summary = pane->onQuickSummary();
            CHECK (summary.isNotEmpty());
            CHECK (summary == tel->activeLens()->a11yQuickSummary());
            CHECK (pane->keyPressed (juce::KeyPress (juce::KeyPress::F2Key)));

            const auto original = pane->onFreezeToggle;
            juce::String announcement;
            pane->onFreezeToggle = [&] { return announcement = original(); };
            const bool handled = pane->keyPressed (juce::KeyPress (juce::KeyPress::F3Key));
            pane->onFreezeToggle = original;
            CHECK (handled);
            CHECK (announcement == (i == (int) LensId::spectrum ? "No spectrum data yet"
                                                               : "Freeze is only available in Spectrum"));
            CHECK (pane->group() == group);
            CHECK (pane->row() == row);
        }
    }

    proc.prepareToPlay (kSampleRate, 512);
    constexpr auto modules = kAlwaysOnModules | kSpectrum | kStereo | kCqt | kField | kReference | kStereoBands;
    const std::regex nonFinite (R"(\b(nan|inf(inity)?)\b)", std::regex::icase);
    long long pushed = 0;
    for (const bool live : { false, true })
    {
        INFO ((live ? "live signal" : "digital silence"));
        proc.setEnabledModules (modules);
        long long sample = 0;
        pushed += telescope::test::pushExact (proc, 2 * (long long) kSampleRate, kSampleRate,
            [&] (juce::AudioBuffer<float>& buf, int n)
            {
                if (! live) return;
                for (int j = 0; j < n; ++j, ++sample)
                {
                    const double phase = juce::MathConstants<double>::twoPi * 440.0 * sample / kSampleRate;
                    buf.setSample (0, j, (float) (0.25 * std::sin (phase)));
                    buf.setSample (1, j, (float) (0.20 * std::sin (phase + 0.3)));
                }
            });
        telescope::test::waitDigested (proc, pushed, kSampleRate);
        REQUIRE (list->keyPressed (juce::KeyPress (juce::KeyPress::homeKey)));
        for (int i = 0; i < kNumLenses; ++i)
        {
            INFO ("Lens " << kLensNames[i]);
            if (i > 0) REQUIRE (list->keyPressed (juce::KeyPress (juce::KeyPress::downKey)));
            REQUIRE (tel->activeLens()->id() == (LensId) i);
            tel->pumpLensFrames (1);
            const auto summary = tel->activeLens()->a11yQuickSummary().trim();
            const auto text = summary.toStdString();
            INFO (text);
            CHECK (summary.isNotEmpty());
            CHECK_FALSE (std::regex_search (text, nonFinite));
            if (live && i == (int) LensId::loudness) CHECK (summary.contains ("LUFS"));
            if (live && i == (int) LensId::spectrum) CHECK (summary.contains ("Peak 1"));
            if (live && i == (int) LensId::scope) CHECK (summary.contains ("Correlation"));
        }
    }
}
