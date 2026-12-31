**Periscope** is the TELESCOPE 0.2.0 audio analyser by OVNI Audio with speech and full keyboard control.

## New and improved

- **Spectrum shape and Quick Summary (F2).** Smoothed peaks and dips now state how far they sit above or below the median line; Quick Summary (`F2`) leads with the main broad deviations and the top peak, and flatness wording is clearer.
- **Local Reset in Spectrum.** Added a `Reset` row in Spectrum Settings and a `RESET` button on the plot to clear only the spectrum average and peak hold without wiping Loudness, Dynamics, or Verdict.
- **Performance and stability.** Lower CPU and memory load in Tonal Balance and Verdict (especially on long files and while idle), and preset automation and MIDI Program Change handling no longer touch the audio thread.
- **Documentation.** Updated `README` and the English, Russian, and Spanish manuals.

## Fixed

- **Spectrum Infinite averaging.** Pausing or stopping the DAW no longer pulls down the accumulated average.
- **Spectrum Freeze (F3).** Turning Masking off no longer unfreezes Spectrum; engine changes that release freeze announce "Spectrum unfrozen" once.
- **Filter Q rounding.** Q values of 10 or more now round to whole numbers (`Q 12` instead of `Q 11.538`).

## Manual

[MANUAL.md](https://github.com/fdrv161/periscope/blob/periscope-1.6.0/MANUAL.md), also in [Russian](https://github.com/fdrv161/periscope/blob/periscope-1.6.0/MANUAL.ru.md) and [Spanish](https://github.com/fdrv161/periscope/blob/periscope-1.6.0/MANUAL.es.md).

## Licence and source

GNU AGPLv3. TELESCOPE is by [OVNI Audio](https://ovniaudio.com/telescope); Periscope is based on its AGPLv3 release 0.2.0. The full source of this release is at the tag [`periscope-1.6.0`](https://github.com/fdrv161/periscope/tree/periscope-1.6.0).
