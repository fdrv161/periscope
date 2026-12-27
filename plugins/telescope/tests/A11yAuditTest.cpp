// Periscope: unit tests for accessibility and audit fixes (KEY-06, edit mode Left/Right, empty grid,
// saveUser validation, PAR-05 non-automatable lens switching, RT-08 cursor memory, M8 async missing reference).
#include <catch2/catch_test_macros.hpp>
#include "PluginProcessor.h"
#include "TestHelpers.h"
#include "a11y/A11yWidgets.h"
#include "lenses/LensIds.h"
#include "presets/PresetManager.h"

namespace
{
struct CyrillicGridSource final : telescope::a11yui::GridSource
{
    int value = 5;

    int groupCount() const override { return 1; }
    juce::String groupName (int) const override { return "Group"; }
    int rowCount (int) const override { return 7; }

    juce::String rowName (int, int row) const override
    {
        switch (row)
        {
            case 0: return juce::String::fromUTF8 ("\xd0\x91\xd0\xb0\xd0\xbb\xd0\xb0\xd0\xbd\xd1\x81"); // Balance
            case 1: return juce::String::fromUTF8 ("\xd0\x93\xd1\x80\xd0\xbe\xd0\xbc\xd0\xba\xd0\xbe\xd1\x81\xd1\x82\xd1\x8c"); // Volume
            case 2: return juce::String::fromUTF8 ("\xd0\x91\xd0\xb0\xd1\x81"); // Bass
            case 3: return juce::String::fromUTF8 ("\xd0\xa3\xd1\x80\xd0\xbe\xd0\xb2\xd0\xb5\xd0\xbd\xd1\x8c"); // Level
            case 4: return juce::String::fromUTF8 ("\xd0\x81\xd0\xbb\xd0\xba\xd0\xb0"); // Fir tree
            case 5: return juce::String::fromUTF8 ("\xc3\x89" "chelle"); // Scale
            case 6: return juce::String::fromUTF8 ("\xc3\x9c" "bersicht"); // Overview
            default: return {};
        }
    }

    juce::String rowValue (int, int row) const override
    {
        return row == 1 ? juce::String (value) : juce::String();
    }

    bool isAdjustable (int, int row) const override { return row == 1; }

    bool adjust (int, int row, int step) override
    {
        if (row != 1) return false;
        const int next = juce::jlimit (0, 10, value + (step > 0 ? 1 : -1));
        if (next == value) return false;
        value = next;
        return true;
    }
};

struct EmptyGridSource final : telescope::a11yui::GridSource
{
    mutable bool badCall = false;

    int groupCount() const override { return 0; }
    juce::String groupName (int) const override { badCall = true; return {}; }
    int rowCount (int g) const override
    {
        if (g < 0) badCall = true;
        return 0;
    }
    juce::String rowName (int, int) const override  { badCall = true; return {}; }
    juce::String rowValue (int, int) const override { badCall = true; return {}; }
};
}

TEST_CASE ("a11y: Initial search supports Cyrillic and accented Latin letters (KEY-06)", "[telescope][a11y]")
{
    CyrillicGridSource src;
    telescope::a11yui::A11yGrid grid;
    grid.setSource (&src);
    grid.setCursor (0, 3, false);

    REQUIRE (grid.keyPressed (juce::KeyPress ('B', {}, 0x0431)));
    REQUIRE (grid.row() == 0);

    grid.setCursor (0, 3, false);
    // Shift must search backwards using the Cyrillic text, not the Latin key code.
    const juce::KeyPress shiftCyrillicB ('B', juce::ModifierKeys::shiftModifier, 0x0411);
    REQUIRE (grid.keyPressed (shiftCyrillicB));
    REQUIRE (grid.row() == 2);
    REQUIRE (grid.keyPressed (shiftCyrillicB));
    REQUIRE (grid.row() == 0);

    REQUIRE (grid.keyPressed (juce::KeyPress ('E', {}, 0x0443)));
    REQUIRE (grid.row() == 3);
    REQUIRE (grid.keyPressed (juce::KeyPress (0x0401, {}, 0x0451)));
    REQUIRE (grid.row() == 4);
    REQUIRE (grid.keyPressed (juce::KeyPress (0x00C9, {}, 0x00E9)));
    REQUIRE (grid.row() == 5);
    REQUIRE (grid.keyPressed (juce::KeyPress (0x00DC, {}, 0x00FC)));
    REQUIRE (grid.row() == 6);
}

TEST_CASE ("a11y: Left and Right arrows adjust the value in edit mode", "[telescope][a11y]")
{
    CyrillicGridSource src;
    telescope::a11yui::A11yGrid grid;
    grid.setSource (&src);
    grid.setCursor (0, 1, false);   // adjustable row, value = 5

    REQUIRE (grid.keyPressed (juce::KeyPress (juce::KeyPress::returnKey)));
    REQUIRE (grid.keyPressed (juce::KeyPress (juce::KeyPress::rightKey)));
    REQUIRE (src.value == 6);

    REQUIRE (grid.keyPressed (juce::KeyPress (juce::KeyPress::leftKey)));
    REQUIRE (src.value == 5);

    REQUIRE (grid.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
}

TEST_CASE ("a11y: empty grid (groups == 0) handles navigation and keys safely", "[telescope][a11y]")
{
    EmptyGridSource src;
    telescope::a11yui::A11yGrid grid;
    grid.setSource (&src);

    REQUIRE (grid.liveTitle().isNotEmpty());
    REQUIRE (grid.liveDescription().isEmpty());

    grid.keyPressed (juce::KeyPress (juce::KeyPress::endKey, juce::ModifierKeys::ctrlModifier, 0));
    grid.keyPressed (juce::KeyPress (juce::KeyPress::homeKey, juce::ModifierKeys::ctrlModifier, 0));
    grid.keyPressed (juce::KeyPress (juce::KeyPress::F1Key));
    grid.keyPressed (juce::KeyPress (juce::KeyPress::F5Key));
    grid.keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
    grid.keyPressed (juce::KeyPress ('+', juce::ModifierKeys(), '+'));
    grid.keyPressed (juce::KeyPress ('A', juce::ModifierKeys(), 'a'));

    REQUIRE_FALSE (src.badCall);
    REQUIRE (grid.group() == 0);
    REQUIRE (grid.row() == 0);
}

TEST_CASE ("a11y: PresetManager::saveUser reports failure on invalid names and succeeds on valid names", "[telescope][a11y]")
{
    telescope::TelescopeProcessor proc;
    auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                   .getChildFile ("periscope_audit_preset_test");
    tmp.deleteRecursively();

    ovni::presets::PresetManager pm (proc.apvts, "TEST", tmp);

    REQUIRE_FALSE (pm.saveUser (""));
    REQUIRE_FALSE (pm.saveUser ("   "));
    REQUIRE_FALSE (pm.saveUser ("."));
    REQUIRE_FALSE (pm.saveUser (".."));
    REQUIRE_FALSE (pm.saveUser ("///:***"));

    REQUIRE (pm.saveUser ("AuditValidPreset"));
    REQUIRE (tmp.getChildFile ("AuditValidPreset.preset").existsAsFile());

    tmp.deleteRecursively();
}

TEST_CASE ("a11y: setUiLensIndex updates state without host automation (PAR-05) and remembers cursors (RT-08)",
           "[telescope][a11y]")
{
    juce::MemoryBlock state;
    {
        telescope::TelescopeProcessor proc;
        auto* lensParam = proc.apvts.getParameter ("lens");
        REQUIRE (lensParam != nullptr);
        REQUIRE_FALSE (lensParam->isAutomatable());

        const int targetLens = (int) telescope::LensId::spectrogram;
        proc.setUiLensIndex (targetLens);
        REQUIRE (proc.uiLensIndex() == targetLens);
        REQUIRE (lensParam->getCurrentValueAsText() == "SPECTROGRAM");

        proc.setSavedLensCursor (targetLens, 2, 4);
        REQUIRE (proc.savedLensCursor (targetLens) == std::pair<int, int> { 2, 4 });
        proc.setSavedPluginPanelRow (3);
        REQUIRE (proc.savedPluginPanelRow() == 3);

        proc.getStateInformation (state);
    }

    telescope::TelescopeProcessor restored;
    restored.setStateInformation (state.getData(), (int) state.getSize());
    REQUIRE (restored.uiLensIndex() == (int) telescope::LensId::spectrogram);
    REQUIRE (restored.apvts.getParameter ("lens")->getCurrentValueAsText() == "SPECTROGRAM");

    restored.setUiLensIndex ((int) telescope::LensId::verdict);
    REQUIRE (restored.uiLensIndex() == (int) telescope::LensId::verdict);
    REQUIRE (restored.apvts.getRawParameterValue ("lens")->load() == (int) telescope::LensId::spectrogram);
    restored.setStateInformation (state.getData(), (int) state.getSize());
    REQUIRE (restored.uiLensIndex() == (int) telescope::LensId::spectrogram);
}

TEST_CASE ("a11y: setUiLensIndex survives PresetManager::saveUser and ABState::toggle (PAR-05)", "[telescope][a11y]")
{
    telescope::TelescopeProcessor proc;
    auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                   .getChildFile ("periscope_audit_lens_preset_test");
    tmp.deleteRecursively();

    // Verify user preset save/load preserves the lens chosen via setUiLensIndex.
    ovni::presets::PresetManager pm (proc.apvts, "TEST", tmp);
    pm.copyStateFn = [&proc] { return proc.copyStateWithUiLens(); };

    const int spectrumIdx = (int) telescope::LensId::spectrum;
    const int verdictIdx  = (int) telescope::LensId::verdict;
    proc.setUiLensIndex (spectrumIdx);
    REQUIRE (pm.saveUser ("LensRoundTrip"));

    proc.setUiLensIndex (0);
    REQUIRE (proc.uiLensIndex() == 0);
    const auto presetFile = tmp.getChildFile ("LensRoundTrip.preset");
    proc.presets().applyUserFile (presetFile);
    REQUIRE (proc.uiLensIndex() == spectrumIdx);

    // Reload with the cached lens and tree already matching the preset, but not the UI parameter.
    proc.setUiLensIndex (verdictIdx);
    REQUIRE (proc.uiLensIndex() == verdictIdx);
    REQUIRE (proc.apvts.getRawParameterValue ("lens")->load() == spectrumIdx);
    REQUIRE ((float) proc.apvts.state.getChildWithProperty ("id", "lens").getProperty ("value") == spectrumIdx);
    proc.presets().applyUserFile (presetFile);
    REQUIRE (proc.uiLensIndex() == spectrumIdx);

    // Verify A/B toggle snapshots and restores the lens chosen via setUiLensIndex.
    proc.ab().resync();   // slot A = spectrum, slot B starts as copy of A
    proc.ab().toggle();   // now on slot B
    proc.setUiLensIndex (verdictIdx);
    proc.ab().toggle();   // back to slot A (spectrum)
    REQUIRE (proc.uiLensIndex() == spectrumIdx);
    proc.ab().toggle();   // back to slot B (verdict)
    REQUIRE (proc.uiLensIndex() == verdictIdx);

    tmp.deleteRecursively();
}

TEST_CASE ("a11y: missing reference file is detected asynchronously off the message thread (M8)", "[telescope][a11y]")
{
    juce::MemoryBlock state;
    {
        telescope::TelescopeProcessor proc;
        const auto missing = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                 .getChildFile ("periscope_missing_ref_audit_test.wav");
        missing.deleteFile();
        proc.apvts.state.setProperty (telescope::TelescopeProcessor::kRefPath,
                                      missing.getFullPathName(), nullptr);
        proc.getStateInformation (state);
    }

    telescope::TelescopeProcessor reopened;
    reopened.prepareToPlay (48000.0, 512);
    reopened.setStateInformation (state.getData(), (int) state.getSize());
    REQUIRE (telescope::test::waitUntil ([&] { return ! reopened.referenceBusy(); }, 5000));

    REQUIRE (reopened.referenceMissingName() == "periscope_missing_ref_audit_test.wav");
    REQUIRE (reopened.referenceError().isEmpty());
    REQUIRE_FALSE (reopened.reference().read().refValid);
    reopened.releaseResources();
}
