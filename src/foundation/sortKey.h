#pragma once
// A float as a sort key: NaN (a position or size gone bad) sorts as infinity. Comparing NaN directly breaks the strict
// order std::sort needs, which may then read past the range it sorts.

#include <cmath>
#include <limits>

inline float sortKey(float value) { return std::isnan(value) ? std::numeric_limits<float>::infinity() : value; }
