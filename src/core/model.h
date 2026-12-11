#pragma once
#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>
namespace lean {
using U64 = uint64_t;
struct UserId {
    U64 a = 0, b = 0;
    bool operator<(const UserId &o) const {
        return a == o.a ? b < o.b : a < o.a;
    }
    bool operator==(const UserId &o) const {
        return a == o.a && b == o.b;
    }
    bool valid() const {
        return a || b;
    }
};
enum Kind : uint8_t { Launch, Exit, Focus, Blur, Login, Logout };
struct Event {
    U64 clock = 0, steady = 0, title = 0;
    UserId user;
    Kind kind = Launch;
};
struct Span {
    U64 start = 0, end = 0, seconds = 0;
};
struct Session {
    U64 title = 0, start = 0, end = 0, seconds = 0;
    std::vector<UserId> users;
    std::vector<Span> spans;
    uint32_t eventBegin = 0, eventCount = 0;
};
struct Key {
    UserId user;
    U64 title;
    bool operator<(const Key &o) const {
        return user == o.user ? title < o.title : user < o.user;
    }
};
struct Stats {
    U64 seconds = 0, first = 0, last = 0;
    uint32_t launches = 0;
    void add(const Session &s);
};
class Index {
  public:
    std::vector<Event> events;
    std::vector<Session> sessions;
    std::map<Key, Stats> totals;
    std::map<Key, std::vector<uint32_t>> byTitle;
    void build(UserId implicit = {});
    void rebuildTotals();
    std::map<U64, Stats> range(UserId user, U64 from, U64 to) const;
    std::vector<U64> histogram(UserId user, U64 title, const std::vector<U64> &edges,
                               const std::set<U64> *excluded = nullptr) const;
    static U64 overlap(const Span &s, U64 from, U64 to);
};
std::string hex(U64 n);
std::string quote(const std::string &s);
} // namespace lean
