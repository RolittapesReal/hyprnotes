#pragma once
#include <algorithm>

namespace hn::theme {
// Short native transitions; reduced motion always applies immediately.
struct AnimationPolicy {
    bool reduceMotion = false;
    int duration(int requestedMs = 120) const { return reduceMotion ? 0 : std::clamp(requestedMs, 100, 200); }
};
} // namespace hn::theme
