#pragma once

#include <algorithm>
#include <cmath>

// A slider's way from 0 to 1 whose values go with its square (the Mac's
// FinerLow): of 0 to 50 %, the first percent has a seventh of the way, not a
// fiftieth. In whole steps of the last digit shown, so what is read is what is
// set.
namespace finerlow {

inline double value(double place, double low, double high, int decimals)
{
    place = std::clamp(place, 0.0, 1.0);
    const double steps = std::pow(10.0, decimals);
    return std::clamp(std::round((low + place * place * (high - low)) * steps) / steps, low, high);
}

inline double place(double value, double low, double high)
{
    return std::sqrt(std::clamp((value - low) / (high - low), 0.0, 1.0));
}

} // namespace finerlow
