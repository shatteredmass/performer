#pragma once

#include "core/Debug.h"

#include <cstdint>

namespace SequenceUtils {

static int rotateStep(int step, int firstStep, int lastStep, int rotate) {
    ASSERT(firstStep <= lastStep, "invalid first/last step");

    int stepCount = lastStep - firstStep + 1;
    step = firstStep + (step - firstStep + rotate) % stepCount;
    return step + (step < 0 ? stepCount : 0);
}

// The hits a step makes: a ratchet of count hits, divisor / count ticks apart, drops the hits
// that would start after the step's length. Always at least one.
static int ratchetHits(int count, uint32_t divisor, uint32_t stepLength) {
    if (count <= 1) {
        return 1;
    }
    uint32_t spacing = divisor / count;
    if (spacing == 0) {
        return count;
    }
    int hits = int(stepLength / spacing) + 1;
    return hits < count ? hits : count;
}

} // namespace SequenceUtils
