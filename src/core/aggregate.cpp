#include "core/model.h"
#include <tuple>
namespace lean {

void Index::buildExtended(UserId implicit) {
  aggregateEnabled = true;
  sessions.clear();
  Session s;
  bool active = false, focused = false;
  U64 steady = 0, clock = 0;
  auto finish = [&](uint32_t end) {
    if (!active)
      return;
    s.eventCount = end - s.eventBegin;
    s.end = std::max(s.end, s.start);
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
      if (e.user.valid() &&
          std::find(s.users.begin(), s.users.end(), e.user) == s.users.end())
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
        U64 end = e.clock >= clock
                      ? e.clock
                      : clock; // never subtract unsigned clock regressions
        s.spans.push_back({clock, end, duration});
        s.seconds += duration;
        focused = false;
      }
      if (e.kind == Exit)
        finish(i + 1);
    }
  }
  finish(events.size());
  rebuildExtendedTotals();
}

void Index::restrictCombinedTo(const std::set<UserId> &users) {
  // Do not mutate a payload shared with an already-published index.
  auto policy = std::make_shared<AggregateData>();
  policy->restrictCombined = true;
  policy->currentUsers = users;
  if (aggregateData) {
    policy->restrictTitles = aggregateData->restrictTitles;
    policy->visibleTitles = aggregateData->visibleTitles;
  }
  aggregateData = std::move(policy);
  rebuildExtendedTotals();
}

void Index::restrictAggregateTitlesTo(const std::set<U64> &titles) {
  auto policy = std::make_shared<AggregateData>();
  if (aggregateData) {
    policy->restrictCombined = aggregateData->restrictCombined;
    policy->currentUsers = aggregateData->currentUsers;
  }
  policy->restrictTitles = true;
  policy->visibleTitles = titles;
  aggregateData = std::move(policy);
  rebuildExtendedTotals();
}

void Index::rebuildExtendedTotals() {
  totals.clear();
  byTitle.clear();
  aggregateEnabled = true;
  auto oldPolicy = aggregateData;
  aggregateData = std::make_shared<AggregateData>();
  if (oldPolicy) {
    aggregateData->restrictCombined = oldPolicy->restrictCombined;
    aggregateData->currentUsers = oldPolicy->currentUsers;
    aggregateData->restrictTitles = oldPolicy->restrictTitles;
    aggregateData->visibleTitles = oldPolicy->visibleTitles;
  }
  // A multi-account session is one physical launch, not one per account.
  // Imports can hold multiple per-account snapshots of that same launch.
  if (aggregateEnabled) {
    std::map<std::tuple<U64, U64, U64>, uint32_t> physical;
    std::map<std::tuple<U64, U64, U64>, uint32_t> combined;
    std::set<std::tuple<U64, U64, U64>> attributed, currentAttributed;
    for (uint32_t i = 0; i < sessions.size(); ++i) {
      const auto &s = sessions[i];
      U64 steady =
          s.eventBegin < events.size() ? events[s.eventBegin].steady : 0;
      auto key = std::make_tuple(s.title, s.start, steady);
      if (!s.users.empty()) {
        attributed.insert(key);
        aggregateData->attributedTitles.insert(s.title);
      }
      const bool eligible =
          !aggregateData->restrictCombined || s.users.empty() ||
          std::any_of(s.users.begin(), s.users.end(), [&](UserId u) {
            return aggregateData->currentUsers.count(u);
          });
      if (eligible) {
        if (!s.users.empty())
          currentAttributed.insert(key);
        auto candidate = combined.find(key);
        if (candidate == combined.end() ||
            std::make_tuple(s.seconds, s.end, s.spans.size()) >
                std::make_tuple(sessions[candidate->second].seconds,
                                sessions[candidate->second].end,
                                sessions[candidate->second].spans.size()))
          combined[key] = i;
      }
      auto found = physical.find(key);
      if (found == physical.end())
        physical[key] = i;
      else {
        const auto &old = sessions[found->second];
        if (std::make_tuple(s.seconds, s.end, s.spans.size()) >
            std::make_tuple(old.seconds, old.end, old.spans.size()))
          found->second = i;
      }
    }
    for (const auto &kv : physical) {
      uint32_t i = kv.second;
      if (!attributed.count(kv.first) &&
          (!aggregateData->restrictTitles ||
           aggregateData->visibleTitles.count(sessions[i].title))) {
        aggregateData->unattributed.push_back(i);
        Key noUser{WithoutUser, sessions[i].title};
        totals[noUser].add(sessions[i]);
        byTitle[noUser].push_back(i);
      }
    }
    for (const auto &kv : combined) {
      uint32_t i = kv.second;
      const auto &s = sessions[i];
      if (aggregateData->restrictTitles &&
          !aggregateData->visibleTitles.count(s.title))
        continue;
      if (aggregateData->restrictCombined && s.users.empty() &&
          attributed.count(kv.first)) {
        // A real account owns this launch; an unowned duplicate is not
        // Userless.
        if (!currentAttributed.count(kv.first))
          continue;
      }
      aggregateData->sessions.push_back(i);
      Key key{AllUsers, s.title};
      totals[key].add(s);
      byTitle[key].push_back(i);
    }
  }
  for (uint32_t i = 0; i < sessions.size(); ++i)
    for (const auto &u : sessions[i].users) {
      if ((sessions[i].eventBegin < events.size() &&
           events[sessions[i].eventBegin].aggregateOnly))
        continue;
      Key k{u, sessions[i].title};
      totals[k].add(sessions[i]);
      byTitle[k].push_back(i);
    }
}

std::map<U64, Stats> Index::rangeExtended(UserId user, U64 from, U64 to) const {
  if (aggregateData && aggregateData->accountSource && !specialUser(user))
    return aggregateData->accountSource->queryRange(user, from, to);
  std::map<U64, Stats> out;
  if (!aggregateData)
    return out;
  for (size_t n = 0, count = specialUser(user)
                                 ? (user == AllUsers
                                        ? aggregateData->sessions.size()
                                        : aggregateData->unattributed.size())
                                 : sessions.size();
       n < count; ++n) {
    const auto &s = sessionAt(
        specialUser(user) ? (user == AllUsers ? aggregateData->sessions[n]
                                              : aggregateData->unattributed[n])
                          : n);
    if (!specialUser(user) &&
        (s.eventBegin < events.size() && events[s.eventBegin].aggregateOnly))
      continue;
    if (!specialUser(user) &&
        std::find(s.users.begin(), s.users.end(), user) == s.users.end())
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

std::vector<U64> Index::histogramExtended(UserId user, U64 title,
                                          const std::vector<U64> &edges,
                                          const std::set<U64> *excluded) const {
  if (aggregateData && aggregateData->accountSource && !specialUser(user))
    return aggregateData->accountSource->queryHistogram(user, title, edges,
                                                        excluded);
  if (edges.size() < 2)
    return {};
  std::vector<U64> out(edges.size() - 1);
  if (!aggregateData)
    return out;
  for (size_t n = 0, count = specialUser(user)
                                 ? (user == AllUsers
                                        ? aggregateData->sessions.size()
                                        : aggregateData->unattributed.size())
                                 : sessions.size();
       n < count; ++n) {
    const auto &s = sessionAt(
        specialUser(user) ? (user == AllUsers ? aggregateData->sessions[n]
                                              : aggregateData->unattributed[n])
                          : n);
    if (!specialUser(user) &&
        (s.eventBegin < events.size() && events[s.eventBegin].aggregateOnly))
      continue;
    if ((excluded && excluded->count(s.title)) || (title && s.title != title) ||
        (!specialUser(user) &&
         std::find(s.users.begin(), s.users.end(), user) == s.users.end()))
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
const Index &Index::sourceForSession(uint32_t handle) const {
  if (!aggregateData || !aggregateData->nativeSource)
    return *this;
  return (handle & AccountSession) ? *aggregateData->accountSource
                                   : *aggregateData->nativeSource;
}
const Session &Index::sessionAt(uint32_t handle) const {
  const auto &source = sourceForSession(handle);
  return source.sessions[&source == this ? handle : (handle & ~AccountSession)];
}
bool Index::hasSession(uint32_t handle) const {
  const auto &source = sourceForSession(handle);
  return (&source == this ? handle : (handle & ~AccountSession)) <
         source.sessions.size();
}
std::vector<uint32_t> Index::sessionsFor(UserId user, U64 title) const {
  if (aggregateData && aggregateData->accountSource && !specialUser(user)) {
    auto ids = aggregateData->accountSource->sessionsFor(user, title);
    for (auto &id : ids)
      id |= AccountSession;
    return ids;
  }
  auto found = byTitle.find({user, title});
  return found == byTitle.end() ? std::vector<uint32_t>{} : found->second;
}
bool Index::composeViews(std::shared_ptr<const Index> accounts,
                         std::shared_ptr<const Index> native, bool withTotals) {
  if (!accounts || !native || !native->aggregateData ||
      accounts->sessions.size() >= AccountSession ||
      native->sessions.size() >= AccountSession)
    return false;
  events.clear();
  sessions.clear();
  totals = accounts->totals; // Per-title summaries only, not session vectors.
  byTitle.clear();
  aggregateEnabled = true;
  aggregateData = std::make_shared<AggregateData>();
  aggregateData->accountSource = std::move(accounts);
  aggregateData->nativeSource = std::move(native);
  const auto &source = *aggregateData->nativeSource;
  aggregateData->attributedTitles = source.aggregateData->attributedTitles;
  aggregateData->unattributed = source.aggregateData->unattributed;
  // Native-only Userless. Imported history never participates in attribution,
  // discovery, fallback eligibility or this reference list.
  for (const auto &kv : source.totals)
    if (kv.first.user == WithoutUser)
      totals[kv.first] = kv.second;
  for (const auto &kv : source.byTitle)
    if (kv.first.user == WithoutUser)
      byTitle[kv.first] = kv.second;
  if (!withTotals)
    return true; // Do not even walk imported sessions for Userless/profile+.

  // Totals is explicitly requested. Sort 32-bit references instead of a map
  // node per imported session or another copy of all events/spans/sessions.
  auto &refs = aggregateData->sessions;
  const auto &owned = *aggregateData->accountSource;
  refs.reserve(owned.sessions.size() + source.sessions.size());
  for (uint32_t i = 0; i < owned.sessions.size(); ++i)
    if (!owned.sessions[i].users.empty())
      refs.push_back(i | AccountSession);
  for (uint32_t i = 0; i < source.sessions.size(); ++i)
    if (!source.aggregateData->restrictTitles ||
        source.aggregateData->visibleTitles.count(source.sessions[i].title))
      refs.push_back(i);
  auto identity = [&](uint32_t ref) {
    const auto &s = sessionAt(ref);
    const auto &origin = sourceForSession(ref);
    U64 steady = s.eventBegin < origin.events.size()
                     ? origin.events[s.eventBegin].steady
                     : 0;
    return std::make_tuple(s.title, s.start, steady);
  };
  std::sort(refs.begin(), refs.end(), [&](uint32_t a, uint32_t b) {
    auto ka = identity(a), kb = identity(b);
    return ka == kb ? a < b : ka < kb;
  });
  size_t write = 0;
  const auto &current = source.aggregateData->currentUsers;
  for (size_t begin = 0; begin < refs.size();) {
    size_t end = begin + 1;
    auto key = identity(refs[begin]);
    while (end < refs.size() && identity(refs[end]) == key)
      ++end;
    bool attributed = false, currentOwned = false, haveBest = false;
    uint32_t best = 0;
    for (size_t n = begin; n < end; ++n) {
      uint32_t ref = refs[n];
      const auto &s = sessionAt(ref);
      bool eligible = s.users.empty();
      if (!s.users.empty()) {
        attributed = true;
        eligible = !source.aggregateData->restrictCombined ||
                   std::any_of(s.users.begin(), s.users.end(),
                               [&](UserId u) { return current.count(u); });
        currentOwned = currentOwned || eligible;
      }
      if (!eligible)
        continue;
      const auto &old = haveBest ? sessionAt(best) : s;
      if (!haveBest ||
          std::make_tuple(s.seconds, s.end, s.spans.size()) >
              std::make_tuple(old.seconds, old.end, old.spans.size())) {
        best = ref;
        haveBest = true;
      }
    }
    // A deleted-account-only launch is not resurrected by an unowned snapshot.
    if (haveBest && (!attributed || currentOwned)) {
      refs[write++] = best;
      Key total{AllUsers, sessionAt(best).title};
      totals[total].add(sessionAt(best));
      byTitle[total].push_back(best);
    }
    begin = end;
  }
  refs.resize(write);
  return true;
}
} // namespace lean
