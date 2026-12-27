#pragma once
#include <cmath>
#include <juce_core/juce_core.h>

namespace telescope
{
class CrestAccumulator
{
public:
    void reset() noexcept { *this = {}; }

    void pushHop (float peakL, float peakR, double sumL, double sumR, int samples) noexcept
    {
        // Gate each channel independently so a sine in just one channel still reads 0 dB.
        const double n = (double) samples;
        if (sumL / n > 1.0e-7) { peakMaxL = juce::jmax (peakMaxL, peakL); sumSqL += sumL; countL += n; }
        if (sumR / n > 1.0e-7) { peakMaxR = juce::jmax (peakMaxR, peakR); sumSqR += sumR; countR += n; }
    }

    bool read (float& db) const noexcept
    {
        const bool okL = countL > 0.0 && peakMaxL > 0.0f, okR = countR > 0.0 && peakMaxR > 0.0f;
        if (! okL && ! okR) return false;

        db = okL && okR ? juce::jmax (crestOf (peakMaxL, sumSqL, countL), crestOf (peakMaxR, sumSqR, countR))
                        : (okL ? crestOf (peakMaxL, sumSqL, countL) : crestOf (peakMaxR, sumSqR, countR));
        return true;
    }

private:
    static float crestOf (float peak, double sum, double count) noexcept
    {
        constexpr double kAes17RmsDb = 3.0103;
        return (float) (20.0 * std::log10 ((double) peak) - (10.0 * std::log10 (sum / count) + kAes17RmsDb));
    }

    float  peakMaxL = 0.0f, peakMaxR = 0.0f;
    double sumSqL = 0.0, sumSqR = 0.0, countL = 0.0, countR = 0.0;
};
}
