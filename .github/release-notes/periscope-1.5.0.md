**Periscope** is the TELESCOPE 0.2.0 audio analyser by OVNI Audio with speech and full keyboard control.

## New

- **Quick Summary with F2.** Hear a short summary of the active lens from any row or panel without moving the cursor (works in all 13 lenses).
- **Spectrum Freeze with F3.** Hold the current Spectrum frame locally without pausing the DAW or background Loudness/Stereo analysis. Also available from the Freeze row in Spectrum Settings and the FREEZE button on the plot.
- **Background stereo and instant lens startup.** Lightweight broadband stereo readings (correlation, width, balance, mono loss and the 10-second picture) stay warm in the background, so Dynamics and Scope have live numbers the moment you switch to them.
- **Passive reference comparison.** Load one reference track (in Tonal Balance or Verdict) and compare without changing the audio. Verdict adds a full Reference comparison section (loudness, true peak, LRA, PLR, PSR with target deviation, crest factor and stereo), Tonal Balance expands its comparison, and Loudness, Dynamics and Scope append short deltas whenever a reference is loaded.

## Fixed

- Accessibility improvements to the Save preset dialog: reliable focus, Escape cancellation and a spoken result; FileChooser returns focus to its caller.
- Lens switching is non-automatable and no longer adds noise to REAPER Undo history.
- Search accepts Cyrillic and Latin-1 characters without requiring Shift; Left and Right work in edit mode; the cursor position persists.
- Preset menus have a title and mark the selected preset.
- Missing-reference file checks run asynchronously.

## Manual

[MANUAL.md](https://github.com/fdrv161/periscope/blob/periscope-1.5.0/MANUAL.md), also in [Russian](https://github.com/fdrv161/periscope/blob/periscope-1.5.0/MANUAL.ru.md) and [Spanish](https://github.com/fdrv161/periscope/blob/periscope-1.5.0/MANUAL.es.md).

## Licence and source

GNU AGPLv3. TELESCOPE is by [OVNI Audio](https://ovniaudio.com/telescope); Periscope is based on its AGPLv3 release 0.2.0. The full source of this release is at the tag [`periscope-1.5.0`](https://github.com/fdrv161/periscope/tree/periscope-1.5.0).
