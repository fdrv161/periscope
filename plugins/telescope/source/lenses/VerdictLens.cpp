#include "lenses/VerdictLens.h"
#include "lenses/NoteName.h"
#include "lenses/Look.h"
#include "PluginProcessor.h"
#include "a11y/ReferenceCompare.h"
#include "a11y/SpokenFormat.h"
#include "ui-kit/Fonts.h"
#include "ui-kit/Theme.h"
#include <algorithm>
#include <cmath>

namespace telescope
{
namespace
{
namespace th = telescope::look::tint;   // F2: el tema vigente (Look.h)

constexpr const char* kAudioFilter = "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3;*.m4a;*.aac;*.caf;*.wma";
const juce::String kDot = juce::String::fromUTF8 ("  \xc2\xb7  ");
const juce::String kDotTight = juce::String::fromUTF8 (" \xc2\xb7 ");   // 57d — la fila colapsada

// Las tres marcas de severidad del spec §5.8. Se dibujan como texto y no como iconos: entran en
// cualquier tamaño, se copian con el texto y no hay que hornear nada.
const juce::String kBadgeBad  = juce::String::fromUTF8 ("\xe2\x97\x8f");   // ●
const juce::String kBadgeWarn = juce::String::fromUTF8 ("\xe2\x9a\xa0");   // ⚠
const juce::String kBadgeInfo = juce::String::fromUTF8 ("\xe2\x97\x8b");   // ○
const juce::String kTickOk    = juce::String::fromUTF8 ("\xe2\x9c\x93");   // ✓
const juce::String kTickFail  = juce::String::fromUTF8 ("\xe2\x9c\x97");   // ✗

juce::Colour colourFor (rules::Severity s)
{
    switch (s)
    {
        case rules::Severity::bad:  return look::alert;
        case rules::Severity::warn: return look::caution;
        default:                    return look::txtSecondary;
    }
}

juce::String badgeFor (rules::Severity s)
{
    switch (s)
    {
        case rules::Severity::bad:  return kBadgeBad;
        case rules::Severity::warn: return kBadgeWarn;
        default:                    return kBadgeInfo;
    }
}

juce::String signed1 (float v) { return juce::String (v > 0.0f ? "+" : "") + juce::String (v, 1); }
}

const juce::ValueTree& VerdictLens::stateTree() const { return processor.apvts.state; }

juce::String VerdictLens::ph (const char* key) const
{
    return juce::String::fromUTF8 (
        Verdict::translate (key, processor.verdictLanguage().toRawUTF8()).c_str());
}

VerdictLens::VerdictLens (TelescopeProcessor& p) : Lens (12), processor (p)
{
    // 12 fps y no 30: acá no se anima nada, se relee un informe que cambia una vez por segundo.
    //
    // settleHold 2 (antes 40, "para que la lente no se duerma entre segundo y segundo"): dormirse no pierde
    // nada — el timer sigue llamando a advanceFrame con el repaint en pausa, y el segundo nuevo la
    // despierta. Con 40 cuadros de cola y un cambio cada 12, la pausa no llegaba nunca: VERDICT repintaba
    // 12 veces por segundo un informe idéntico, también en silencio (prompt 96). Como no hay animación, el
    // dibujo es el mismo; sólo deja de repetirse.
    setSettleHold (2);
}

// Periscope (audit H1): as in TonalBalanceLens, the file dialog and the frame timer go before any member.
VerdictLens::~VerdictLens()
{
    stopAnimation();
    chooser.reset();
}

//======================================================================================== geometría
VerdictLens::Zones VerdictLens::zonesFor (int w, int h) const
{
    Zones z;
    auto body = juce::Rectangle<int> (0, 0, w, h).reduced (th::padIn);

    const auto m = look::metricsFor (w);
    const int rowH = juce::jlimit (22, 30, h / 22);
    z.footer = body.removeFromBottom (rowH);
    // F2b de la 0.2 · EL PIE TIENE SU RENGLÓN. Se dibujaba en una caja de 11 px que arrancaba 12 px arriba de los
    // botones, y la lista terminaba 8 px arriba de ellos: se pisaban 4 px. Con la letra de 9 px de la 0.1 no se
    // notaba; con el piso de 11 px de la F2 el pie quedó ENCIMA del último renglón de la lista (el que asoma por
    // el scroll) y las letras se mezclaban. En la Mac la tinta caía justo afuera de la franja que mira
    // «VERDICT envuelve el texto de verdad y no se come el margen»; en Windows la fuente cae 1 px más arriba y
    // 3 píxeles entraban (corridas 36227358851 y 36260410000). Ahora el pie es una zona del layout, con aire
    // contra la lista, y el test verifica que no se toquen.
    body.removeFromBottom (2);
    z.note = body.removeFromBottom ((int) std::ceil (look::legible (m.textMicro + 0.5f)) + 1);
    body.removeFromBottom (4);

    auto foot = z.footer;
    const int gap = 6;
    const int bw = juce::jmin (150, (foot.getWidth() - gap * (kNumControls - 1)) / kNumControls);
    for (int i = 0; i < kNumControls; ++i)
    {
        z.button[i] = foot.removeFromLeft (bw);
        foot.removeFromLeft (gap);
    }

    z.head = body.removeFromTop (kHeadH);
    body.removeFromTop (th::padIn / 2);
    // 57d — el TITULAR, fijo entre la cabecera y la lista: no se va con el scroll, porque es la cuenta de
    // todo lo que hay abajo.
    z.headline = body.removeFromTop ((int) std::ceil (m.textBody + 1.0f) + 6);
    body.removeFromTop (4);
    z.list = body;
    return z;
}

int VerdictLens::textHeightOf (int i) const noexcept
{
    return (i >= 0 && i < (int) lines.size()) ? lines[(size_t) i].textHeight : 0;
}

int VerdictLens::wrappedLinesOf (int i) const noexcept
{
    return (i >= 0 && i < (int) lines.size()) ? lines[(size_t) i].layout.getNumLines() : 0;
}

float VerdictLens::layoutHeightOf (int i) const noexcept
{
    return (i >= 0 && i < (int) lines.size()) ? lines[(size_t) i].layout.getHeight() : 0.0f;
}

juce::String VerdictLens::lineTextOf (int i) const
{
    return (i >= 0 && i < (int) lines.size()) ? lines[(size_t) i].text : juce::String();
}

juce::String VerdictLens::headlineText() const
{
    return juce::String::fromUTF8 (rep.summary.headline.c_str());
}

void VerdictLens::resized()
{
    zones = zonesFor (getWidth(), getHeight());
    buildLines();
    Lens::resized();
}

//======================================================================================== el informe
void VerdictLens::rebuildReport()
{
    const auto lang = processor.verdictLanguage();
    Verdict::Inputs in;
    in.language          = lang.toRawUTF8();
    in.targetIndex       = processor.targetIndex();
    in.clipThresholdDbtp = processor.clipThresholdDbtp();

    // The live comparison frame only refreshes on audio hops.
    const auto refFrame = processor.referenceCurve();
    reportLraValid = false;

    if (processor.verdictMode() == TelescopeProcessor::verdictFile)
    {
        // MODO ARCHIVO: las filas y los agregados salen del análisis offline, con tiempos exactos.
        auto a = lastFileBusy || processor.verdictFilePath().isEmpty() ? FileAnalysis{} : processor.verdictAnalysis();
        if (a.valid && ! a.secondRows.empty())
        {
            in.aggregates  = Verdict::aggregatesFrom (a);
            rows.swap (a.secondRows);
            reportLraValid = hasLraReading (a.shortTermMax, a.lra);
            in.rows        = rows.data();
            in.n           = (int) rows.size();
            in.firstSecond = 0;
            // La referencia de TONAL BALANCE se usa igual si está cargada: es la mejor línea de base que
            // hay, y no depende de por dónde entró el material que se está juzgando.
            if (refFrame.refValid) in.ref = &refFrame;
            rep = Verdict::evaluate (in);
            return;
        }
        rows.clear();
        rep = VerdictReport{};
        rep.footer = Verdict::translate ("footer", lang.toRawUTF8());
        return;
    }

    // MODO EN VIVO: la historia por segundo desde el último RESET.
    int first = 0;
    processor.secondHistory().copyLatest (rows, SecondHistory::kCapacity, &first);
    in.aggregates  = processor.analysis().read();
    const auto& loudness = in.aggregates.loudness;
    reportLraValid = hasLraReading (loudness.shortTermMax, loudness.lra);
    in.rows        = rows.data();
    in.n           = (int) rows.size();
    in.firstSecond = first;
    if (refFrame.refValid) in.ref = &refFrame;
    rep = Verdict::evaluate (in);
}

// ========================================================================================================
// DE HALLAZGOS A LÍNEAS. Se arma una vez por informe (no por frame): son varias decenas de `juce::String`
// y medir texto es lo caro de esta lente.
// ========================================================================================================
// El texto ENVUELTO. Un TextLayout con ancho fijo y alto libre: JUCE parte por palabra donde no entra,
// que es lo que `drawFittedText` justamente NO hace (comprime la tipografía hasta que entre en las
// líneas que le pidas). Es la misma llamada que usa el que mide y el que dibuja.
juce::TextLayout VerdictLens::layoutFor (const juce::String& text, float fontHeight, int width,
                                         juce::Colour colour)
{
    juce::AttributedString a;
    a.setWordWrap (juce::AttributedString::byWord);
    a.setJustification (juce::Justification::topLeft);
    a.append (text, look::tabularFont (fontHeight), colour);

    juce::TextLayout l;
    l.createLayout (a, (float) juce::jmax (60, width));
    return l;
}

void VerdictLens::buildLines()
{
    lines.clear();

    // F5 (D-122): sin audio sobre la compuerta el motor no evaluó nada, y la lista queda VACÍA: ni los títulos
    // de sección con su «nada fuera de rango», que también es una afirmación sobre lo medido. La cabecera dice
    // por qué (esperando audio, o el archivo sin audio).
    if (! rep.summary.heard)
    {
        collapsedWithin = false;
        contentH = 0;
        scroll   = 0;
        return;
    }
    const auto lang = processor.verdictLanguage();
    const auto m = look::metricsFor (juce::jmax (200, getWidth()));
    const int textW = textWidthFor (juce::jmax (200, zones.list.getWidth()));

    // El alto REAL del texto envuelto, redondeado hacia arriba. Devuelve el layout ya armado para que
    // el que dibuja no lo vuelva a calcular: medir y pintar son literalmente la misma cuenta.
    const auto wrap = [&] (Line& l, juce::Colour c)
    {
        l.layout = layoutFor (l.text, m.textBody - 0.5f, textW, c);
        l.textHeight = juce::jmax (14, (int) std::ceil (l.layout.getHeight()) + 2);
        return l.textHeight;
    };

    const auto addSection = [&] (rules::Section sec, const char* key)
    {
        Line l;
        l.kind   = Line::section;
        l.text   = juce::String::fromUTF8 (Verdict::translate (key, lang.toRawUTF8()).c_str());
        l.colour = look::dataLine;
        l.height = 22;
        lines.push_back (l);

        int count = 0;
        for (const auto& f : rep.findings)
        {
            if (f.section != sec) continue;
            ++count;
            Line r;
            r.kind     = (sec == rules::Section::translate) ? Line::deviceRow : Line::finding;
            r.text     = juce::String::fromUTF8 (f.text.c_str());
            r.evidence = juce::String::fromUTF8 (f.evidence.c_str());
            r.colour   = colourFor (f.severity);
            r.badge    = badgeFor (f.severity);

            if (sec == rules::Section::translate)
            {
                // Las cajas usan ✓ / ⚠ / ✗ en vez de ● ⚠ ○: no son defectos, son pronósticos.
                for (const auto& d : rep.devices)
                    if (d.id == f.ruleId)
                        r.badge = d.verdict == devices::DeviceVerdict::ok   ? kTickOk
                                : (d.verdict == devices::DeviceVerdict::fail ? kTickFail : kBadgeWarn);
            }

            r.height = wrap (r, look::txtPrimary) + 13;   // + la línea de evidencia
            lines.push_back (r);
        }

        if (count == 0)
        {
            Line n;
            n.kind   = Line::note;
            n.text   = juce::String::fromUTF8 (Verdict::translate ("none", lang.toRawUTF8()).c_str());
            n.colour = look::txtTertiary;
            n.height = wrap (n, look::txtTertiary);
            lines.push_back (n);
        }
    };

    // ===== 57d · "DENTRO DE RANGO", ANTES QUE NADA =====
    //
    // Lo que se evaluó y quedó dentro de rango se dice PRIMERO y compacto: una fila por regla, sin la línea de
    // evidencia debajo (la frase ya trae su número y su límite) y en el cuerpo chico. El ✓ va en gris
    // secundario y no en verde: es una medición, no un premio.
    //
    // CUÁNDO SE COLAPSA a UNA fila ("Within range: transients · body · …"): cuando el ALTO no alcanza. Dos
    // casos, los dos medidos sobre el tamaño LÓGICO de la lente:
    //   · métricas S (lienzo de menos de 740 px de ancho): con el cuerpo chico la sección desplegada se come
    //     casi toda la lista (594×376: 12 líneas = más del 90 %) y lo que hay que revisar queda fuera de vista;
    //   · en M y en L, si la desplegada pasa `kWithinMaxShare` del alto de la lista (820×562 con las doce
    //     líneas: 52 %, se despliega).
    // OJO con "tamaño S": los zooms S / M / L del editor ESCALAN el lienzo entero (PluginEditorBase::
    // applyZoom pone un transform sobre un canvas de tamaño base), así que en el editor la lente mide lo mismo
    // en los tres zooms y la sección va desplegada en los tres — S es M más chico, no una lista más corta. Las
    // métricas S aparecen con el lienzo flexible (setFlexibleCanvas) en una ventana chica.
    collapsedWithin = false;
    if (! rep.strengths.empty())
    {
        const auto t = [&] (const std::string& key)
        { return juce::String::fromUTF8 (Verdict::translate (key.c_str(), lang.toRawUTF8()).c_str()); };

        // La fila compacta avanza lo que mide su texto (no el mínimo de 14 de las frases con evidencia), y
        // reserva la misma caja que el resto de las filas: medir y pintar siguen siendo la misma cuenta.
        const auto compact = [&] (Line& l)
        {
            l.layout     = layoutFor (l.text, m.textSmall, textW, look::txtSecondary);
            l.textHeight = juce::jmax (14, (int) std::ceil (l.layout.getHeight()) + 2);
            l.height     = juce::jmax (12, (int) std::ceil (l.layout.getHeight()));
        };

        std::vector<Line> expanded;
        {
            Line title;
            title.kind   = Line::section;
            title.text   = t ("section.within");
            title.colour = look::dataLine;
            title.height = 22;
            expanded.push_back (title);
        }
        for (const auto& s : rep.strengths)
        {
            Line r;
            r.kind     = Line::strength;
            r.text     = juce::String::fromUTF8 (s.text.c_str());
            r.evidence = juce::String::fromUTF8 (s.evidence.c_str());
            r.colour   = look::txtSecondary;
            r.badge    = kTickOk;
            compact (r);
            expanded.push_back (r);
        }

        int expandedH = 0;
        for (const auto& l : expanded) expandedH += l.height + kRowGap;
        collapsedWithin = m.size == look::Size::s
                       || (float) expandedH > kWithinMaxShare * (float) juce::jmax (1, zones.list.getHeight());

        if (! collapsedWithin)
        {
            lines.insert (lines.end(), expanded.begin(), expanded.end());
        }
        else
        {
            juce::StringArray names;
            for (const auto& s : rep.strengths)
                names.add (t (std::string ("within.") + rules::rule (s.ruleId).name));

            Line one;
            one.kind   = Line::strength;
            one.text   = t ("section.within") + ": " + names.joinIntoString (kDotTight);
            one.colour = look::txtSecondary;
            one.badge  = kTickOk;
            compact (one);
            lines.push_back (one);
        }
    }

    addSection (rules::Section::feel,      "section.feel");
    addSection (rules::Section::translate, "section.translate");
    addSection (rules::Section::missing,   "section.missing");

    contentH = 0;
    for (const auto& l : lines) contentH += l.height + kRowGap;
    contentH += kSecGap * 2;
    scroll = juce::jlimit (0, juce::jmax (0, contentH - zones.list.getHeight()), scroll);
}

bool VerdictLens::advanceFrame()
{
    // El informe se REHACE cuando cambió algo que puede cambiarlo, no todos los frames: evaluar 21 reglas
    // sobre 600 filas doce veces por segundo sería tirar CPU para escribir lo mismo.
    const auto  lang     = processor.verdictLanguage();
    const int   mode     = processor.verdictMode();
    const auto  target   = processor.targetIndex();
    const auto  clip     = processor.clipThresholdDbtp();
    const bool  fileBusy = processor.verdictFileBusy();
    const auto  fileRev  = fileBusy ? lastFileRev : processor.verdictFileRevision();
    const bool  refReady = ! processor.referenceBusy() && processor.referencePath().isNotEmpty();
    const auto  refRev   = refReady ? processor.referenceRevision() : 0u;
    bool liveChanged = false;
    if (mode == TelescopeProcessor::verdictLive)
    {
        const auto frame = processor.analysis().read();
        liveChanged = frame.secondsAnalysed != lastSeconds
                   || hasLraReading (frame.loudness.shortTermMax, frame.loudness.lra) != reportLraValid;
        lastSeconds = frame.secondsAnalysed;
    }

    const bool changed = liveChanged || mode != lastMode || target != lastTarget || clip != lastClipThreshold
                      || lang != lastLanguage || fileRev != lastFileRev || fileBusy != lastFileBusy
                      || refRev != lastRefRev;

    if (changed)
    {
        lastTarget   = target;
        lastClipThreshold = clip;
        lastFileBusy = fileBusy;
        lastMode     = mode;
        lastLanguage = lang;
        lastFileRev  = fileRev;
        lastRefRev   = refRev;
        rebuildReport();
        buildLines();
    }

    // Mientras un archivo se analiza hay que seguir repintando: la barra de progreso se mueve aunque el
    // informe todavía sea el mismo.
    return changed || fileBusy;
}

//======================================================================================== estado
juce::String VerdictLens::stateText() const
{
    const auto lang = processor.verdictLanguage();

    if (! dropMessage.isEmpty()) return dropMessage;

    if (processor.verdictMode() == TelescopeProcessor::verdictFile)
    {
        if (processor.verdictFileBusy())
            return ph ("ui.analysing") + processor.verdictFileName() + "  "
                 + juce::String ((int) std::lround (processor.verdictFileProgress() * 100.0f)) + " %";

        const auto err = processor.verdictFileError();
        if (err.isNotEmpty()) return ph ("ui.unreadable") + err;

        if (processor.verdictFilePath().isEmpty())
            return ph ("ui.drop");

        auto t = juce::String::fromUTF8 (Verdict::translate ("mode.file", lang.toRawUTF8()).c_str())
               + kDot + processor.verdictFileName();
        // F5 (D-122): el archivo se analizó entero y no tiene audio sobre la compuerta: la lista queda vacía,
        // y esto dice por qué.
        if (rep.summary.secondsTotal > 0 && ! rep.summary.heard)
            t << kDot << ph ("ui.silent");
        return t;
    }

    const auto s = juce::String::fromUTF8 (Verdict::translate ("mode.live", lang.toRawUTF8()).c_str());
    // F4 (T4) + F5 (D-122): segundos hay, pero ninguno con audio sobre la compuerta: no se está midiendo nada
    // todavía, y el motor dejó el informe vacío (con `seconds` en 0: el silencio no cuenta como analizado).
    if (rep.summary.secondsTotal > 0 && ! rep.summary.heard)
        return s + kDot + ph ("ui.waiting");
    if (rep.summary.seconds <= 0)
        return s + kDot + ph ("ui.nosecs");
    return s + kDot + juce::String (rep.summary.seconds) + " s";
}

//======================================================================================== controles
void VerdictLens::chooseAudioFile (bool reference, bool fromA11y)
{
    chooser = std::make_unique<juce::FileChooser> (
        reference ? a11ytext::T ("Load reference file") : ph ("ui.choose"), juce::File(), kAudioFilter);

    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe = juce::Component::SafePointer<VerdictLens> (this), reference, fromA11y]
                          (const juce::FileChooser& fc)
                          {
                              if (safe == nullptr) return;
                              const auto f = fc.getResult();
                              if (f.existsAsFile())
                              {
                                  if (reference) safe->processor.loadReference (f);
                                  else           safe->processor.loadVerdictFile (f);
                              }
                              if (fromA11y && safe->onA11yDialogClosed) safe->onA11yDialogClosed();
                          });
}

void VerdictLens::pressControl (int control, bool fromA11y)
{
    dropMessage.clear();

    if (control == ctrlReset)
    {
        processor.resetAnalysis();
        lastSeconds = 0xffffffffu;   // el informe se rehace de cero en el próximo frame
    }
    else if (control == ctrlMode)
    {
        processor.setVerdictMode (processor.verdictMode() == TelescopeProcessor::verdictLive
                                    ? TelescopeProcessor::verdictFile : TelescopeProcessor::verdictLive);
    }
    else if (control == ctrlLoad)
    {
        chooseAudioFile (false, fromA11y);
    }
    else return;

    lastMode = -1;   // fuerza el rehacer del informe
    repaint();
}

void VerdictLens::mouseDown (const juce::MouseEvent& e)
{
    for (int i = 0; i < kNumControls; ++i)
        if (zones.button[i].contains (e.getPosition())) { pressControl (i); return; }
}

void VerdictLens::mouseMove (const juce::MouseEvent& e)
{
    int h = -1;
    for (int i = 0; i < kNumControls; ++i)
        if (zones.button[i].contains (e.getPosition())) h = i;
    if (h != hovered) { hovered = h; repaint(); }
}

void VerdictLens::mouseExit (const juce::MouseEvent&) { hovered = -1; repaint(); }

void VerdictLens::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    const int max = juce::jmax (0, contentH - zones.list.getHeight());
    const int want = juce::jlimit (0, max, scroll - (int) std::lround (w.deltaY * 90.0f));
    if (want != scroll) { scroll = want; repaint(); }
}

//======================================================================================== drag & drop
bool VerdictLens::isInterestedInFileDrag (const juce::StringArray& files) { return files.size() == 1; }
void VerdictLens::fileDragEnter (const juce::StringArray&, int, int) { dragOver = true; repaint(); }
void VerdictLens::fileDragExit (const juce::StringArray&)            { dragOver = false; repaint(); }

void VerdictLens::filesDropped (const juce::StringArray& files, int, int)
{
    dragOver = false;
    dropMessage.clear();
    if (files.isEmpty()) { repaint(); return; }

    const juce::File f (files[0]);
    if (! f.existsAsFile())
    {
        dropMessage = ph ("ui.notafile");
        repaint();
        return;
    }

    // NO se filtra por extensión: un AIFF llamado .dat tiene que poder entrar. Lo que sí se hace es
    // rechazar de entrada lo que seguro no es audio, con el motivo, en vez de dejar que el analizador
    // devuelva "formato no reconocido" tres segundos después.
    const auto ext = f.getFileExtension().toLowerCase();
    if (ext == ".txt" || ext == ".md" || ext == ".pdf" || ext == ".json" || ext == ".xml")
    {
        dropMessage = juce::String::fromUTF8 ("\"") + f.getFileName()
                    + ph ("ui.notaudio") + ext + ")";
        repaint();
        return;
    }

    processor.loadVerdictFile (f);
    lastMode = -1;
    repaint();
}

//======================================================================================== capa estática
void VerdictLens::renderStatic (juce::Graphics& g, int width, int height)
{
    zones = zonesFor (width, height);

    const auto m = look::metricsFor (width);
    g.setColour (look::well);
    g.fillRect (0, 0, width, height);

    // El separador de la cabecera es de la jerarquía MAYOR (lo que estructura la pantalla); los de
    // sección, más abajo, son de la MENOR. Antes los dos eran `theme::line` y el panel se leía como una
    // lista plana, que es el problema exacto que Look.h vino a resolver en las otras doce lentes.
    look::hLine (g, (float) zones.head.getX(), (float) zones.head.getRight(),
                 look::snap1px ((float) zones.head.getBottom() + 2.0f, look::physicalScale (g)),
                 look::gridMajor, m.gridMajorW);
}

// F5b (D-126): el botón MODO dice el modo entero. Tomaba la primera palabra de `mode.live` («EN VIVO (desde
// RESET)» → «EN», que en castellano se lee «inglés»; «AO» en portugués, «DAL» en italiano): cada idioma tiene su
// rótulo corto, y [modo] verifica que entre en S, M y L a 100, 125 y 150 %.
juce::String VerdictLens::modeButtonText (int verdictMode, const juce::String& language)
{
    const char* key = verdictMode == TelescopeProcessor::verdictFile ? "mode.file.short" : "mode.live.short";
    return juce::String::fromUTF8 (Verdict::translate (key, language.toRawUTF8()).c_str());
}

//======================================================================================== capa viva
// La cadena de TONALIDAD de la cabecera, como función y no como cuatro líneas adentro del pintado: es lo
// que el test compara contra lo que pone CQT en su pie. Hasta el 56b eran dos códigos distintos —acá un
// array local de letras inglesas, allá NoteName.h— y decían cosas distintas en cinco de los seis idiomas.
juce::String VerdictLens::keyText (int tonic, int mode, const juce::String& language)
{
    if (tonic < 0 || tonic > 11 || mode < 0) return "--";
    // La MISMA función que CQT y SPIRAL. El array local de letras inglesas que vivía acá hacía que la
    // misma tonalidad saliera "Do menor" en CQT y "C menor" en VERDICT, en la misma pantalla.
    return keyLabel (tonic, mode, language);
}

void VerdictLens::paintHead (juce::Graphics& g) const
{
    const auto& s = rep.summary;
    auto area = zones.head;

    const auto m = look::metricsFor (getWidth());
    // TABULAR de verdad (Look.h): son cinco cifras que cambian juntas y a distinto ancho — con una
    // proporcional, "I -14.6" y "I -8.4" corren de lugar a LRA, PLR y todo lo que sigue en cada frame.
    g.setFont (look::tabularFont (m.textNumber - 2.0f));
    g.setColour (look::txtPrimary);

    // LA CABECERA TABULAR (spec §5.8): I · LRA · PLR · correlación · tonalidad. Es el contexto sin el cual
    // las frases de abajo no significan nada — y es lo único que se muestra sin regla, porque son las
    // mediciones mismas. Periscope: the text itself is built in headTopText, which speech reads too.

    // F5 (D-122): sin audio sobre la compuerta, la cabecera muestra SÓLO el estado. Las dos líneas de números
    // dejan su lugar vacío (el estado no salta de renglón): con ceros no hay nada que resumir.
    const auto topRow = area.removeFromTop (18);
    const auto subRow = area.removeFromTop (14);
    if (s.heard)
    {
        look::drawTextLine (g, headTopText(), topRow, juce::Justification::centredLeft);

        g.setFont (look::tabularFont (m.textSmall));
        g.setColour (look::txtSecondary);
        look::drawTextLine (g, headSubText(), subRow, juce::Justification::centredLeft);
    }

    g.setFont (look::tabularFont (m.textSmall));   // el estado, en el cuerpo chico haya o no números arriba
    g.setColour (look::txtTertiary);
    look::drawTextLine (g, stateText(), area, juce::Justification::centredLeft);
}

// Share the tabular header between painting and speech.
juce::String VerdictLens::headTopText() const
{
    const auto& s = rep.summary;
    if (! s.heard) return {};
    const auto key = keyText (s.keyTonic, s.keyMode, processor.verdictLanguage());
    juce::String top;
    top << "I " << (s.integrated <= kSilenceDb + 1.0f ? juce::String ("--") : signed1 (s.integrated)) << " LUFS";
    if (reportLraValid) top << kDot << "LRA " << juce::String (s.lra, 1) << " LU";
    top << kDot << "PLR " << juce::String (s.plr, 1) << " dB"
        << kDot << "corr " << juce::String (s.corr, 2)
        << kDot << key;
    return top;
}

// Cuántos segundos, y CONTRA QUÉ se comparó la sección 1. Lo segundo no es un detalle: es la diferencia entre
// "no se parece al resto de tu mezcla" y "no se parece a tu referencia".
juce::String VerdictLens::headSubText() const
{
    const auto& s = rep.summary;
    if (! s.heard) return {};

    const auto lang = processor.verdictLanguage();
    juce::String sub = juce::String::fromUTF8 (s.text.c_str());
    sub << kDot << juce::String::fromUTF8 (Verdict::translate (s.usedReference ? "baseline.reference"
                                                                              : "baseline.trend",
                                                              lang.toRawUTF8()).c_str());
    if (s.truePeakMax > kSilenceDb + 1.0f)
        sub << kDot << "TP " << signed1 (s.truePeakMax) << " dBTP";
    return sub;
}

// ===== 57d · EL TITULAR =====
// La cuenta, a la izquierda y en el cuerpo del panel; su evidencia (`headline · n/m`), en gris y a la derecha,
// como la de cualquier hallazgo. Sin un segundo analizado el motor lo deja vacío y acá no se dibuja nada: la
// línea de estado de la cabecera ya dice que todavía no hay segundos.
void VerdictLens::paintHeadline (juce::Graphics& g) const
{
    if (rep.summary.headline.empty() || zones.headline.isEmpty()) return;

    const auto m = look::metricsFor (getWidth());
    auto area = zones.headline;

    const auto evidence = juce::String::fromUTF8 (rep.summary.headlineEvidence.c_str());
    g.setFont (look::tabularFont (m.textMicro + 0.5f));
    const int evW = (int) std::ceil (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), evidence)) + 2;
    if (evW < area.getWidth() / 3)
    {
        g.setColour (look::txtTertiary);
        look::drawTextLine (g, evidence, area.removeFromRight (evW), juce::Justification::centredRight);
        area.removeFromRight (8);
    }

    g.setColour (look::txtPrimary);
    g.setFont (look::tabularFont (m.textBody + 1.0f));
    look::drawTextLine (g, juce::String::fromUTF8 (rep.summary.headline.c_str()), area, juce::Justification::centredLeft);
}

void VerdictLens::paintList (juce::Graphics& g) const
{
    juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (zones.list);

    const auto m = look::metricsFor (getWidth());
    const int  textW = textWidthFor (zones.list.getWidth());
    int y = zones.list.getY() - scroll;
    const int x = zones.list.getX();
    const int w = zones.list.getWidth();

    for (const auto& l : lines)
    {
        const int bottom = y + l.height;
        if (bottom >= zones.list.getY() && y <= zones.list.getBottom())
        {
            if (l.kind == Line::section)
            {
                g.setColour (l.colour);
                g.setFont (look::labelFont (m.textSmall + 1.0f));
                // F5b (D-126): look::upper y no toUpperCase, que depende del locale del host («CóMO SE VA A SENTIR»).
                look::drawTextLine (g, look::upper (l.text), { x, y + 4, w, 14 }, juce::Justification::topLeft);
                look::hLine (g, (float) x, (float) (x + w),
                             look::snap1px ((float) (y + 20), look::physicalScale (g)),
                             look::gridMinor, m.gridMinorW);
            }
            else if (l.kind == Line::note)
            {
                l.layout.draw (g, juce::Rectangle<float> ((float) (x + kTextIndent), (float) y,
                                                          (float) textW, (float) l.textHeight));
            }
            else if (l.kind == Line::strength)
            {
                // 57d — "Dentro de rango": ✓ en gris secundario, cuerpo chico y sin evidencia debajo.
                g.setColour (l.colour);
                g.setFont (look::tabularFont (m.textSmall + 0.5f));
                look::drawTextLine (g, l.badge, { x, y, 18, 14 }, juce::Justification::topLeft);
                l.layout.draw (g, juce::Rectangle<float> ((float) (x + kTextIndent), (float) y,
                                                          (float) textW, (float) l.textHeight));
            }
            else
            {
                g.setColour (l.colour);
                g.setFont (look::tabularFont (m.textBody + 0.5f));
                look::drawTextLine (g, l.badge, { x, y, 18, 14 }, juce::Justification::topLeft);

                const int textH = l.textHeight;
                l.layout.draw (g, juce::Rectangle<float> ((float) (x + kTextIndent), (float) y,
                                                          (float) textW, (float) textH));

                // LA EVIDENCIA, en gris, debajo: el número y el id de la regla. Sin esto la frase sería
                // una opinión, y con esto es una medición con su procedencia (D-47).
                g.setColour (look::txtTertiary);
                g.setFont (look::tabularFont (m.textMicro + 0.5f));
                look::drawTextLine (g, l.evidence, { x + kTextIndent, y + textH, textW, 12 },
                                    juce::Justification::topLeft);
            }
        }
        y = bottom + kRowGap;
    }

    // La barra de desplazamiento, sólo si hace falta.
    const int max = contentH - zones.list.getHeight();
    if (max > 0)
    {
        const float frac = (float) zones.list.getHeight() / (float) contentH;
        const int barH = juce::jmax (24, (int) ((float) zones.list.getHeight() * frac));
        const int barY = zones.list.getY()
                       + (int) ((float) (zones.list.getHeight() - barH) * ((float) scroll / (float) max));
        g.setColour (look::dataLine.withAlpha (0.28f));
        g.fillRoundedRectangle ((float) (zones.list.getRight() - 3), (float) barY, 3.0f, (float) barH, 1.5f);
    }
}

void VerdictLens::paintButton (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& label,
                               const juce::String& value, bool hovered_) const
{
    const auto m = look::metricsFor (getWidth());
    const auto r = area.toFloat();
    g.setColour (look::surfaceHi);
    g.fillRoundedRectangle (r, m.radius);
    g.setColour (look::dataLine.withAlpha (hovered_ ? 0.55f : 0.24f));
    g.drawRoundedRectangle (r.reduced (0.5f), m.radius, 1.0f);
    if (hovered_)
    {
        g.setColour (look::dataLine.withAlpha (th::state::hoverGlow));
        g.fillRoundedRectangle (r, m.radius);
    }

    g.setColour (look::txtTertiary);
    g.setFont (look::labelFont (m.textMicro));
    look::drawTextLine (g, label, area.reduced (6, 2).removeFromTop (10), juce::Justification::centredLeft);
    g.setColour (look::dataLine);
    g.setFont (look::tabularFont (m.textBody - 0.5f));
    look::drawTextLine (g, value, area.reduced (6, 2).withTrimmedTop (9), juce::Justification::centredLeft);
}

void VerdictLens::paintLive (juce::Graphics& g)
{
    if (zones.list.isEmpty()) { zones = zonesFor (getWidth(), getHeight()); buildLines(); }

    paintHead (g);
    paintHeadline (g);
    paintList (g);

    // La barra de progreso del análisis de archivo, sobre la lista.
    if (processor.verdictFileBusy())
    {
        auto bar = zones.list.removeFromTop (0).withY (zones.list.getBottom() - 4)
                                               .withHeight (3).withWidth (zones.list.getWidth());
        // 57b — la misma regla que el resto del instrumento: relleno con degradado y filo brillante.
        g.setColour (look::surfaceHi);
        g.fillRect (bar.toFloat());
        const float fw = (float) bar.getWidth() * processor.verdictFileProgress();
        look::dataBar (g, bar.toFloat().withWidth (fw), look::dataLine, 1.0f);
        g.setColour (look::dataLine.withAlpha (0.95f));
        g.fillRect (juce::Rectangle<float> (bar.toFloat().getX() + juce::jmax (0.0f, fw - 1.5f),
                                            bar.toFloat().getY(), 1.5f, bar.toFloat().getHeight()));
    }

    const auto m = look::metricsFor (getWidth());

    if (dragOver)
    {
        g.setColour (look::dataLine.withAlpha (0.10f));
        g.fillRect (zones.list);
        g.setColour (look::dataLine.withAlpha (0.6f));
        g.drawRect (zones.list, 2);
    }

    const auto lang = processor.verdictLanguage();
    // Los rótulos de los botones salen de la MISMA tabla que las frases: un informe en inglés con los
    // botones en castellano sería justo la mitad de lo que D-50 vino a arreglar. (El resto de las lentes
    // pasa a esta tabla en el prompt 56.)
    const auto t = [&] (const char* key) { return juce::String::fromUTF8 (Verdict::translate (key, lang.toRawUTF8()).c_str()); };

    paintButton (g, zones.button[ctrlReset], t ("ui.reset"), t ("ui.reset.value"), hovered == ctrlReset);
    paintButton (g, zones.button[ctrlMode],  t ("ui.mode"), modeButtonText (processor.verdictMode(), lang),
                 hovered == ctrlMode);
    paintButton (g, zones.button[ctrlLoad],  t ("ui.file"), t ("ui.file.value"), hovered == ctrlLoad);

    // EL PIE, siempre. No es decorativo: es la parte del informe que dice qué clase de cosa es el informe.
    g.setColour (look::txtTertiary);
    g.setFont (look::tabularFont (m.textMicro + 0.5f));
    look::drawTextLine (g, juce::String::fromUTF8 (rep.footer.c_str()),
                        zones.note.withX (zones.list.getX()).withWidth (zones.list.getWidth()),
                        juce::Justification::centredRight);
}

//======================================================================================== accessibility
// VERDICT findings are ready-made phrases with numbers. The screen reader reads them as they are; only marks such as
// the middle dot become commas, and the severity and check symbols become words.
namespace
{
enum A11yGroup { gSummary = 0, gFeel, gTranslate, gMissing, gWithin, gReference, gActions };
enum ReferenceRow { refName, refLoudness, refTruePeak, refRange, refPlr, refPsr, refCrest,
                    refCorrelation, refWidth, refBalance, refMonoLoss, kNumReferenceRows };
enum A11yActionRow { actLoadReference = VerdictLens::kNumControls, actRemoveReference, kNumActionRows };

juce::String severityWord (rules::Severity s)
{
    switch (s)
    {
        case rules::Severity::bad:  return a11ytext::T ("problem");
        case rules::Severity::warn: return a11ytext::T ("warning");
        default:                    return a11ytext::T ("note");
    }
}
}

std::vector<const VerdictFinding*> VerdictLens::a11yFindings (int group) const
{
    std::vector<const VerdictFinding*> out;
    if (group == gWithin)
    {
        for (const auto& s : rep.strengths)
            if (reportLraValid || s.ruleId != rules::RuleId::quietSection) out.push_back (&s);
        return out;
    }
    const auto sec = group == gFeel ? rules::Section::feel
                   : (group == gTranslate ? rules::Section::translate : rules::Section::missing);
    for (const auto& f : rep.findings)
        if (f.section == sec) out.push_back (&f);
    return out;
}

juce::String VerdictLens::a11yGroupName (int group) const
{
    switch (group)
    {
        case gSummary:   return a11ytext::T ("Summary");
        case gFeel:      return spoken::clean (ph ("section.feel"));
        case gTranslate: return spoken::clean (ph ("section.translate"));
        case gMissing:   return spoken::clean (ph ("section.missing"));
        case gWithin:    return spoken::clean (ph ("section.within"));
        case gReference: return a11ytext::T ("Reference comparison");
        default:         return a11ytext::T ("Actions");
    }
}

int VerdictLens::a11yRowCount (int group) const
{
    // Periscope: + Measurements and Comparison basis, the two header lines the screen shows above the findings.
    if (group == gSummary) return 4;
    if (group == gReference) return kNumReferenceRows;
    if (group == gActions) return kNumActionRows;
    // An empty section is one row that says so.
    return juce::jmax (1, (int) a11yFindings (group).size());
}

juce::String VerdictLens::a11yRowName (int group, int row) const
{
    if (group == gSummary)
    {
        static const char* const names[] = { "State", "Result", "Measurements", "Comparison basis" };
        return a11ytext::T (names[juce::jlimit (0, 3, row)]);
    }
    if (group == gReference)
    {
        switch (row)
        {
            case refName:        return a11ytext::T ("Reference");
            case refLoudness:    return a11ytext::T ("Loudness");
            case refTruePeak:    return a11ytext::T ("True peak max");
            case refRange:       return a11ytext::T ("Loudness range");
            case refPlr:         return a11ytext::T ("PLR");
            case refPsr:         return a11ytext::T ("PSR");
            case refCrest:       return a11ytext::T ("Crest factor");
            case refCorrelation: return a11ytext::T ("Correlation");
            case refWidth:       return a11ytext::T ("Width");
            case refBalance:     return a11ytext::T ("Balance");
            case refMonoLoss:    return a11ytext::T ("Mono loss");
            default:             return {};
        }
    }
    if (group == gActions)
    {
        switch (row)
        {
            case ctrlReset:          return a11ytext::T ("Reset analysis");
            case ctrlMode:           return a11ytext::T ("Mode");
            case ctrlLoad:           return a11ytext::T ("Load a file to judge");
            case actLoadReference:   return a11ytext::T ("Load reference file");
            case actRemoveReference: return a11ytext::T ("Remove reference");
            default:                 return {};
        }
    }

    const auto list = a11yFindings (group);
    if (list.empty())
    {
        if (! rep.summary.heard) return a11ytext::T ("No audio analysed yet");
        return spoken::clean (juce::String::fromUTF8 (
            Verdict::translate ("none", processor.verdictLanguage().toRawUTF8()).c_str()));
    }
    return spoken::clean (juce::String::fromUTF8 (list[(size_t) juce::jlimit (0, (int) list.size() - 1, row)]->text.c_str()));
}

juce::String VerdictLens::a11yQuickSummary() const
{
    const auto& s = rep.summary;
    if (! s.heard || (processor.verdictMode() == TelescopeProcessor::verdictFile && processor.verdictFileBusy()))
        return spoken::clean (stateText());

    juce::StringArray parts;
    const auto headline = spoken::clean (headlineText());
    if (headline.isNotEmpty()) parts.add (headline);
    if (std::isfinite (s.integrated) && s.integrated > kSilenceDb + 1.0f)
        parts.add (a11ytext::T ("Integrated") + ", " + spoken::trimmed (s.integrated, 1) + a11ytext::T (" LUFS"));
    if (reportLraValid)
        parts.add (a11ytext::T ("Loudness range") + ", " + spoken::trimmed (s.lra, 1) + a11ytext::T (" LU"));
    if (std::isfinite (s.plr)) parts.add (a11ytext::T ("PLR") + ", " + spoken::dB (s.plr));
    if (std::isfinite (s.truePeakMax) && s.truePeakMax > kSilenceDb + 1.0f)
        parts.add (a11ytext::T ("True peak max") + ", " + spoken::trimmed (s.truePeakMax, 1) + a11ytext::T (" dBTP"));
    return parts.isEmpty() ? spoken::clean (stateText()) : parts.joinIntoString (". ");
}

juce::String VerdictLens::a11yReferenceValue (int row) const
{
    using namespace referenceCompare;
    const auto ref = processor.referenceSummary();
    if (! ref.valid) return a11ytext::T ("no reference loaded");
    if (row == refName)
    {
        const auto span = processor.referenceSpan();
        if (span.whole || ! std::isfinite (span.fromS) || ! std::isfinite (span.toS)) return ref.name;
        return ref.name + ", " + a11ytext::TF ("{0} to {1}", { spoken::seconds (span.fromS), spoken::seconds (span.toS) });
    }

    ReferenceSummary mix;
    if (processor.verdictMode() == TelescopeProcessor::verdictFile)
    {
        mix = processor.verdictFileSummary();
    }
    else
    {
        const auto& f = processor.analysis().read();
        if (f.loudness.integratedValid) mix.integratedLufs = f.loudness.integrated;
        mix.truePeakDbtp = f.loudness.truePeakMax;
        mix.lra = f.loudness.lra;
        mix.lraValid = hasLraReading (f.loudness.shortTermMax, mix.lra);
        mix.plrDb = f.plr;
        mix.plrValid = f.plrValid;
        mix.psrDb = f.psr;
        mix.psrValid = f.psrValid;
        mix.crestDb = f.crestDb;
        mix.crestValid = f.crestValid;
        mix.corr = f.corr;
        mix.width = f.width;
        mix.balanceDb = f.balanceDb;
        mix.monoLossDb = f.monoLossDb;
        mix.stereoValid = f.stereoHasSignal;
    }

    const bool mixLoudnessValid = std::isfinite (mix.integratedLufs) && mix.integratedLufs > kSilenceDb;
    const bool refLoudnessValid = ref.integratedLufs > kSilenceDb;
    const auto withDelta = [] (float a, bool aValid, float b, bool bValid, Unit unit, Unit deltaUnit, int decimals = 1)
    {
        auto text = metricComparison (a, aValid, b, bValid, unit, decimals);
        if (aValid && bValid) text += shortDelta (a, b, deltaUnit, decimals);
        return text;
    };

    switch (row)
    {
        case refLoudness:
        {
            auto text = metricComparison (mix.integratedLufs, mixLoudnessValid, ref.integratedLufs, refLoudnessValid, Unit::lufs);
            if (mixLoudnessValid && refLoudnessValid) text += "; " + levelMatchAdvice (mix.integratedLufs, ref.integratedLufs);
            return text;
        }
        case refTruePeak:
            return withDelta (mix.truePeakDbtp, mix.truePeakDbtp > kSilenceDb, ref.truePeakDbtp,
                              ref.truePeakDbtp > kSilenceDb, Unit::dbtp, Unit::db);
        case refRange:
            return withDelta (mix.lra, mix.lraValid, ref.lra, ref.lraValid, Unit::lu, Unit::lu);
        case refPlr:
            return withDelta (mix.plrDb, mix.plrValid, ref.plrDb, ref.plrValid, Unit::db, Unit::db);
        case refPsr:
        {
            const bool mixValid = mix.psrValid && std::isfinite (mix.psrDb);
            const bool refValid = ref.psrValid && std::isfinite (ref.psrDb);
            auto text = mixValid && ! refValid ? withUnit (spoken::trimmed (mix.psrDb, 1), Unit::db)
                                             : metricComparison (mix.psrDb, mixValid, ref.psrDb, refValid, Unit::db);
            if (mixValid) text += psrTargetDelta (mix.psrDb, processor.psrTargetDb());
            return text;
        }
        case refCrest:
            return withDelta (mix.crestDb, mix.crestValid, ref.crestDb, ref.crestValid, Unit::db, Unit::db);
        case refCorrelation:
            return withDelta (mix.corr, mix.stereoValid, ref.corr, ref.stereoValid, Unit::none, Unit::none, 2);
        case refWidth:
            return withDelta (mix.width, mix.stereoValid, ref.width, ref.stereoValid, Unit::none, Unit::none, 2);
        case refBalance:
            return metricComparison (mix.balanceDb, mix.stereoValid, ref.balanceDb, ref.stereoValid, Unit::db);
        case refMonoLoss:
            return withDelta (mix.monoLossDb, mix.stereoValid, ref.monoLossDb, ref.stereoValid, Unit::db, Unit::db);
        default:
            return {};
    }
}

juce::String VerdictLens::a11yRowValue (int group, int row) const
{
    if (group == gSummary)
    {
        if (row == 0) return spoken::clean (stateText());
        if (row == 2 || row == 3)
        {
            const auto line = row == 2 ? headTopText() : headSubText();
            return line.isEmpty() ? juce::String (a11ytext::T ("nothing analysed yet")) : spoken::clean (line);
        }
        const auto h = headlineText();
        return h.isEmpty() ? juce::String (a11ytext::T ("nothing analysed yet")) : spoken::clean (h);
    }
    if (group == gReference) return a11yReferenceValue (row);
    if (group == gActions)
    {
        if (row == ctrlMode)
            return processor.verdictMode() == TelescopeProcessor::verdictFile ? a11ytext::T ("File") : a11ytext::T ("Live");
        if (row == ctrlLoad)
        {
            const auto name = processor.verdictFileName();
            return name.isEmpty() ? juce::String (a11ytext::T ("no file")) : name;
        }
        return {};
    }

    const auto list = a11yFindings (group);
    if (list.empty()) return {};
    const auto& f = *list[(size_t) juce::jlimit (0, (int) list.size() - 1, row)];

    juce::String word = group == gWithin ? juce::String (a11ytext::T ("within range")) : severityWord (f.severity);
    if (group == gTranslate)
        for (const auto& d : rep.devices)
            if (d.id == f.ruleId)
                word = d.verdict == devices::DeviceVerdict::ok   ? a11ytext::T ("OK")
                     : (d.verdict == devices::DeviceVerdict::fail ? a11ytext::T ("fails") : a11ytext::T ("warning"));

    const auto evidence = spoken::clean (juce::String::fromUTF8 (f.evidence.c_str()));
    return evidence.isEmpty() ? word : word + ", " + evidence;
}

bool VerdictLens::a11yIsAdjustable (int group, int row) const
{
    return group == gActions && row == ctrlMode;
}

bool VerdictLens::a11yAdjust (int group, int row, int step)
{
    if (! a11yIsAdjustable (group, row)) return false;
    const bool wantFile = step > 0;
    const bool isFile = processor.verdictMode() == TelescopeProcessor::verdictFile;
    if (wantFile == isFile) return false;   // edge: there are only two modes
    pressControl (ctrlMode);
    return true;
}

bool VerdictLens::a11yIsActivatable (int group, int row) const
{
    return group == gActions && row >= 0 && row < kNumActionRows;
}

juce::String VerdictLens::a11yActivate (int group, int row)
{
    if (! a11yIsActivatable (group, row)) return {};
    if (row == actLoadReference)
    {
        chooseAudioFile (true, true);
        return {};
    }
    if (row == actRemoveReference)
    {
        if (processor.referencePath().isEmpty()) return a11ytext::T ("No reference loaded");
        processor.clearReference();
        return a11ytext::T ("Reference removed");
    }
    pressControl (row, row == ctrlLoad);
    if (row == ctrlReset) return a11ytext::T ("Analysis reset");
    if (row == ctrlMode)  return a11yRowValue (gActions, ctrlMode);
    return {};   // ctrlLoad: a file chooser opened; the screen reader announces it by itself
}
}
