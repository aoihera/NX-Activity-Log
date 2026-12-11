#include "core/model.h"
#include <cstdio>
#include <limits>
namespace lean {
std::string hex(U64 n) {
    char b[17];
    snprintf(b, sizeof b, "%016llX", (unsigned long long)n);
    return b;
}
std::string quote(const std::string &s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') {
            o += '\\';
            o += c;
        } else if (c < 32) {
            char b[7];
            snprintf(b, 7, "\\u%04x", c);
            o += b;
        } else
            o += c;
    }
    return o + '"';
}
void Stats::add(const Session &s) {
    seconds += s.seconds;
    launches++;
    if (!first || s.start < first)
        first = s.start;
    last = std::max(last, s.end);
}
U64 Index::overlap(const Span &s, U64 from, U64 to) {
    if (from >= to || s.end <= from || s.start >= to || s.end <= s.start)
        return 0;
    if (from <= s.start && to >= s.end)
        return s.seconds;
    U64 lo = std::max(from, s.start), hi = std::min(to, s.end);
    return hi > lo ? std::min(s.seconds, hi - lo) : 0;
}
void Index::build(UserId implicit) {
    sessions.clear();
    Session s;
    bool active = false, focused = false;
    U64 steady = 0, clock = 0;
    auto finish = [&](uint32_t end) {
        if (!active)
            return;
        s.eventCount = end - s.eventBegin;
        s.end = std::max(s.end, s.start);
        if (!s.users.empty())
            sessions.push_back(std::move(s));
        s = Session{};
        active = false;
        focused = false;
    };
    for (uint32_t i = 0; i < events.size(); ++i) {
        const auto &e = events[i];
        if (e.kind == Launch) {
            finish(i);
            s.title = e.title;
            s.start = s.end = e.clock;
            s.eventBegin = i;
            active = true;
            if (implicit.valid())
                s.users.push_back(implicit);
            continue;
        }
        if (!active)
            continue;
        if (e.kind == Login || e.kind == Logout) {
            if (e.user.valid() && std::find(s.users.begin(), s.users.end(), e.user) == s.users.end())
                s.users.push_back(e.user);
            continue;
        }
        if (e.title && e.title != s.title)
            continue;
        s.end = std::max(s.end, e.clock);
        if (e.kind == Focus) {
            if (!focused) {
                clock = e.clock;
                steady = e.steady;
                focused = true;
            }
        }
        if (e.kind == Blur || e.kind == Exit) {
            if (focused) {
                U64 duration = e.steady >= steady ? e.steady - steady : 0;
                U64 end = e.clock >= clock ? e.clock : clock; // never subtract unsigned clock regressions
                s.spans.push_back({clock, end, duration});
                s.seconds += duration;
                focused = false;
            }
            if (e.kind == Exit)
                finish(i + 1);
        }
    }
    finish(events.size());
    rebuildTotals();
}
void Index::rebuildTotals() {
    totals.clear();
    byTitle.clear();
    for (uint32_t i = 0; i < sessions.size(); ++i)
        for (const auto &u : sessions[i].users) {
            Key k{u, sessions[i].title};
            totals[k].add(sessions[i]);
            byTitle[k].push_back(i);
        }
}
std::map<U64, Stats> Index::range(UserId user, U64 from, U64 to) const {
    std::map<U64, Stats> out;
    for (const auto &s : sessions) {
        if (std::find(s.users.begin(), s.users.end(), user) == s.users.end())
            continue;
        U64 seconds = 0;
        bool match = s.start >= from && s.start < to;
        for (const auto &p : s.spans) {
            seconds += overlap(p, from, to);
            match = match || (p.end > from && p.start < to);
        }
        if (!match)
            continue;
        auto &st = out[s.title];
        st.seconds += seconds;
        st.launches++;
        if (!st.first || s.start < st.first)
            st.first = s.start;
        st.last = std::max(st.last, s.end);
    }
    return out;
}
std::vector<U64> Index::histogram(UserId user, U64 title, const std::vector<U64> &edges,
                                  const std::set<U64> *excluded) const {
    if (edges.size() < 2)
        return {};
    std::vector<U64> out(edges.size() - 1);
    for (const auto &s : sessions) {
        if ((excluded && excluded->count(s.title)) || (title && s.title != title) ||
            std::find(s.users.begin(), s.users.end(), user) == s.users.end())
            continue;
        for (const auto &p : s.spans) {
            auto it = std::upper_bound(edges.begin(), edges.end(), p.start);
            size_t i = it == edges.begin() ? 0 : it - edges.begin() - 1;
            for (; i < out.size() && edges[i] < p.end; ++i)
                out[i] += overlap(p, edges[i], edges[i + 1]);
        }
    }
    return out;
}
} // namespace lean
