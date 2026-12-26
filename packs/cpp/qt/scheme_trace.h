#pragma once

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>

namespace HiasmTrace {

inline void event(int source, const char *sourcePort, int target, const char *targetPort,
                  const char *sourceName = "", const char *targetName = "") {
    static const char mode = [] {
        const auto *value = std::getenv("HIASM_TRACE_MODE");
        return value ? value[0] : '\0';
    }();
    if (mode != 'd' && mode != 'a' && mode != 't') return;

    static std::mutex mutex;
    static bool continuing = false;
    const std::lock_guard<std::mutex> lock(mutex);
    const bool paused = mode == 'd' && !continuing;
    std::fprintf(stderr, "\036HIASM_EVENT\t%d\t%s\t%d\t%s\t%s\t%s\t%d\n",
                 source, sourcePort, target, targetPort, sourceName, targetName, int(paused));
    std::fflush(stderr);
    if (paused) {
        char command[32];
        continuing = !std::fgets(command, sizeof(command), stdin) || command[0] == 'c';
    } else if (mode == 'a') {
        static const long delay = [] {
            const auto *value = std::getenv("HIASM_TRACE_DELAY_MS");
            return value ? std::clamp(std::strtol(value, nullptr, 10), 20L, 2000L) : 180L;
        }();
        std::this_thread::sleep_for(std::chrono::milliseconds(delay));
    }
}

}
