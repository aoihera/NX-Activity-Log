#pragma once
#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
namespace lean {
using U64 = uint64_t;
struct UserId {
  U64 a = 0, b = 0;
  bool operator<(const UserId &o) const { return a == o.a ? b < o.b : a < o.a; }
  bool operator==(const UserId &o) const { return a == o.a && b == o.b; }
  bool valid() const { return a || b; }
};
// Synthetic query identity only. Never serialized as an account or sent to IPC.
inline constexpr UserId AllUsers{UINT64_MAX, UINT64_MAX};
inline constexpr UserId WithoutUser{UINT64_MAX, UINT64_MAX - 1};
inline bool specialUser(UserId id) {
  return id == AllUsers || id == WithoutUser;
}
enum Kind : uint8_t { Launch, Exit, Focus, Blur, Login, Logout };
struct Event {
  U64 clock = 0, steady = 0, title = 0;
  UserId user;
  Kind kind = Launch;
  bool aggregateOnly = false;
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
  void mergeDisjoint(const Stats &s);
};
class Index {
public:
  std::vector<Event> events;
  std::vector<Session> sessions;
  std::map<Key, Stats> totals;
  std::map<Key, std::vector<uint32_t>> byTitle;
  void build(UserId implicit = {});
  void rebuildTotals();
  void buildExtended(UserId implicit = {});
  void rebuildExtendedTotals();
  void restrictCombinedTo(const std::set<UserId> &users);
  void restrictAggregateTitlesTo(const std::set<U64> &titles);
  // Composite views own only small statistics/reference arrays, never copies
  // of the imported event/session payload. High-bit handles select accounts.
  static constexpr uint32_t AccountSession = 0x80000000u;
  bool composeViews(std::shared_ptr<const Index> accounts,
                    std::shared_ptr<const Index> native, bool withTotals);
  const Index &sourceForSession(uint32_t handle) const;
  const Session &sessionAt(uint32_t handle) const;
  bool hasSession(uint32_t handle) const;
  std::vector<uint32_t> sessionsFor(UserId user, U64 title) const;
  std::map<U64, Stats> rangeExtended(UserId user, U64 from, U64 to) const;
  std::vector<U64>
  histogramExtended(UserId user, U64 title, const std::vector<U64> &edges,
                    const std::set<U64> *excluded = nullptr) const;
  std::map<U64, Stats> queryRange(UserId user, U64 from, U64 to) const {
    return aggregateEnabled ? rangeExtended(user, from, to)
                            : range(user, from, to);
  }
  std::vector<U64>
  queryHistogram(UserId user, U64 title, const std::vector<U64> &edges,
                 const std::set<U64> *excluded = nullptr) const {
    return aggregateEnabled ? histogramExtended(user, title, edges, excluded)
                            : histogram(user, title, edges, excluded);
  }
  struct AggregateData {
    std::vector<uint32_t> sessions, unattributed;
    std::shared_ptr<const Index> accountSource, nativeSource;
    std::set<U64> attributedTitles;
    bool restrictCombined = false;
    std::set<UserId> currentUsers;
    bool restrictTitles = false;
    std::set<U64> visibleTitles;
  };
  // No vectors/maps/allocations for aggregate work on the ordinary path.
  // Rebuilds replace this immutable payload rather than mutating shared copies.
  std::shared_ptr<AggregateData> aggregateData;
  bool hasAttributedTitle(U64 title) const {
    return aggregateData && aggregateData->attributedTitles.count(title);
  }
  bool aggregateEnabled = false;
  std::map<U64, Stats> range(UserId user, U64 from, U64 to) const;
  std::vector<U64> histogram(UserId user, U64 title,
                             const std::vector<U64> &edges,
                             const std::set<U64> *excluded = nullptr) const;
  static U64 overlap(const Span &s, U64 from, U64 to);
};
std::string hex(U64 n);
std::string quote(const std::string &s);
} // namespace lean
