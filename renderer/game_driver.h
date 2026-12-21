#pragma once
#include "window_target.h"
#include <chrono>

namespace an2 {
using FrameClock = std::chrono::steady_clock;

struct FrameSchedule {
    UINT limit = 0;
    FrameClock::time_point deadline{};

    FrameClock::time_point schedule(FrameClock::time_point now, UINT fps) {
        if (!fps || fps != limit) deadline = now;
        limit = fps;
        if (!fps) return now;
        const auto period = std::chrono::nanoseconds(1'000'000'000 / fps);
        if (now >= deadline + period) deadline = now;
        const auto target = deadline;
        deadline += period;
        return target;
    }

    static double pulse(std::chrono::nanoseconds elapsed, UINT rate) {
        // The game advances a triangular 0..2 color phase in steps of 0.1.
        const auto ticks = (elapsed % std::chrono::seconds(2)) * rate / std::chrono::seconds(1);
        return (ticks % 20) / 10.0;
    }
};

}
