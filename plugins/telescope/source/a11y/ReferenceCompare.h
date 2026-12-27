#pragma once
#include <cmath>
#include "a11y/SpokenFormat.h"

namespace telescope::referenceCompare
{
enum class Unit { none, db, lu, lufs, dbtp };

inline juce::String withUnit (const juce::String& number, Unit unit)
{
    switch (unit)
    {
        case Unit::db:   return spoken::dB (number);
        case Unit::lu:   return a11ytext::TF ("{0} LU", { number });
        case Unit::lufs: return a11ytext::TF ("{0} LUFS", { number });
        case Unit::dbtp: return a11ytext::TF ("{0} dBTP", { number });
        case Unit::none: return number;
    }
    return number;
}

inline juce::String metricComparison (float mix, bool mixValid, float reference, bool referenceValid,
                                      Unit unit, int decimals = 1)
{
    if (! referenceValid || ! std::isfinite (reference)) return a11ytext::T ("no reading yet");
    const auto refText = withUnit (spoken::trimmed (reference, decimals), unit);
    if (! mixValid || ! std::isfinite (mix)) return a11ytext::TF ("reference {0}", { refText });
    return a11ytext::TF ("your mix {0}, reference {1}",
                         { withUnit (spoken::trimmed (mix, decimals), unit), refText });
}

inline juce::String levelMatchAdvice (float mixLufs, float referenceLufs)
{
    if (! std::isfinite (mixLufs) || ! std::isfinite (referenceLufs)) return {};
    const double delta = (double) referenceLufs - mixLufs;
    if (std::abs (delta) < 0.1) return a11ytext::T ("same loudness");
    const auto amount = spoken::dB (std::abs (delta));
    if (delta > 0.0) return a11ytext::TF ("reference louder by {0}, turn it down by {0}", { amount });
    return a11ytext::TF ("reference quieter by {0}, turn it up by {0}", { amount });
}

inline juce::String signedDelta (float mix, float baseline, Unit unit, int decimals)
{
    if (! std::isfinite (mix) || ! std::isfinite (baseline)) return {};
    const double delta = (double) mix - baseline;
    const auto number = spoken::trimmed (std::abs (delta), decimals);
    if (number == "0") return withUnit (number, unit);
    if (delta < 0.0) return a11ytext::TF ("minus {0}", { withUnit (number, unit) });
    return withUnit ("+" + number, unit);
}

inline juce::String shortDelta (float mix, float reference, Unit unit, int decimals = 1)
{
    const auto delta = signedDelta (mix, reference, unit, decimals);
    if (delta.isEmpty()) return {};
    return a11ytext::TF (", {0} vs ref", { delta });
}

inline juce::String psrTargetDelta (float psr, float target)
{
    const auto delta = signedDelta (psr, target, Unit::db, 1);
    if (delta.isEmpty()) return {};
    return a11ytext::TF (", {0} vs target", { delta });
}
}
