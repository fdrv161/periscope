#include "presets/PresetManager.h"

namespace ovni::presets
{
PresetManager::PresetManager (juce::AudioProcessorValueTreeState& s, juce::String pn, juce::File udo)
    : apvts (s), pluginName (std::move (pn)), userDirOverride (std::move (udo))
{
    for (auto* p : apvts.processor.getParameters())
        if (auto* wid = dynamic_cast<juce::AudioProcessorParameterWithID*> (p))
            apvts.addParameterListener (wid->paramID, this);
    snapshot();
    rescanUser();
    if (juce::MessageManager::getInstanceWithoutCreating() != nullptr)
        startTimer (25);
}

PresetManager::~PresetManager()
{
    stopTimer();
    for (auto* p : apvts.processor.getParameters())
        if (auto* wid = dynamic_cast<juce::AudioProcessorParameterWithID*> (p))
            apvts.removeParameterListener (wid->paramID, this);
}

void PresetManager::resetToDefaults()
{
    // getDefaultValue()/setValueNotifyingHost() trabajan en valor NORMALIZADO (0..1) -> sirve para
    // floats, choices y bools por igual.
    for (auto* p : apvts.processor.getParameters())
        p->setValueNotifyingHost (p->getDefaultValue());
}

void PresetManager::snapshot()
{
    presetSnapshot.clearQuick();
    for (auto* p : apvts.processor.getParameters())
        presetSnapshot.add (p->getValue());

    modifiedDirty.store (false, std::memory_order_release);
    // Preserve automation that raced the snapshot read.
    if (differsFromSnapshot())
        modifiedDirty.store (true, std::memory_order_release);
}

bool PresetManager::differsFromSnapshot() const
{
    auto& params = apvts.processor.getParameters();
    if (presetSnapshot.size() != params.size()) return false;
    for (int i = 0; i < params.size(); ++i)
        if (std::abs (params[i]->getValue() - presetSnapshot[i]) > 1.0e-4f)
            return true;
    return false;
}

void PresetManager::parameterChanged (const juce::String&, float)
{
    modifiedDirty.store (true, std::memory_order_release);
}

void PresetManager::timerCallback()
{
    if (! modifiedDirty.exchange (false, std::memory_order_acq_rel))
        return;

    const bool modified = differsFromSnapshot();
    if (modified != cur.modified)
    {
        cur.modified = modified;
        sendChangeMessage();
    }
}

void PresetManager::applyFactory (int index)
{
    const auto& all = factoryPresets();
    if (index < 0 || index >= (int) all.size()) return;

    resetToDefaults();
    for (const auto& pp : all[(size_t) index].params)
        if (auto* p = apvts.getParameter (pp.id))
            p->setValueNotifyingHost (p->convertTo0to1 (pp.value));

    cur = { juce::String::fromUTF8 (all[(size_t) index].name), all[(size_t) index].category, false, false };   // UTF-8 crudo, no Latin-1
    globalIndex = index;
    snapshot();
    sendChangeMessage();
}

void PresetManager::next()
{
    const int total = numFactory() + users.size();
    if (total == 0) return;
    globalIndex = (globalIndex + 1) % total;
    if (globalIndex < numFactory()) applyFactory (globalIndex);
    else                            applyUserFile (users[globalIndex - numFactory()]);
}

void PresetManager::prev()
{
    const int total = numFactory() + users.size();
    if (total == 0) return;
    globalIndex = (globalIndex - 1 + total) % total;
    if (globalIndex < numFactory()) applyFactory (globalIndex);
    else                            applyUserFile (users[globalIndex - numFactory()]);
}

juce::File PresetManager::userDir() const
{
    if (userDirOverride != juce::File())
        return userDirOverride;
    // OJO: ~/Library/Audio/Presets puede ser root-owned en algunas Macs (no escribible) -> usamos
    // Application Support, que siempre es del usuario. Parametrizado por plugin (sello OVNI).
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
             .getChildFile ("Application Support/OVNI " + pluginName + "/User Presets");
}

void PresetManager::rescanUser()
{
    users.clear();
    auto d = userDir();
    if (d.isDirectory())
        for (auto& f : d.findChildFiles (juce::File::findFiles, false, "*.preset"))
            users.add (f);
}

void PresetManager::applyUserFile (const juce::File& f)
{
    if (auto xml = juce::XmlDocument::parse (f))
        if (xml->hasTagName (apvts.state.getType()))
        {
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
            if (onStateReplaced) onStateReplaced();
        }
    cur = { f.getFileNameWithoutExtension(), Category::Production, true, false };
    snapshot();
    sendChangeMessage();
}

bool PresetManager::saveUser (const juce::String& name)
{
    // Periscope: characters like \ / : * ? " < > | made the write fail silently or land in another folder.
    const auto safeName = juce::File::createLegalFileName (name).trim();
    if (safeName.isEmpty() || safeName == "." || safeName == "..")
        return false;

    auto d = userDir();
    if (! d.createDirectory().wasOk())
        return false;

    auto xml = (copyStateFn ? copyStateFn() : apvts.copyState()).createXml();
    if (xml == nullptr)
        return false;

    if (! d.getChildFile (safeName + ".preset").replaceWithText (xml->toString()))
        return false;

    rescanUser();
    return true;
}

void PresetManager::deleteUser (const juce::File& f)
{
    f.deleteFile();
    rescanUser();
}
}
