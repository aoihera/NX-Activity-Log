#pragma once
#include "core/model.h"
namespace lean {
// Presentation only: keep account events in the history/index, not in the
// breakdown UI.
struct SessionEvent {
    uint32_t index;
    bool hasDuration;
    U64 seconds;
};
inline std::vector<SessionEvent> visibleSessionEvents(const Index &idx, const Session &s) {
    std::vector<SessionEvent> out;
    if (s.eventBegin > idx.events.size() || s.eventCount > idx.events.size() - s.eventBegin)
        return out;
    size_t end = size_t(s.eventBegin) + s.eventCount;
    bool haveStart = false, havePrevious = false;
    Kind previous = Launch;
    U64 start = 0;
    for (size_t i = s.eventBegin; i < end; ++i) {
        const auto &e = idx.events[i];
        if (e.kind > Logout || (e.title && e.title != s.title))
            continue;
        if (e.kind == Blur && havePrevious && previous == Blur)
            continue;
        Kind before = previous;
        bool hadPrevious = havePrevious;
        previous = e.kind;
        havePrevious = true;
        if (e.kind == Login || e.kind == Logout)
            continue;
        if (e.kind == Focus && hadPrevious && (before == Launch || before == Login))
            continue;
        if (e.kind == Blur) {
            size_t next = i + 1;
            while (next < end && idx.events[next].kind == Blur)
                ++next;
            if (next < end && (idx.events[next].kind == Logout || idx.events[next].kind == Exit))
                continue;
        }
        if (e.kind == Launch || e.kind == Focus) {
            start = e.steady;
            haveStart = true;
        }
        bool duration = e.kind == Blur || e.kind == Exit;
        out.push_back(
            {uint32_t(i), duration, duration && haveStart && e.steady >= start ? e.steady - start : 0});
    }
    return out;
}
} // namespace lean
