#include <catch2/catch_test_macros.hpp>
#include <thread>
#include "PluginProcessor.h"
#include "presets/PresetTypes.h"

TEST_CASE ("Preset changes from a worker are reflected only after message dispatch",
           "[telescope][presets]")
{
    telescope::TelescopeProcessor proc;
    auto& pm = proc.presets();
    pm.applyFactory (0);
    auto* gain = proc.apvts.getParameter ("inGain");
    REQUIRE (gain != nullptr);
    const float original = gain->getValue();
    const auto automate = [gain] (float value)
    {
        std::thread worker ([gain, value] { gain->setValueNotifyingHost (value); });
        worker.join();
    };

    automate (original < 0.5f ? 1.0f : 0.0f);
    REQUIRE_FALSE (pm.current().modified);
    juce::MessageManager::getInstance()->runDispatchLoopUntil (150);
    REQUIRE (pm.current().modified);

    automate (original);
    REQUIRE (pm.current().modified);
    juce::MessageManager::getInstance()->runDispatchLoopUntil (150);
    REQUIRE_FALSE (pm.current().modified);
}

TEST_CASE ("MIDI Program Change skips SysEx and defers only valid factory presets",
           "[telescope][presets][midi]")
{
    telescope::TelescopeProcessor proc;
    proc.prepareToPlay (48000.0, 64);
    const auto& all = ovni::presets::factoryPresets();
    REQUIRE (all.size() > 1);
    REQUIRE (all.size() <= 127);
    proc.presets().applyFactory (0);
    const auto first = juce::String::fromUTF8 (all[0].name);
    const auto second = juce::String::fromUTF8 (all[1].name);
    juce::AudioBuffer<float> audio (2, 64);
    audio.clear();
    juce::MidiBuffer midi;
    const juce::uint8 sysex[] { 0xF0, 0x7D, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0xF7 };
    const juce::uint8 valid[] { 0xCF, 1 };
    const juce::uint8 invalid[] { 0xC0, 127 };
    midi.addEvent (sysex, sizeof (sysex), 0);
    midi.addEvent (valid, sizeof (valid), 1);
    midi.addEvent (invalid, sizeof (invalid), 2);
    proc.processBlock (audio, midi);
    REQUIRE (proc.presets().current().name == first);
    juce::MessageManager::getInstance()->runDispatchLoopUntil (150);
    REQUIRE (proc.presets().current().name == second);
    REQUIRE_FALSE (proc.presets().current().modified);

    midi.clear();
    midi.addEvent (invalid, sizeof (invalid), 0);
    proc.processBlock (audio, midi);
    juce::MessageManager::getInstance()->runDispatchLoopUntil (150);
    REQUIRE (proc.presets().current().name == second);
    proc.releaseResources();
}
