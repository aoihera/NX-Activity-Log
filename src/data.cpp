#include "data.h"
#include "core/json.h"
#include "ui/image_scale.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <tuple>
#include <unistd.h>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_SUPPORT_ZLIB
#define STBI_NO_STDIO
#include "stb_image.h"
namespace lean {
bool exists(const std::string &p) {
  struct stat st{};
  return stat(p.c_str(), &st) == 0;
}
static void dirs() {
  mkdir("sdmc:/switch", 0777);
  mkdir("sdmc:/switch/NX-Activity-Log", 0777);
  mkdir("sdmc:/config", 0777);
  mkdir("sdmc:/config/NX-Activity-Log", 0777);
}
static bool atomicFile(const std::string &p,
                       const std::function<bool(FILE *)> &write) {
  std::string tmp = p + ".tmp", bak = p + ".bak";
  if (!exists(p) && exists(bak))
    rename(bak.c_str(), p.c_str());
  FILE *f = fopen(tmp.c_str(), "wb");
  if (!f)
    return false;
  bool ok = write(f);
  ok = (fclose(f) == 0) && ok;
  if (!ok) {
    remove(tmp.c_str());
    return false;
  }
  bool old = exists(p);
  if (old) {
    remove(bak.c_str());
    if (rename(p.c_str(), bak.c_str()))
      return false;
  }
  if (rename(tmp.c_str(), p.c_str())) {
    if (old)
      rename(bak.c_str(), p.c_str());
    return false;
  }
  if (old)
    remove(bak.c_str());
  return true;
}
bool atomicWrite(const std::string &p, const std::string &s) {
  return atomicFile(
      p, [&](FILE *f) { return fwrite(s.data(), 1, s.size(), f) == s.size(); });
}
bool copyFile(const std::string &a, const std::string &b,
              std::atomic<unsigned> *progress) {
  FILE *in = fopen(a.c_str(), "rb");
  if (!in)
    return false;
  struct stat info{};
  if (progress)
    fstat(fileno(in), &info);
  bool ok = atomicFile(b, [&](FILE *out) {
    char buf[8192];
    size_t n;
    U64 copied = 0;
    unsigned previous = 0;
    while ((n = fread(buf, 1, sizeof buf, in))) {
      if (fwrite(buf, 1, n, out) != n)
        return false;
      if (progress && info.st_size > 0) {
        copied += n;
        unsigned current =
            std::min(99u, unsigned(100. * copied / info.st_size));
        if (current != previous) {
          *progress = current;
          previous = current;
        }
      }
    }
    return !ferror(in);
  });
  fclose(in);
  if (ok && progress)
    *progress = 100;
  return ok;
}
std::shared_ptr<Image> decodeImage(const uint8_t *d, size_t n, int target) {
  if (!d || n > 128 * 1024 || target <= 0 || target > 512)
    return {};
  int w, h, c;
  if (!stbi_info_from_memory(d, n, &w, &h, &c) || w <= 0 || h <= 0 ||
      w > 2048 || h > 2048)
    return {};
  auto *p = stbi_load_from_memory(d, n, &w, &h, &c, 3);
  if (!p)
    return {};
  auto im = std::make_shared<Image>();
  im->size = target;
  im->pixels = filterIcon(w, h, target, [&](int x, int y) {
    auto *q = p + (size_t(y) * w + x) * 3;
    return std::array<int, 3>{q[0], q[1], q[2]};
  });
  stbi_image_free(p);
  return im;
}
static const char *sorts[] = {"AlphaAsc",  "HoursDec",  "HoursAsc",
                              "LaunchDec", "LaunchAsc", "FirstPlayed",
                              "LastPlayed"};
bool Config::includesUserless(UserId user) const {
  return !userlessUsers.empty() && userlessUsers.count(user);
}
void Config::setIncludesUserless(UserId user, bool enabled) {
  if (!user.valid() || specialUser(user))
    return;
  if (enabled)
    userlessUsers.insert(user);
  else
    userlessUsers.erase(user);
  ini["userless." + hex(user.a) + hex(user.b)] = enabled ? "true" : "false";
}
void Config::load() {
  dirs();
  std::ifstream f(std::string(ConfigRoot) + "config.ini");
  std::string line, section;
  while (std::getline(f, line)) {
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    if (line.empty() || line[0] == '#' || line[0] == ';')
      continue;
    if (line[0] == '[') {
      section = line.substr(1, line.find(']') - 1);
      continue;
    }
    auto p = line.find('=');
    if (p == std::string::npos)
      continue;
    auto trim = [](std::string s) {
      auto a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
      return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
    };
    ini[section + "." + trim(line.substr(0, p))] = trim(line.substr(p + 1));
  }
  userlessUsers.clear();
  for (const auto &kv : ini) {
    if (kv.first.size() != 41 || kv.first.compare(0, 9, "userless.") ||
        kv.second != "true")
      continue;
    auto text = kv.first.substr(9);
    if (text.find_first_not_of("0123456789ABCDEFabcdef") != std::string::npos)
      continue;
    UserId id{strtoull(text.substr(0, 16).c_str(), nullptr, 16),
              strtoull(text.substr(16, 16).c_str(), nullptr, 16)};
    if (id.valid() && !specialUser(id))
      userlessUsers.insert(id);
  }
  auto get = [&](const char *k, const char *d) {
    auto it = ini.find(k);
    return it == ini.end() ? std::string(d) : it->second;
  };
  auto t = get("general.theme", "Auto");
  theme = t == "Dark" ? 2 : t == "Light" ? 1 : t == "Custom" ? 3 : 0;
  screen = get("general.screen", "RecentActivity") == "AllActivity";
  auto so = get("general.sort", "LastPlayed");
  for (int i = 0; i < 7; ++i)
    if (so == sorts[i])
      sort = i;
  auto v = get("general.view", "Day");
  view = v == "Year" ? 2 : v == "Month" ? 1 : 0;
  graph = get("general.showGraphValues", "true") != "false";
  h24 = get("general.use24h", "false") == "true";
  background = get("theme.image", "false") == "true";
  auto minimum = get("general.monthAxisMinimumHours", "8");
  monthMinimum = minimum == "4" ? 4 : minimum == "12" ? 12 : 8;
  std::ifstream h(std::string(ConfigRoot) + "hidden.conf");
  while (h >> line) {
    char *end = nullptr;
    U64 id = strtoull(line.c_str(), &end, 16);
    if (end && !*end && id)
      hidden.insert(id);
  }
  std::ifstream a(std::string(ConfigRoot) + "adjustments.conf");
  while (a >> line) {
    if (line.size() < 51 || line[16] != ':' || line[49] != ':')
      continue;
    Key k{{strtoull(line.substr(17, 16).c_str(), nullptr, 16),
           strtoull(line.substr(33, 16).c_str(), nullptr, 16)},
          strtoull(line.substr(0, 16).c_str(), nullptr, 16)};
    adjustments[k] = strtoll(line.c_str() + 50, nullptr, 10);
  }
}
bool Config::save() {
  if (monthMinimum != 4 && monthMinimum != 8 && monthMinimum != 12)
    monthMinimum = 8;
  ini["general.monthAxisMinimumHours"] = std::to_string(monthMinimum);
  ini["general.theme"] = theme == 1   ? "Light"
                         : theme == 2 ? "Dark"
                         : theme == 3 ? "Custom"
                                      : "Auto";
  ini["general.screen"] = screen ? "AllActivity" : "RecentActivity";
  ini["general.sort"] = sorts[sort];
  ini["general.view"] = view == 2 ? "Year" : view == 1 ? "Month" : "Day";
  ini["general.showGraphValues"] = graph ? "true" : "false";
  ini["general.use24h"] = h24 ? "true" : "false";
  ini["theme.image"] = background ? "true" : "false";
  std::string out, sec;
  for (const auto &kv : ini) {
    auto p = kv.first.find('.');
    auto s = kv.first.substr(0, p);
    if (s != sec) {
      sec = s;
      out += "[" + s + "]\n";
    }
    out += kv.first.substr(p + 1) + "=" + kv.second + "\n";
  }
  bool ok = atomicWrite(std::string(ConfigRoot) + "config.ini", out);
  out.clear();
  for (auto id : hidden)
    out += hex(id) + "\n";
  ok = atomicWrite(std::string(ConfigRoot) + "hidden.conf", out) && ok;
  out.clear();
  for (auto &kv : adjustments)
    out += hex(kv.first.title) + ":" + hex(kv.first.user.a) +
           hex(kv.first.user.b) + ":" + std::to_string(kv.second) + "\n";
  return atomicWrite(std::string(ConfigRoot) + "adjustments.conf", out) && ok;
}
int64_t Config::adjusted(U64 n, UserId u, U64 t) const {
  auto it = adjustments.find({u, t});
  int64_t a = it == adjustments.end() ? 0 : it->second;
  if (a < 0 && U64(-(a + 1)) + 1 > n)
    return 0;
  if (n > INT64_MAX)
    return INT64_MAX;
  if (a > 0 && n > U64(INT64_MAX - a))
    return INT64_MAX;
  return std::max<int64_t>(0, int64_t(n) + a);
}
Data::~Data() { shutdown(); }
void Data::shutdown() {
  stop = true;
  if (worker.joinable())
    worker.join();
}
void Data::start(bool extendedFirst) {
  extendedAtStartup = extendedFirst;
  if (extendedFirst)
    allUsersRequested = true;
  dirs();
  AccountUid ids[ACC_USER_LIST_SIZE];
  s32 count = 0;
  if (R_SUCCEEDED(accountListAllUsers(ids, ACC_USER_LIST_SIZE, &count)))
    for (int i = 0; i < count; ++i) {
      User u;
      u.id = {ids[i].uid[0], ids[i].uid[1]};
      AccountProfile profile;
      if (R_SUCCEEDED(accountGetProfile(&profile, ids[i]))) {
        AccountProfileBase base{};
        accountProfileGet(&profile, nullptr, &base);
        u.name.assign(base.nickname,
                      strnlen(base.nickname, sizeof base.nickname));
        u32 n = 0;
        if (R_SUCCEEDED(accountProfileGetImageSize(&profile, &n)) &&
            n <= 128 * 1024) {
          std::vector<uint8_t> b(n);
          u32 got = 0;
          if (R_SUCCEEDED(accountProfileLoadImage(&profile, b.data(), n, &got)))
            u.icon = decodeImage(b.data(), got, 60);
        }
        accountProfileClose(&profile);
      }
      if (u.name.empty())
        u.name = "User " + std::to_string(i + 1);
      users.push_back(std::move(u));
    }
  users.push_back({WithoutUser, "Unattributed", {}});
  users.push_back({AllUsers, "Totals", {}});
  worker = std::thread([this] { run(); });
}
Stats Data::mergeSystemTotals(Stats events, const Stats &system) {
  // Two overlapping sources, never add OS totals onto reconstructed sessions.
  events.seconds = std::max(events.seconds, system.seconds);
  events.launches = std::max(events.launches, system.launches);
  if (!events.first)
    events.first = system.first;
  if (!events.last)
    events.last = system.last;
  return events;
}
std::map<U64, Stats> Data::allUsersTotals(UserId view) {
  auto snapshotIndex = snapshot(true, view == AllUsers);
  std::map<U64, Stats> out;
  if (view == WithoutUser &&
      (!snapshotIndex || !snapshotIndex->aggregateEnabled))
    return out;
  if (snapshotIndex)
    for (const auto &kv : snapshotIndex->totals)
      if (kv.first.user == view)
        out[kv.first.title] = kv.second;
  // Application-wide OS totals can include deleted accounts and have no
  // reliable ownership breakdown. Strict Combined uses retained sessions only.
  if (view == AllUsers)
    return out;
  std::lock_guard<std::mutex> lock(mutex);
  const auto &summaries =
      view == WithoutUser ? userlessSystemStats : systemStats;
  for (const auto &kv : summaries) {
    if (view == WithoutUser && snapshotIndex &&
        snapshotIndex->hasAttributedTitle(kv.first))
      continue;
    out[kv.first] = mergeSystemTotals(out[kv.first], kv.second);
  }
  return out;
}
std::vector<Title> Data::titleList() {
  std::lock_guard<std::mutex> l(mutex);
  std::vector<Title> out;
  out.reserve(titles.size());
  for (auto &t : titles)
    out.push_back(t.second);
  return out;
}
Title Data::title(U64 id) {
  std::lock_guard<std::mutex> l(mutex);
  auto it = titles.find(id);
  return it == titles.end() ? Title{id, hex(id), false, false} : it->second;
}
std::shared_ptr<const Index> Data::snapshot(bool extended, bool withTotals) {
  if (extended) {
    auto result = withTotals ? std::atomic_load(&totalsIndex)
                             : std::atomic_load(&extendedIndex);
    if (result)
      return result;
  }
  return std::atomic_load(&index);
}
std::string Data::errorText() {
  std::lock_guard<std::mutex> l(mutex);
  return error;
}
void Data::request(U64 id) {
  std::lock_guard<std::mutex> l(mutex);
  if (icons.count(id) || queued.count(id))
    return;
  queued.insert(id);
  requests.push_front(id);
}
std::shared_ptr<Image> Data::icon(U64 id) {
  std::lock_guard<std::mutex> l(mutex);
  auto it = icons.find(id);
  if (it == icons.end())
    return {};
  it->second.age = ++age;
  return it->second.image;
}
void Data::metadata(U64 id, bool withIcon) {
  auto d = std::make_unique<NsApplicationControlData>();
  u64 actual = 0;
  std::string name;
  std::shared_ptr<Image> im;
  if (R_SUCCEEDED(
          nsGetApplicationControlData(NsApplicationControlSource_Storage, id,
                                      d.get(), sizeof(*d), &actual))) {
    auto *n = &d->nacp;
    auto bytes = (uint8_t *)n;
    // Firmware 21 compressed title tables use raw DEFLATE; stb's built-in
    // inflater avoids linking zlib.
    bool readable = true;
    if (bytes[0x3215] == 1) {
      readable = false;
      uint16_t size;
      memcpy(&size, bytes, 2);
      if (size && size <= 0x2ffe) {
        std::vector<char> plain(0x6000);
        int got = stbi_zlib_decode_noheader_buffer(plain.data(), plain.size(),
                                                   (char *)bytes + 2, size);
        if (got >= 0x300) {
          memcpy(bytes, plain.data(), std::min(got, 0x3000));
          readable = true;
        }
      }
    }
    NacpLanguageEntry *e = nullptr;
    if (readable && R_SUCCEEDED(nacpGetLanguageEntry(n, &e)) && e)
      name.assign(e->name, strnlen(e->name, sizeof e->name));
    if (withIcon && actual > sizeof(NacpStruct) &&
        actual - sizeof(NacpStruct) <= sizeof d->icon)
      im = decodeImage(d->icon, actual - sizeof(NacpStruct));
  }
  if (withIcon) {
    std::string custom = "sdmc:/atmosphere/contents/" + hex(id) + "/icon.jpg";
    FILE *f = fopen(custom.c_str(), "rb");
    if (f) {
      std::vector<uint8_t> b(128 * 1024 + 1);
      size_t n = fread(b.data(), 1, b.size(), f);
      fclose(f);
      if (n < b.size())
        if (auto ci = decodeImage(b.data(), n))
          im = ci;
    }
  }
  std::lock_guard<std::mutex> l(mutex);
  auto &t = titles[id];
  t.id = id;
  t.resolved = true;
  if (!name.empty())
    t.name = name;
  if (t.name.empty())
    t.name = hex(id);
  if (withIcon) {
    if (icons.size() >= 32) {
      auto victim =
          std::min_element(icons.begin(), icons.end(), [](auto &a, auto &b) {
            return a.second.age < b.second.age;
          });
      icons.erase(victim);
    }
    icons[id] = {im, ++age};
    queued.erase(id);
  }
  revision++;
}
bool Data::readPdm(Index &idx) {
  s32 total = 0, first = 0, last = 0;
  Result rc = pdmqryGetAvailablePlayEventRange(&total, &first, &last);
  if (R_FAILED(rc)) {
    std::lock_guard<std::mutex> l(mutex);
    error = "PDM range failed: " + hex(rc);
    return false;
  }
  if (total == 0) {
    idx.events.clear();
    progress = 100;
    return true;
  }
  s32 got = 0;
  constexpr int batch = 2048;
  auto raw = std::make_unique<PdmPlayEvent[]>(batch);
  s32 off = first;
  const s32 readStart = off;
  idx.events.reserve(std::max(0, std::min(total, 1000000)));
  while (!stop && off <= last && total) {
    got = 0;
    rc = pdmqryQueryPlayEvent(off, raw.get(), batch, &got);
    if (R_FAILED(rc) || got == 0) {
      std::lock_guard<std::mutex> l(mutex);
      error = "Could not read complete PDM history: " + hex(rc);
      return false;
    }
    for (int i = 0; i < got; ++i) {
      auto &p = raw[i];
      Event e{};
      e.clock = p.timestamp_user;
      e.steady = p.timestamp_steady;
      if (p.play_event_type == PdmPlayEventType_Applet) {
        auto &a = p.event_data.applet;
        if (a.log_policy != PdmPlayLogPolicy_All)
          continue;
        e.title = (U64(a.program_id[0]) << 32) | a.program_id[1];
        if (!e.title)
          continue;
        switch (a.event_type) {
        case PdmAppletEventType_Launch:
          e.kind = Launch;
          break;
        case PdmAppletEventType_Exit:
        case PdmAppletEventType_Exit5:
        case PdmAppletEventType_Exit6:
          e.kind = Exit;
          break;
        case PdmAppletEventType_InFocus:
          e.kind = Focus;
          break;
        case PdmAppletEventType_OutOfFocus:
        case PdmAppletEventType_OutOfFocus4:
          e.kind = Blur;
          break;
        default:
          continue;
        }
      } else if (p.play_event_type == PdmPlayEventType_Account) {
        auto &a = p.event_data.account;
        if (a.type > 1)
          continue;
        e.user = {(U64(a.uid[0]) << 32) | a.uid[1],
                  (U64(a.uid[2]) << 32) | a.uid[3]};
        e.kind = a.type == 0 ? Login : Logout;
      } else
        continue;
      idx.events.push_back(e);
    }
    off += got;
    progress =
        std::min(100u, unsigned(100. * (off - readStart) / std::max(1, total)));
  }
  if (stop)
    return false;
  return true;
}
bool Data::readPdmExtended(Index &idx) {
  s32 total = 0, first = 0, last = 0;
  Result rc = pdmqryGetAvailablePlayEventRange(&total, &first, &last);
  if (R_FAILED(rc)) {
    std::lock_guard<std::mutex> l(mutex);
    error = "PDM range failed: " + hex(rc);
    return false;
  }
  if (total == 0) {
    idx.events.clear();
    extendedReadProgress = 100;
    return true;
  }
  s32 got = 0;
  constexpr int batch = 2048;
  auto raw = std::make_unique<PdmPlayEvent[]>(batch);
  s32 off = first;
  const s32 readStart = off;
  idx.events.reserve(std::max(0, std::min(total, 1000000)));
  while (!stop && off <= last && total) {
    got = 0;
    rc = pdmqryQueryPlayEvent(off, raw.get(), batch, &got);
    if (R_FAILED(rc) || got == 0) {
      std::lock_guard<std::mutex> l(mutex);
      error = "Could not read complete PDM history: " + hex(rc);
      return false;
    }
    for (int i = 0; i < got; ++i) {
      auto &p = raw[i];
      Event e{};
      e.clock = p.timestamp_user;
      e.steady = p.timestamp_steady;
      if (p.play_event_type == PdmPlayEventType_Applet) {
        auto &a = p.event_data.applet;
        if (a.log_policy != PdmPlayLogPolicy_All &&
            a.log_policy != PdmPlayLogPolicy_Unknown3)
          continue;
        e.aggregateOnly = a.log_policy == PdmPlayLogPolicy_Unknown3;
        e.title = (U64(a.program_id[0]) << 32) | a.program_id[1];
        if (!e.title)
          continue;
        switch (a.event_type) {
        case PdmAppletEventType_Launch:
          e.kind = Launch;
          break;
        case PdmAppletEventType_Exit:
        case PdmAppletEventType_Exit5:
        case PdmAppletEventType_Exit6:
          e.kind = Exit;
          break;
        case PdmAppletEventType_InFocus:
          e.kind = Focus;
          break;
        case PdmAppletEventType_OutOfFocus:
        case PdmAppletEventType_OutOfFocus4:
          e.kind = Blur;
          break;
        default:
          continue;
        }
      } else if (p.play_event_type == PdmPlayEventType_Account) {
        auto &a = p.event_data.account;
        if (a.type > 1)
          continue;
        e.user = {(U64(a.uid[0]) << 32) | a.uid[1],
                  (U64(a.uid[2]) << 32) | a.uid[3]};
        e.kind = a.type == 0 ? Login : Logout;
      } else
        continue;
      idx.events.push_back(e);
    }
    off += got;
    extendedReadProgress =
        std::min(100u, unsigned(100. * (off - readStart) / std::max(1, total)));
    if (extendedAtStartup && !loaded)
      progress = extendedReadProgress.load();
  }
  if (stop)
    return false;
  return true;
}
static std::string str(const cmx::JsonValue *v) {
  return v && v->type == cmx::JsonValue::Type::String ? v->string : "";
}
static U64 num(const cmx::JsonValue *v) {
  if (!v || v->type != cmx::JsonValue::Type::Number || v->numberText.empty() ||
      v->numberText[0] == '-')
    return 0;
  char *end = nullptr;
  auto n = strtoull(v->numberText.c_str(), &end, 10);
  return end && !*end ? n : 0;
}
void Data::setOperationPhase(OperationPhase phase) {
  operationProgress = 0;
  operationPhase = phase;
}
bool Data::readImport(Index &idx, const char *file,
                      std::map<U64, std::string> *names) {
  FILE *f = fopen((std::string(Root) + file).c_str(), "rb");
  if (!f)
    return true;
#ifndef __SWITCH__
  ++importReads;
#endif
  struct stat info{};
  fstat(fileno(f), &info);
  if (names)
    setOperationPhase(OperationPhase::ReadingImport);
  cmx::JsonParser p(f);
  std::vector<Session> extra;
  std::vector<Event> extraEvents;
  bool sawUsers = false;
  size_t parsedEvents = 0;
  std::map<U64, std::string> stagedNames;
  auto updateProgress = [&] {
    if (info.st_size > 0) {
      long pos = ftell(f);
      if (pos >= 0) {
        if (names)
          operationProgress =
              std::min(100u, unsigned(100. * pos / info.st_size));
        else
          (loaded ? operationProgress : progress) =
              std::min(95u, unsigned(95. * pos / info.st_size));
      }
    }
  };
  bool ok = p.forEachMember([&](const std::string &key) {
    if (stop)
      return false;
    if (key != "users")
      return p.skipValue();
    sawUsers = true;
    return p.forEachElement([&] {
      UserId uid{};
      std::string userName;
      size_t firstSession = extra.size(), firstEvent = extraEvents.size();
      std::map<U64, std::string> userNames;
      bool userOk = p.forEachMember([&](const std::string &key) {
        if (stop)
          return false;
        if (key == "titles")
          return p.forEachElement([&] {
            U64 tid = 0;
            std::string name;
            Index one;
            bool titleOk = p.forEachMember([&](const std::string &key) {
              if (stop)
                return false;
              if (key == "events")
                return p.forEachElement([&] {
                  if (stop)
                    return false;
                  Event ev{};
                  bool validType = false;
                  bool eventOk = p.forEachMember([&](const std::string &key) {
                    if (key != "clockTimestamp" && key != "steadyTimestamp" &&
                        key != "type")
                      return p.skipValue();
                    cmx::JsonValue v;
                    if (!p.parseValue(v))
                      return false;
                    if (key == "clockTimestamp")
                      ev.clock = num(&v);
                    else if (key == "steadyTimestamp")
                      ev.steady = num(&v);
                    else if (v.type == cmx::JsonValue::Type::Number) {
                      U64 n = num(&v);
                      if (v.numberText.size() == 1 && n <= 5) {
                        ev.kind = Kind(n);
                        validType = true;
                      }
                    } else {
                      const char *kinds[] = {"Launched",      "Closed",
                                             "Gained Focus",  "Lost Focus",
                                             "Account Login", "Account Logout"};
                      for (unsigned n = 0; n < 6; ++n)
                        if (str(&v) == kinds[n]) {
                          ev.kind = Kind(n);
                          validType = true;
                          break;
                        }
                    }
                    return true;
                  });
                  if (!eventOk)
                    return false;
                  if (validType)
                    one.events.push_back(ev);
                  if (++parsedEvents % 4096 == 0)
                    updateProgress();
                  return true;
                });
              if (key != "id" && key != "name")
                return p.skipValue();
              cmx::JsonValue v;
              if (!p.parseValue(v))
                return false;
              if (key == "name")
                name = str(&v);
              else if (v.type == cmx::JsonValue::Type::String)
                tid = strtoull(v.string.c_str(), nullptr, 16);
              else
                tid = num(&v);
              return true;
            });
            if (!titleOk)
              return false;
            if (!tid)
              return true;
            userNames[tid] = name;
            // Resolve the account only after all user members, regardless of
            // key order.
            const UserId placeholder{1, 0};
            for (auto &e : one.events) {
              e.title = tid;
              e.user = placeholder;
            }
            one.build(placeholder);
            for (auto &s : one.sessions) {
              auto begin = s.eventBegin;
              s.eventBegin = extraEvents.size();
              extraEvents.insert(extraEvents.end(), one.events.begin() + begin,
                                 one.events.begin() + begin + s.eventCount);
              extra.push_back(std::move(s));
            }
            updateProgress();
            return true;
          });
        if (key != "id" && key != "name")
          return p.skipValue();
        cmx::JsonValue v;
        if (!p.parseValue(v))
          return false;
        if (key == "name") {
          userName = str(&v);
        }
        if (key == "id" && !uid.valid()) {
          if (v.type == cmx::JsonValue::Type::String && v.string.size() == 32)
            uid = {strtoull(v.string.substr(0, 16).c_str(), nullptr, 16),
                   strtoull(v.string.substr(16).c_str(), nullptr, 16)};
          else if (v.array.size() == 2)
            uid = {num(&v.array[0]), num(&v.array[1])};
        }
        return true;
      });
      if (!userOk)
        return false;
      // A matching local username takes precedence over a foreign console ID.
      for (const auto &u : users)
        if (!specialUser(u.id) && u.name == userName) {
          uid = u.id;
          break;
        }
      if (!uid.valid() || specialUser(uid)) {
        extra.resize(firstSession);
        extraEvents.resize(firstEvent);
        return true;
      }
      for (size_t i = firstSession; i < extra.size(); ++i)
        extra[i].users = {uid};
      for (size_t i = firstEvent; i < extraEvents.size(); ++i)
        extraEvents[i].user = uid;
      for (auto &kv : userNames)
        stagedNames[kv.first] = std::move(kv.second);
      return true;
    });
  });
  if (ok)
    ok = p.complete();
  fclose(f);
  if (!ok || !sawUsers || stop)
    return false;
  // Identity includes the steady launch timestamp: clock changes can produce
  // different real sessions with the same wall-clock start.
  using Identity = std::tuple<UserId, U64, U64, U64>;
  auto identity = [](const Session &s, UserId u,
                     const std::vector<Event> &events) {
    U64 steady = s.eventBegin < events.size() ? events[s.eventBegin].steady : 0;
    return Identity{u, s.title, s.start, steady};
  };
  if (names)
    setOperationPhase(OperationPhase::MergingImport);
  const size_t mergeWork = idx.sessions.size() + extra.size();
  size_t merged = 0;
  auto mergeProgress = [&] {
    if (names && ++merged % 4096 == 0)
      operationProgress =
          unsigned(100. * merged / std::max(size_t(1), mergeWork));
  };
  std::set<size_t> replaced;
  std::map<Identity, size_t> seen;
  for (size_t i = 0; i < idx.sessions.size(); ++i) {
    for (auto u : idx.sessions[i].users)
      seen[identity(idx.sessions[i], u, idx.events)] = i;
    mergeProgress();
  }
  for (auto &incoming : extra) {
    mergeProgress();
    UserId u = incoming.users.front();
    auto key = identity(incoming, u, extraEvents);
    auto it = seen.find(key);
    if (it != seen.end()) {
      auto &existing = idx.sessions[it->second];
      // Exports are snapshots, not independent launches. Prefer the fuller
      // snapshot instead of counting both or discarding an imported completion.
      if (std::make_tuple(incoming.seconds, incoming.end,
                          incoming.spans.size()) <=
          std::make_tuple(existing.seconds, existing.end,
                          existing.spans.size()))
        continue;
      replaced.insert(it->second);
      existing.users.erase(
          std::remove(existing.users.begin(), existing.users.end(), u),
          existing.users.end());
    }
    size_t begin = incoming.eventBegin;
    incoming.eventBegin = idx.events.size();
    idx.events.insert(idx.events.end(), extraEvents.begin() + begin,
                      extraEvents.begin() + begin + incoming.eventCount);
    seen[key] = idx.sessions.size();
    idx.sessions.push_back(std::move(incoming));
  }
  if (names)
    setOperationPhase(OperationPhase::IndexingImport);
  size_t originalPosition = 0;
  idx.sessions.erase(std::remove_if(idx.sessions.begin(), idx.sessions.end(),
                                    [&](const Session &s) {
                                      return replaced.count(
                                                 originalPosition++) &&
                                             s.users.empty();
                                    }),
                     idx.sessions.end());
  if (idx.aggregateEnabled)
    idx.rebuildExtendedTotals();
  else
    idx.rebuildTotals();
  if (names)
    *names = std::move(stagedNames);
  else
    commitNames(stagedNames);
  return true;
}
void Data::commitNames(const std::map<U64, std::string> &names) {
  std::lock_guard<std::mutex> l(mutex);
  for (const auto &kv : names) {
    auto &t = titles[kv.first];
    t.id = kv.first;
    if (!kv.second.empty())
      t.name = kv.second;
  }
}
void Data::run() {
  dirs();
  bool ns = false;
  bool pdm = R_SUCCEEDED(pdmqryInitialize());
  auto idx = std::make_shared<Index>();
  stage = Stage::ReadingNative;
  progress = 0;
  revision++;
  bool ok = false;
  if (extendedAtStartup) {
    auto broad = std::make_shared<Index>();
    ok = pdm && readPdmExtended(*broad);
    if (ok) {
      broad->buildExtended();
      std::set<UserId> currentUsers;
      for (const auto &u : users)
        if (!specialUser(u.id))
          currentUsers.insert(u.id);
      broad->restrictCombinedTo(currentUsers);
      idx->events.reserve(broad->events.size());
      for (const auto &event : broad->events)
        if (!event.aggregateOnly)
          idx->events.push_back(event);
      extendedNativeIndex = broad;
    }
  } else
    ok = pdm && readPdm(*idx);
  if (!ok)
    idx->events.clear();
  if (!pdm) {
    std::lock_guard<std::mutex> l(mutex);
    error = "PDM service is unavailable. Play history cannot be read.";
  }
  if (!stop) {
    stage = Stage::NativeIndex;
    progress = 0;
    revision++;
    idx->build();
    std::shared_ptr<const Index> native = idx;
    std::atomic_store(&nativeIndex, native);
    if (exists(std::string(Root) + "importedData.json")) {
      stage = Stage::ReadingImport;
      progress = 0;
      revision++;
      idx = std::make_shared<Index>(*idx);
      if (!readImport(*idx, "importedData.json")) {
        std::lock_guard<std::mutex> l(mutex);
        error =
            "Imported history is malformed; native history is still available.";
      }
    }
    stage = Stage::Finalizing;
    progress = 0;
    std::lock_guard<std::mutex> l(mutex);
    for (auto &kv : idx->totals) {
      auto &t = titles[kv.first.title];
      t.id = kv.first.title;
      if (t.name.empty())
        t.name = hex(t.id);
    }
  }
  if (!stop) {
    std::shared_ptr<const Index> imm = idx;
    std::atomic_store(&index, imm);
    progress = 100;
    stage = Stage::Ready;
    loaded = true;
    revision++;
  }
  // Do not retain the original imported publication for the worker lifetime
  // after a later explicit import/delete replaces it.
  idx.reset();
  // Metadata IPC and installed-title enumeration must not gate the usable
  // history.
  if (!stop)
    ns = R_SUCCEEDED(nsInitialize());
  if (ns) {
    NsApplicationRecord records[256];
    s32 off = 0, n = 0;
    do {
      n = 0;
      if (R_FAILED(nsListApplicationRecord(records, 256, off, &n)))
        break;
      {
        std::lock_guard<std::mutex> l(mutex);
        for (int i = 0; i < n; ++i) {
          auto id = records[i].application_id;
          auto &t = titles[id];
          t.id = id;
          t.installed = true;
          if (t.name.empty())
            t.name = hex(id);
        }
      }
      off += n;
    } while (n == 256 && !stop);
    revision++;
  }
  std::vector<U64> summaryIds;
  size_t summaryPosition = 0;
  bool summariesStarted = false;
  unsigned extendedGeneration = UINT_MAX;
  std::set<UserId> knownAccounts;
  std::set<U64> attributedTitles;
  while (!stop) {
    if (allUsersRequested &&
        (!summariesStarted || extendedGeneration != historyGeneration.load())) {
      std::lock_guard<std::mutex> publication(indexMutation);
      if (!summariesStarted) {
        allUsersStatsDone = false;
        if (!extendedNativeIndex) {
          auto native = std::make_shared<Index>();
          if (pdm && readPdmExtended(*native))
            native->buildExtended();
          else {
            ++allUsersStatsFailed;
            auto original = std::atomic_load(&nativeIndex);
            if (original)
              *native = *original;
            native->aggregateEnabled = true;
            native->rebuildExtendedTotals();
          }
          std::set<UserId> currentUsers;
          for (const auto &u : users)
            if (!specialUser(u.id))
              currentUsers.insert(u.id);
          native->restrictCombinedTo(currentUsers);
          extendedNativeIndex = native;
        }
        // Only native account history and installed titles discover Userless
        // catalog entries. Imported names/accounts never widen attribution.
        std::set<U64> visibleTitles;
        for (const auto &kv : extendedNativeIndex->totals)
          if (!specialUser(kv.first.user) && kv.first.user.valid())
            visibleTitles.insert(kv.first.title);
        for (const auto &t : titleList())
          if (t.installed)
            visibleTitles.insert(t.id);
        extendedNativeIndex->restrictAggregateTitlesTo(visibleTitles);
        for (const auto &u : users)
          if (!specialUser(u.id))
            knownAccounts.insert(u.id);
        for (const auto &session : extendedNativeIndex->sessions) {
          for (auto u : session.users)
            knownAccounts.insert(u);
          if (!session.users.empty())
            attributedTitles.insert(session.title);
        }
        for (const auto &e : extendedNativeIndex->events)
          if (e.user.valid() && !specialUser(e.user))
            knownAccounts.insert(e.user);
        if (!knownAccounts.empty())
          for (auto id : visibleTitles)
            if (!attributedTitles.count(id))
              summaryIds.push_back(id);
        {
          std::lock_guard<std::mutex> lock(mutex);
          systemStats.clear();
          userlessSystemStats.clear();
          for (const auto &kv : extendedNativeIndex->totals) {
            auto &title = titles[kv.first.title];
            title.id = kv.first.title;
            if (title.name.empty())
              title.name = hex(title.id);
          }
        }
        summariesStarted = true;
      }
      auto view = std::make_shared<Index>();
      if (view->composeViews(std::atomic_load(&index), extendedNativeIndex,
                             false)) {
        std::shared_ptr<const Index> current = view;
        std::atomic_store(&extendedIndex, current);
      }
      extendedGeneration = historyGeneration.load();
      ++revision;
    }
    if (totalsRequested && summariesStarted &&
        !std::atomic_load(&totalsIndex)) {
      std::lock_guard<std::mutex> publication(indexMutation);
      auto view = std::make_shared<Index>();
      if (view->composeViews(std::atomic_load(&index), extendedNativeIndex,
                             true)) {
        std::shared_ptr<const Index> current = view;
        std::atomic_store(&totalsIndex, current);
        ++revision;
      }
    }
    if (allUsersRequested && !allUsersStatsDone) {
      if (pdm && summaryPosition < summaryIds.size()) {
        U64 titleId = summaryIds[summaryPosition++];
        PdmPlayStatistics raw{};
        Result rc =
            pdmqryQueryPlayStatisticsByApplicationId(titleId, true, &raw);
        if (R_SUCCEEDED(rc)) {
          Stats stats{};
          stats.seconds = raw.playtime / 1000000000ULL;
          stats.launches = raw.total_launches;
          stats.first = raw.first_timestamp_user;
          stats.last = raw.last_timestamp_user;
          // Never subtract retained user history from a possibly longer OS
          // total. A whole-title fallback is eligible only with no attributed
          // sessions and successful zero-attribution queries for every known
          // account.
          bool noAccount =
              !knownAccounts.empty() && !attributedTitles.count(titleId);
          if (noAccount && (stats.seconds || stats.launches)) {
            for (auto account : knownAccounts) {
              if (stop) {
                noAccount = false;
                break;
              }
              PdmPlayStatistics perUser{};
              AccountUid id{{account.a, account.b}};
              Result check =
                  pdmqryQueryPlayStatisticsByApplicationIdAndUserAccountId(
                      titleId, id, true, &perUser);
              if (R_FAILED(check) || perUser.playtime ||
                  perUser.total_launches) {
                noAccount = false;
                break;
              }
            }
          } else
            noAccount = false;
          std::lock_guard<std::mutex> lock(mutex);
          systemStats[titleId] = stats;
          if (noAccount)
            userlessSystemStats[titleId] = stats;
        } else
          ++allUsersStatsFailed;
        if (summaryPosition % 16 == 0) {
          ++summaryRevision;
          ++revision;
        }
      } else {
        if (!pdm)
          ++allUsersStatsFailed;
        allUsersStatsDone = true;
        ++summaryRevision;
        ++revision;
      }
    }
    U64 id = 0;
    bool icon = false;
    {
      std::lock_guard<std::mutex> l(mutex);
      if (!requests.empty()) {
        id = requests.front();
        requests.pop_front();
        icon = true;
      } else
        for (auto &kv : titles)
          if (!kv.second.resolved) {
            id = kv.first;
            break;
          }
    }
    if (id && ns) {
      metadata(id, icon);
    } else
      svcSleepThread(allUsersRequested && !allUsersStatsDone ? 1000000
                                                             : 20000000);
  }
  if (pdm)
    pdmqryExit();
  if (ns)
    nsExit();
  (void)ok;
}
bool Data::exportJson(std::string &err) {
  auto idx = snapshot();
  if (!idx || !loaded) {
    err = "History is still loading.";
    return false;
  }
  std::string path = std::string(Root) + "export.json", tmp = path + ".tmp";
  FILE *f = fopen(tmp.c_str(), "wb");
  if (!f) {
    err = "Cannot create export.json.";
    return false;
  }
  time_t now = time(nullptr);
  tm stamp{};
  localtime_r(&now, &stamp);
  char label[64];
  strftime(label, sizeof label, "%B %d %Y, %T", &stamp);
  fprintf(f,
          "{\"exportString\":%s,\"exportTimestamp\":%llu,\"exportVersion\":"
          "\"Lean 1.1.0\",\"users\":[",
          quote(label).c_str(), (unsigned long long)now);
  U64 totalEvents = 0, completedEvents = 0;
  for (const auto &s : idx->sessions)
    totalEvents += U64(s.eventCount) * s.users.size();
  bool fu = true;
  const char *kinds[] = {"Launched",   "Closed",        "Gained Focus",
                         "Lost Focus", "Account Login", "Account Logout"};
  for (auto &u : users) {
    if (specialUser(u.id))
      continue;
    fprintf(f, "%s{\"id\":%s,\"name\":%s,\"titles\":[", fu ? "" : ",",
            quote(hex(u.id.a) + hex(u.id.b)).c_str(), quote(u.name).c_str());
    fu = false;
    bool ft = true;
    for (auto &kv : idx->byTitle) {
      if (!(kv.first.user == u.id))
        continue;
      auto t = title(kv.first.title);
      const auto &st = idx->totals.at(kv.first);
      fprintf(f,
              "%s{\"id\":%s,\"name\":%s,\"summary\":{\"playtime\":%llu,"
              "\"launches\":%u,\"firstPlayed\":"
              "%llu,\"lastPlayed\":%llu},\"events\":[",
              ft ? "" : ",", quote(hex(t.id)).c_str(), quote(t.name).c_str(),
              (unsigned long long)st.seconds, st.launches,
              (unsigned long long)st.first, (unsigned long long)st.last);
      ft = false;
      bool fe = true;
      for (auto si : kv.second) {
        const auto &s = idx->sessions[si];
        for (uint32_t i = s.eventBegin;
             i < s.eventBegin + s.eventCount && i < idx->events.size(); ++i) {
          const auto &e = idx->events[i];
          if (++completedEvents % 4096 == 0)
            operationProgress =
                unsigned(95. * completedEvents / std::max(U64(1), totalEvents));
          if ((e.kind == Login || e.kind == Logout) && !(e.user == u.id))
            continue;
          fprintf(f,
                  "%s{\"clockTimestamp\":%llu,\"steadyTimestamp\":%llu,"
                  "\"type\":\"%s\"}",
                  fe ? "" : ",", (unsigned long long)e.clock,
                  (unsigned long long)e.steady, kinds[e.kind]);
          fe = false;
        }
      }
      fprintf(f, "]}");
      operationProgress =
          unsigned(95. * completedEvents / std::max(U64(1), totalEvents));
    }
    fprintf(f, "]}");
  }
  fprintf(f, "]}\n");
  bool ok = !ferror(f);
  ok = (fclose(f) == 0) && ok;
  if (!ok) {
    remove(tmp.c_str());
    err = "SD card write failed.";
    return false;
  } // safe rename with rollback
  std::string bak = path + ".bak";
  bool old = exists(path);
  if (old) {
    remove(bak.c_str());
    if (rename(path.c_str(), bak.c_str())) {
      err = "Cannot back up export.";
      return false;
    }
  }
  if (rename(tmp.c_str(), path.c_str())) {
    if (old)
      rename(bak.c_str(), path.c_str());
    err = "Cannot finish export.";
    return false;
  }
  if (old)
    remove(bak.c_str());
  operationProgress = 100;
  return true;
}
bool Data::importJson(std::string &err) {
  std::lock_guard<std::mutex> publication(indexMutation);
  auto old = std::atomic_load(&nativeIndex);
  if (!old || !loaded) {
    err = "History is still loading.";
    return false;
  }
  if (!exists(std::string(Root) + "import.json")) {
    err = "Place import.json in /switch/NX-Activity-Log first.";
    return false;
  }
  setOperationPhase(OperationPhase::PreparingImport);
  auto next = std::make_shared<Index>(*old);
  std::map<U64, std::string> names;
  if (!readImport(*next, "import.json", &names)) {
    err = "Invalid import.json. Existing history was not changed.";
    return false;
  } // preserve original format: the reader accepts both old internal and public
    // exports
  setOperationPhase(OperationPhase::SavingImport);
  if (!copyFile(std::string(Root) + "import.json",
                std::string(Root) + "importedData.json", &operationProgress)) {
    err = "Cannot save imported history.";
    return false;
  }
  setOperationPhase(OperationPhase::FinishingImport);
  commitNames(names);
  std::shared_ptr<const Index> imm = next;
  std::atomic_store(&index, imm);
  std::atomic_store(&extendedIndex, std::shared_ptr<const Index>{});
  std::atomic_store(&totalsIndex, std::shared_ptr<const Index>{});
  totalsRequested = false;
  ++historyGeneration;
  revision++;
  operationProgress = 100;
  return true;
}
bool Data::deleteImport(std::string &err) {
  std::lock_guard<std::mutex> publication(indexMutation);
  if (!loaded) {
    err = "Full history is still loading.";
    return false;
  }
  if (remove((std::string(Root) + "importedData.json").c_str()) &&
      exists(std::string(Root) + "importedData.json")) {
    err = "Cannot remove imported history.";
    return false;
  }
  auto native = std::atomic_load(&nativeIndex);
  if (native)
    std::atomic_store(&index, native);
  std::atomic_store(&extendedIndex, std::shared_ptr<const Index>{});
  std::atomic_store(&totalsIndex, std::shared_ptr<const Index>{});
  totalsRequested = false;
  ++historyGeneration;
  revision++;
  err = "Imported history removed. Native play history was not changed.";
  return true;
}
} // namespace lean
