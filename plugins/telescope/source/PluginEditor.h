#pragma once
#include <array>
#include <atomic>
#include <memory>
#include "a11y/A11yWidgets.h"
#include "lenses/Lens.h"
#include "template/PluginEditorBase.h"
#include "ui/EyepieceIntro.h"
#include "ui/LensStrip.h"
#include "ui/ThemePreference.h"

namespace telescope
{
class TelescopeProcessor;

// ========================================================================================================
// Editor de TELESCOPE: el header del sello (power · SAVE · presets · A/B · S·M·L) que da el chasis, la
// TIRA DE LENTES a la izquierda y la vista de la lente activa ocupando el resto.
//
// El editor es también el que hace posible la "lente a demanda": al cambiar de lente le pasa al processor
// la máscara de módulos que esa lente necesita, así lo que no se ve no se calcula.
// ========================================================================================================
class TelescopeEditor : public ovni::PluginEditorBase,
                        private juce::AudioProcessorValueTreeState::Listener,
                        private juce::ValueTree::Listener
{
public:
    explicit TelescopeEditor (TelescopeProcessor& p);
    ~TelescopeEditor() override;

    // Avanza la animación de la lente a mano (snapshots headless: el timer no corre sin ventana).
    void pumpLensFrames (int n);

    // ================== INSTRUMENTACIÓN PARA LOS TESTS (56c) ==================
    // El idioma puede cambiar desde CUALQUIER hilo (un preset del host, la restauración del estado), y
    // `applyLanguage()` toca componentes: tiene que correr en el message thread SIEMPRE. Eso no se puede
    // comprobar desde afuera mirando píxeles —una pantalla correcta pintada desde el hilo equivocado se
    // ve igual, y falla en el host del usuario, no acá—, así que el editor deja dicho en qué hilo aplicó
    // la última vez y cuántas veces aplicó. Es lo mínimo que hace falsable la regla.
    bool         lastApplyWasOnMessageThread() const noexcept { return appliedOnMessageThread.load(); }
    int          languageApplyCount()          const noexcept { return applyCount.load(); }
    // Lo que la TIRA está mostrando (no lo que dice el árbol): son dos cosas distintas justamente cuando
    // el listener no llega, que es el bug que este flag persigue.
    juce::String stripLanguage() const { return strip.language(); }
    // La lente a la vista, para los tests de presupuesto del EDITOR ([editorbudget]): hace falta su
    // rectángulo para pintar el editor con el clip que deja un repaint de la lente, y su tick.
    Lens* activeLens() const noexcept { return lens.get(); }

    // ================== EL TEMA (F2 de la 0.2) ==================
    // Aplica el tema vigente (look::theme) a TODO: el marco del sello (FrameInk), el hue de familia, la tira
    // y la lente, que se vuelve a construir porque sus capas horneadas tienen los colores del tema anterior.
    void applyTheme();
    // Lo que hace el clic en la fila del tema: alterna, guarda la preferencia y avisa a las otras ventanas.
    void toggleTheme();

   #if TELESCOPE_HAS_EYEPIECE_INTRO
    // ================== T8 (F4 de la 0.2): la tarjeta que presenta a EYEPIECE, sólo en la Mac ==================
    // nullptr si no se mostró al abrir (ya se había visto, o el runner la tiene apagada). Ver ui/EyepieceIntro.h.
    EyepieceIntroCard* eyepieceIntro() const noexcept { return intro.get(); }
   #endif

protected:
    void layoutBody (juce::Rectangle<int> body) override;

private:
    void parameterChanged (const juce::String& id, float value) override;

    // 56b (D-50): el idioma se escucha en el ÁRBOL y no en el control que lo cambió. Así repintan la
    // tira y la lente visible venga de donde venga el cambio: el chip del pie, un preset, o el estado
    // que el host restaura al abrir la sesión. Un callback en el chip sólo cubriría el primero.
    void valueTreePropertyChanged (juce::ValueTree& tree, const juce::Identifier& prop) override;
    // El árbol entero cambió de lugar: es lo que dispara `apvts.replaceState()`, o sea la restauración
    // del estado por parte del host. Ver la nota del .cpp.
    void valueTreeRedirected (juce::ValueTree& tree) override;
    // Aplica el idioma garantizando el message thread, venga el aviso del hilo que venga.
    void applyLanguageSafely();
    void applyLanguage();
    void showLens (int index);
    void rebuildLens();
    std::unique_ptr<Lens> makeLens (LensId id);

    TelescopeProcessor&   proc;
    LensStrip             strip;
    std::unique_ptr<Lens> lens;
    int                   currentLens = -1;
    juce::Rectangle<int>  lensArea;
   #if TELESCOPE_HAS_EYEPIECE_INTRO
    std::unique_ptr<EyepieceIntroCard> intro;   // T8: arriba de la lente, abajo a la derecha
    void placeIntro();
   #endif

    // El aviso de cambio de tema (ThemePreference::changed) llega por un objeto aparte y no heredando
    // ChangeListener: la base ya lo hereda para los presets, y un segundo override los pisaría.
    struct ThemeListener : juce::ChangeListener
    {
        std::function<void()> fn;
        void changeListenerCallback (juce::ChangeBroadcaster*) override { if (fn) fn(); }
    } themeListener;

    std::atomic<bool> appliedOnMessageThread { true };
    std::atomic<int>  applyCount { 0 };

    // ================== ACCESSIBILITY (screen reader and keyboard) ==================
    // Invisible controls over the painted UI. Tab order: lens list, lens readings, plugin panel
    // (header, language, theme). Declared last, so they are destroyed first, while the lens and the sources
    // are still alive.
    struct LensListSource;    // rows of the lens list
    struct LensPanelSource;   // readings of the current lens
    struct PluginRowsSource;  // bypass, presets, A/B, size, language, theme
    std::unique_ptr<LensListSource>   lensListSource;
    std::unique_ptr<LensPanelSource>  lensPanelSource;
    std::unique_ptr<PluginRowsSource> pluginRowsSource;
    // Periscope (audit DLG-04): give the accessible preset popup menu a spoken window title.
    struct PresetMenuLaf final : juce::LookAndFeel_V4
    {
        void preparePopupMenuWindow (juce::Component& newWindow) override;
    } presetMenuLaf;

    a11yui::A11yGrid a11yLensList { juce::AccessibilityRole::list };
    a11yui::A11yGrid a11yPanel    { juce::AccessibilityRole::list };
    a11yui::A11yGrid a11yPlugin   { juce::AccessibilityRole::list };

    // Track background file analyses in the editor so switching lenses does not drop the completion speech.
    juce::uint32 a11yLastRefRev = 0;
    bool         a11yRefWasBusy = false;
    juce::uint32 a11yLastVerdictRev = 0;
    bool         a11yVerdictWasBusy = false;

    // Polls the lens a few times a second for messages to speak without a key press (file analysis finished).
    // A separate object rather than inheriting Timer, so the editor does not get a second timerCallback.
    struct A11yPoll : juce::Timer
    {
        std::function<void()> fn;
        void timerCallback() override { if (fn) fn(); }
    } a11yPoll;
    void pollLensEvents();

    void setupAccessibility();
    void layoutAccessibility();
    void focusA11y (juce::Component& target);
    void focusA11yLater (juce::Component& target);
    void cycleA11yFocus (juce::Component& from, bool forward);
    void focusGained (FocusChangeType) override;
    void showPresetMenuA11y();
    void showSaveDialogA11y();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TelescopeEditor)
};
}
