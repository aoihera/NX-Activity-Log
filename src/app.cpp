#include "app.h"
#include "ui/graph_style.h"
#include "ui/image_scale.h"
#include "ui/session_events.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <sys/stat.h>
#define STBI_NO_STDIO
#include "stb_image.h"
namespace lean {
using cmx::ui::rgba;
static U64 ms() { return armGetSystemTick() / (armGetSystemTickFreq() / 1000); }
static const char *sortKeys[] = {
    "name",         "leastPlaytime", "mostPlaytime",  "leastLaunched",
    "mostLaunched", "firstPlayed",   "recentlyPlayed"};
// Display order is independent of stable persisted sort IDs/comparators.
static constexpr std::array<int, 7> sortOrder = {6, 2, 1, 0, 5, 4, 3};
static int sortChoice(int id) {
  return int(std::find(sortOrder.begin(), sortOrder.end(), id) -
             sortOrder.begin());
}
static constexpr int toolsTopPadding = 20;
static const char *colorKeys[] = {
    "accent",      "altBG",     "bg",        "fg",       "highlight1",
    "highlightBG", "mutedLine", "mutedText", "selected", "text"};
App::~App() {
  if (job.joinable())
    job.join();
  data.shutdown();
  canvas.reset();
  if (fbOpen)
    framebufferClose(&fb);
  if (plOpen)
    plExit();
  if (romOpen)
    romfsExit();
  // A normal return would hand control to hbloader, which reloads this NRO.
  // Match the original user-page app: ask Horizon to close the current library
  // applet.
  if (userPage)
    appletRequestExitToSelf();
}
UserId App::uid() const {
  return data.users.empty() ? UserId{} : data.users[user].id;
}
std::string App::subst(std::string s, const std::string &k,
                       const std::string &v) {
  std::string token = "$[" + k + "]";
  size_t p = 0;
  while ((p = s.find(token, p)) != std::string::npos) {
    s.replace(p, token.size(), v);
    p += v.size();
  }
  return s;
}
static void flatten(const cmx::JsonValue &v, const std::string &key,
                    std::map<std::string, std::string> &out) {
  if (v.type == cmx::JsonValue::Type::String)
    out[key] = v.string;
  else
    for (auto &kv : v.object)
      flatten(kv.second, key.empty() ? kv.first : key + "." + kv.first, out);
}
void App::loadLanguage() {
  languageNames = {
      tr("common.default"), "English", "Français", "Deutsch",   "Italiano",
      "Português",          "Русский", "Español",  "Türkçe",    "繁體中文",
      "简体中文",           "한국어",  "日本語",   "Українська"};
  languageFiles = {"en", "en", "fr",      "de",      "it", "pt-BR", "ru",
                   "es", "tr", "zh-HANT", "zh-HANS", "ko", "ja",    "ua"};
  const char *configNames[] = {
      "Default",   "English", "French",   "German",   "Italian",
      "Portugese", "Russian", "Spanish",  "Turkish",  "ChineseTraditional",
      "Chinese",   "Korean",  "Japanese", "Ukrainian"};
  auto it = cfg.ini.find("general.language");
  if (it != cfg.ini.end())
    for (int i = 0; i < 14; ++i)
      if (it->second == configNames[i])
        cfg.language = i;
  int selected = cfg.language;
  if (!selected) {
    u64 code;
    SetLanguage lang;
    setInitialize();
    if (R_SUCCEEDED(setGetSystemLanguage(&code)) &&
        R_SUCCEEDED(setMakeLanguage(code, &lang))) {
      switch (lang) {
      case SetLanguage_FR:
      case SetLanguage_FRCA:
        selected = 2;
        break;
      case SetLanguage_DE:
        selected = 3;
        break;
      case SetLanguage_IT:
        selected = 4;
        break;
      case SetLanguage_PT:
        selected = 5;
        break;
      case SetLanguage_RU:
        selected = 6;
        break;
      case SetLanguage_ES:
      case SetLanguage_ES419:
        selected = 7;
        break;
      case SetLanguage_ZHHANT:
      case SetLanguage_ZHTW:
        selected = 9;
        break;
      case SetLanguage_ZHHANS:
      case SetLanguage_ZHCN:
        selected = 10;
        break;
      case SetLanguage_KO:
        selected = 11;
        break;
      case SetLanguage_JA:
        selected = 12;
        break;
      default:
        break;
      }
    }
    setExit();
  }
  auto load = [&](const std::string &name,
                  std::map<std::string, std::string> &out) {
    out.clear();
    FILE *f = fopen(("romfs:/" + name + ".json").c_str(), "rb");
    if (f) {
      cmx::JsonParser p(f);
      cmx::JsonValue v;
      if (p.parseValue(v))
        flatten(v, "", out);
      fclose(f);
    }
  };
  load("en", english);
  load(languageFiles[selected], strings);
  languageNames[0] = tr("common.default");
}
std::string App::tr(const std::string &k, const std::string &fallback) {
  auto it = strings.find(k);
  if (it != strings.end())
    return it->second;
  it = english.find(k);
  return it != english.end() ? it->second : fallback.empty() ? k : fallback;
}
std::string App::duration(U64 s, const std::string &prefix) {
  U64 h = s / 3600, m = (s / 60) % 60, sec = s % 60;
  std::string key;
  if (h) {
    if (h == 1)
      key = m == 0 ? "1hr" : m == 1 ? "1hr1min" : "1hrMins";
    else
      key = m == 0 ? "hrs" : m == 1 ? "hrs1min" : "hrsMins";
  } else if (m) {
    if (m == 1)
      key = sec == 0 ? "1min" : sec == 1 ? "1min1sec" : "1minSecs";
    else
      key = sec == 0 ? "mins" : sec == 1 ? "mins1sec" : "minsSecs";
  } else
    key = prefix == "common.playedFor" ? "0min"
          : s == 0                     ? "0sec"
          : s == 1                     ? "1sec"
                                       : "secs";
  auto out = tr(prefix + "." + key);
  out = subst(out, "h", std::to_string(h));
  out = subst(out, "m", std::to_string(m));
  return subst(out, "s", std::to_string(sec));
}
static const char *monthKeys[] = {"jan", "feb", "mar", "apr", "may", "jun",
                                  "jul", "aug", "sep", "oct", "nov", "dec"};
std::string App::dateTemplate(const std::string &pattern, const tm &val) {
  int day = val.tm_mday;
  auto suffix = tr("common.dateSuffix." +
                   std::string(day % 100 >= 11 && day % 100 <= 13 ? "th"
                               : day % 10 == 1                    ? "st"
                               : day % 10 == 2                    ? "nd"
                               : day % 10 == 3                    ? "rd"
                                                                  : "th"));
  auto s = subst(pattern, "m",
                 tr(std::string("common.month.") +
                    monthKeys[std::clamp(val.tm_mon, 0, 11)]));
  s = subst(s, "d", std::to_string(day));
  s = subst(s, "s", suffix);
  return subst(s, "y",
               std::to_string(val.tm_year + 1900) + tr("common.yearSuffix"));
}
std::string App::dateString(U64 timestamp, bool clock) {
  if (!timestamp)
    return "—";
  time_t t = timestamp;
  tm val{};
  localtime_r(&t, &val);
  auto s = dateTemplate(tr("common.dateFormatYear"), val);
  if (clock) {
    char b[40];
    strftime(b, sizeof b, cfg.h24 ? "  %H:%M" : "  %I:%M %p", &val);
    s += b;
  }
  return s;
}
std::string App::lastPlayed(U64 timestamp) {
  time_t now = time(nullptr);
  if (timestamp > U64(now))
    return tr("common.lastPlayed.future");
  U64 delta = U64(now) - timestamp;
  if (delta < 60)
    return tr("common.lastPlayed.secs");
  if (delta < 3600)
    return subst(
        tr(delta < 120 ? "common.lastPlayed.1min" : "common.lastPlayed.mins"),
        "m", std::to_string(delta / 60));
  if (delta < 86400)
    return subst(
        tr(delta < 7200 ? "common.lastPlayed.1hr" : "common.lastPlayed.hrs"),
        "h", std::to_string(delta / 3600));
  if (delta < 7 * 86400)
    return subst(tr(delta < 2 * 86400 ? "common.lastPlayed.1day"
                                      : "common.lastPlayed.days"),
                 "d", std::to_string(delta / 86400));
  time_t t = timestamp;
  tm date{}, current{};
  localtime_r(&t, &date);
  localtime_r(&now, &current);
  return dateTemplate(tr(date.tm_year == current.tm_year
                             ? "common.lastPlayed.date"
                             : "common.lastPlayed.dateYear"),
                      date);
}
void App::palette() {
  bool light = cfg.theme == 1;
  if (cfg.theme == 0 || (cfg.theme == 3 && custom.empty())) {
    ColorSetId id;
    setsysInitialize();
    if (R_SUCCEEDED(setsysGetColorSetId(&id)))
      light = id == ColorSetId_Light;
    setsysExit();
  }
  colors = light ? Palette{rgba(50, 80, 240),   rgba(235, 235, 235),
                           rgba(231, 231, 231), rgba(0, 0, 0),
                           rgba(130, 130, 130), rgba(200, 200, 200),
                           rgba(253, 253, 253), rgba(0, 200, 190)}
                 : Palette{rgba(0, 255, 203),   rgba(45, 45, 45),
                           rgba(49, 49, 49),    rgba(255, 255, 255),
                           rgba(160, 160, 160), rgba(100, 100, 100),
                           rgba(35, 35, 40),    rgba(0, 220, 220)};
  colors.fg = colors.line;
  if (custom.empty()) {
    custom = {{"accent", colors.accent},
              {"altBG", colors.alt},
              {"bg", colors.bg},
              {"fg", colors.line},
              {"highlight1", colors.highlight},
              {"highlight2", rgba(0, 250, 250)},
              {"highlightBG", colors.focus},
              {"mutedLine", colors.line},
              {"mutedText", colors.muted},
              {"selected", rgba(0, 250, 200, 50)},
              {"text", colors.text}};
    std::ifstream f(std::string(ConfigRoot) + "theme.ini");
    std::string s, section;
    while (std::getline(f, s)) {
      if (s.empty())
        continue;
      if (s[0] == '[') {
        section = s.substr(1, s.find(']') - 1);
        continue;
      }
      auto p = s.find('=');
      if (p == std::string::npos || !custom.count(section))
        continue;
      auto k = s.substr(0, p);
      k.erase(std::remove_if(k.begin(), k.end(),
                             [](char c) { return c == ' ' || c == '\t'; }),
              k.end());
      int v = std::clamp(atoi(s.c_str() + p + 1), 0, 255);
      auto &c = custom[section];
      if (k == "r")
        c.r = v;
      if (k == "g")
        c.g = v;
      if (k == "b")
        c.b = v;
      if (k == "a")
        c.a = v;
    }
  }
  if (cfg.theme == 3) {
    colors = {custom["accent"],      custom["bg"],        custom["altBG"],
              custom["text"],        custom["mutedText"], custom["mutedLine"],
              custom["highlightBG"], custom["highlight1"]};
    colors.fg = custom["fg"];
    // Static selection tint, precomposited once on theme changes (no extra draw
    // pass).
    auto over = custom["selected"], under = colors.focus;
    int alpha = over.a * 255 + under.a * (255 - over.a);
    if (alpha) {
      auto channel = [&](int a, int b) {
        return uint8_t((a * over.a * 255 + b * under.a * (255 - over.a)) /
                       alpha);
      };
      colors.focus = rgba(channel(over.r, under.r), channel(over.g, under.g),
                          channel(over.b, under.b), uint8_t(alpha / 255));
    }
  }
  dirty = true;
}
void App::backgroundLoad() {
  if (backgroundRead)
    return;
  backgroundRead = true;
  FILE *f = fopen((std::string(ConfigRoot) + "background.png").c_str(), "rb");
  if (!f)
    f = fopen((std::string(ConfigRoot) + "background.jpg").c_str(), "rb");
  if (!f)
    return;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  rewind(f);
  if (n <= 0 || n > 16 * 1024 * 1024) {
    fclose(f);
    return;
  }
  std::vector<uint8_t> b(n);
  bool ok = fread(b.data(), 1, n, f) == size_t(n);
  fclose(f);
  if (!ok)
    return;
  int w, h, ch;
  if (!stbi_info_from_memory(b.data(), n, &w, &h, &ch) || w < 1 || h < 1 ||
      w > 8192 || h > 8192)
    return;
  auto *p = stbi_load_from_memory(b.data(), n, &w, &h, &ch, 3);
  if (!p)
    return;
  background.resize(1280 * 720);
  for (int y = 0; y < 720; ++y)
    for (int x = 0; x < 1280; ++x) {
      auto *q = p + ((y * h / 720) * w + x * w / 1280) * 3;
      background[y * 1280 + x] =
          ((q[0] >> 3) << 11) | ((q[1] >> 2) << 5) | (q[2] >> 3);
    }
  stbi_image_free(p);
}
bool App::init() {
  // Parse settings once before choosing the worker's native-read policy. Only
  // a real selected User Page account with explicit opt-in gets a broad read.
  cfg.load();
  UserId initialUser{};
  const auto *appletInfo = appletGetAppletInfo();
  userPage = appletGetAppletType() == AppletType_LibraryApplet && appletInfo &&
             appletInfo->info.appletId == AppletId_LibraryAppletMyPage;
  if (userPage) {
    AppletStorage storage;
    for (int n = 0; n < 2; ++n) {
      if (R_FAILED(appletPopInData(&storage)))
        break;
      if (n == 1) {
        AccountUid selected{};
        if (R_SUCCEEDED(
                appletStorageRead(&storage, 8, &selected, sizeof selected)))
          initialUser = {selected.uid[0], selected.uid[1]};
      }
      appletStorageClose(&storage);
    }
  }
  data.start(userPage && cfg.includesUserless(initialUser));
  romOpen = R_SUCCEEDED(romfsInit());
  period = cfg.view;
  sort = cfg.sort;
  date = time(nullptr);
  palette();
  loadLanguage();
  plOpen = R_SUCCEEDED(plInitialize(PlServiceType_User));
  if (!plOpen)
    return false;
  PlFontData f{};
  for (auto type : {PlSharedFontType_Standard, PlSharedFontType_NintendoExt})
    if (R_SUCCEEDED(plGetSharedFontByType(&f, type)))
      font.add(f.address);
  font.setFallbackLoader(
      [next =
           int(PlSharedFontType_ChineseSimplified)]() mutable -> const void * {
        while (next < int(PlSharedFontType_NintendoExt)) {
          PlFontData fallback{};
          auto type = PlSharedFontType(next++);
          if (R_SUCCEEDED(plGetSharedFontByType(&fallback, type)))
            return fallback.address;
        }
        return nullptr;
      });
  if (R_FAILED(framebufferCreate(&fb, nwindowGetDefault(), 1280, 720,
                                 PIXEL_FORMAT_RGBA_8888, 2)))
    return false;
  fbOpen = true;
  framebufferMakeLinear(&fb);
  pixels.resize(1280 * 720 * 4);
  canvas = std::make_unique<Canvas>(pixels.data(), 1280 * 4, 1280, 720);
  padConfigureInput(1, HidNpadStyleSet_NpadStandard);
  padInitializeDefault(&pad);
  hidInitializeTouchScreen();
  for (int i = 0; i < int(data.users.size()); ++i)
    if (initialUser.valid() && data.users[i].id == initialUser) {
      user = i;
      screen = cfg.screen ? All : Recent;
      menu = cfg.screen;
      break;
    }
  if (data.users.size() == 1 && screen == Users) {
    screen = cfg.screen ? All : Recent;
    menu = cfg.screen;
  }
  sidebar = screen != Users;
  if (screen != Users && cfg.includesUserless(uid()))
    data.requestAllUsers();
  makePeriod();
  return true;
}
void App::change(Screen s) {
  if (s != Users)
    viewChooserReturn.reset();
  screen = s;
  selection = 0;
  headerPart = 0;
  scroll = 0;
  sidebar = s == Recent || s == All || s == Settings;
  if (s == Recent)
    menu = 0;
  if (s == All)
    menu = 1;
  if (s == Settings)
    menu = 2;
  rebuild();
  dirty = true;
}
void App::pushScreen(Screen target) {
  backStack.push_back(
      {screen, selection, scroll, menu, headerPart, sidebar, activeTitle});
  change(target);
  sidebar = false;
}
void App::popScreen(Screen fallback) {
  if (backStack.empty()) {
    change(fallback);
    sidebar = false;
    return;
  }
  auto state = backStack.back();
  backStack.pop_back();
  activeTitle = state.title;
  change(state.screen);
  selection = state.selection;
  menu = state.menu;
  headerPart = state.headerPart;
  sidebar = state.sidebar;
  rebuild();
  scroll = std::clamp(state.scroll, 0, std::max(0, contentHeight() - 535));
  dirty = true;
}
bool App::selectable(int n) const {
  if (n < 0 || n >= itemCount())
    return false;
  if (screen == Settings) {
    if (n == 15 && specialUser(uid()))
      return false;
    if (n == 2 && cfg.theme != 3)
      return false;
    if (n == 11 && !exists(std::string(Root) + "importedData.json"))
      return false;
  }
  return true;
}
void App::moveSelection(int d) {
  int n = selection + d;
  while (n >= 0 && n < itemCount()) {
    if (selectable(n)) {
      selection = n;
      break;
    }
    n += d;
  }
  ensureVisible();
}
void App::sessionHelp() {
  showModal(tr("details.playSessions"), {tr("common.close")}, [](int) {});
  modal->body = tr("details.popup.heading") + "\n\n" +
                tr("details.popup.msg1") + "\n\n" + tr("details.popup.msg2") +
                "\n\n" + tr("details.popup.msg3");
}
void App::makePeriod() {
  tm t{};
  localtime_r(&date, &t);
  t.tm_sec = t.tm_min = t.tm_hour = 0;
  if (period == 1)
    t.tm_mday = 1;
  if (period == 2) {
    t.tm_mon = 0;
    t.tm_mday = 1;
  }
  t.tm_isdst = -1;
  time_t start = mktime(&t);
  const char *heading =
      period == 1 ? "common.activityFor.month" : "common.activityFor.year";
  if (period == 0) {
    tm current{};
    time_t now = time(nullptr);
    localtime_r(&now, &current);
    heading = t.tm_year == current.tm_year ? "common.activityFor.day"
                                           : "common.activityFor.dayYear";
  }
  periodLabel = dateTemplate(tr(heading), t);
  edges.clear();
  if (period ==
      0) { // elapsed hours naturally yield 23 or 25 bins on DST transitions
    tm end = t;
    end.tm_mday++;
    end.tm_isdst = -1;
    time_t finish = mktime(&end);
    for (time_t v = start; v < finish; v += 3600)
      edges.push_back(v);
    edges.push_back(finish);
  } else {
    int count = period == 2 ? 12 : 31;
    for (int i = 0; i <= count; ++i) {
      tm edge = t;
      if (period == 2)
        edge.tm_mon += i;
      else
        edge.tm_mday += i;
      edge.tm_isdst = -1;
      time_t v = mktime(&edge);
      if (period == 1 && i && edge.tm_mon != t.tm_mon) {
        edges.push_back(v);
        break;
      }
      edges.push_back(v);
    }
  }
  from = edges.front();
  to = edges.back();
}
void App::switchPeriod(int next) {
  if (next == period)
    return;
  tm value{}, current{};
  localtime_r(&date, &value);
  time_t now = time(nullptr);
  localtime_r(&now, &current);
  if (next == 0) {
    if (value.tm_year == current.tm_year &&
        (period == 2 || value.tm_mon == current.tm_mon)) {
      value.tm_mon = current.tm_mon;
      value.tm_mday = current.tm_mday;
    }
  } else {
    value.tm_mday = 1;
    if (next == 2)
      value.tm_mon = 0;
    else if (period == 2 && value.tm_year == current.tm_year)
      value.tm_mon = current.tm_mon;
  }
  value.tm_isdst = -1;
  date = mktime(&value);
  period = next;
  selection = scroll = 0;
  rebuild();
}
std::string App::statusText(const std::string &status) {
  if (status == "History is still loading." ||
      status == "Full history is still loading.")
    return tr("lean.waitLoading");
  if (status == "Invalid import.json. Existing history was not changed.")
    return tr("lean.invalidImport");
  if (status ==
      "Imported history is malformed; native history is still available.")
    return tr("lean.importError");
  if (status == "Place import.json in /switch/NX-Activity-Log first.")
    return tr("settings.importExport.noImportFile");
  if (status.find("PDM") != std::string::npos)
    return tr("lean.nativeError") + "\n" + status;
  if (status.rfind("Cannot ", 0) == 0 || status == "SD card write failed.")
    return tr("lean.storageError") + "\n" + status;
  return tr(status);
}
void App::shiftDate(int n) {
  tm t{};
  localtime_r(&date, &t);
  if (period == 0)
    t.tm_mday += n;
  if (period == 1) {
    t.tm_mday = 1;
    t.tm_mon += n;
  }
  if (period == 2) {
    t.tm_mon = 0;
    t.tm_mday = 1;
    t.tm_year += n;
  }
  t.tm_isdst = -1;
  date = mktime(&t);
  selection = 0;
  scroll = 0;
  rebuild();
}
void App::rebuild() {
  if (screen == Settings)
    settingsLayout();
  makePeriod();
  const bool extended = specialUser(uid()) || includesUserless();
  idx = data.snapshot(extended, uid() == AllUsers);
  activityPending = extended ? (!data.extendedReady(false, uid() == AllUsers) ||
                                !idx || !idx->aggregateEnabled)
                             : (!idx && !data.loaded);
  rows.clear();
  sessionRows.clear();
  total = 0;
  bars.clear();
  const bool augment = includesUserless();
  if (extended)
    data.requestAllUsers(uid() == AllUsers);
  // Never expose an ordinary-user preview before the selected augmented view
  // is ready. Default-off keeps the original publication/rendering path.
  if (activityLoading()) {
    dirty = true;
    return;
  }
  auto titles = data.titleList();
  std::map<U64, Stats> stats, extraStats;
  if (idx) {
    if (screen == Recent || screen == Details)
      stats = idx->queryRange(uid(), from, to);
    else
      for (auto &kv : idx->totals)
        if (kv.first.user == uid())
          stats[kv.first.title] = kv.second;
  }
  if (specialUser(uid()) && screen != Recent && screen != Details &&
      screen != Events)
    stats = data.allUsersTotals(uid());
  if (augment) {
    extraStats =
        (screen == Recent || screen == Details || screen == Events) && idx
            ? idx->queryRange(WithoutUser, from, to)
            : data.allUsersTotals(WithoutUser);
    for (auto &kv : extraStats)
      stats[kv.first].mergeDisjoint(kv.second);
  }
  for (auto &t : titles) {
    auto st = stats[t.id];
    if (screen == Hidden || screen == Adjust) {
      if (!st.seconds || (screen == Adjust && cfg.hidden.count(t.id)))
        continue;
      rows.push_back({t, st});
      continue;
    }
    if (cfg.hidden.count(t.id))
      continue;
    if (!st.launches && !((specialUser(uid()) || augment) && st.seconds) &&
        idx && (screen != All || cfg.adjustments.empty()))
      continue;
    if (screen == All) {
      if (!specialUser(uid())) {
        U64 extra = augment ? extraStats[t.id].seconds : 0;
        st.seconds = cfg.adjusted(st.seconds - extra, uid(), t.id) + extra;
        if (!st.launches && st.seconds && !extra) {
          st.launches = 1;
          st.first = st.last = time(nullptr);
        }
      }
    }
    if (!st.launches && !((specialUser(uid()) || augment) && st.seconds) && idx)
      continue;
    total += st.seconds;
    rows.push_back({t, st});
  }
  std::stable_sort(rows.begin(), rows.end(), [&](auto &a, auto &b) {
    int s = screen == Recent                         ? 2
            : (screen == Hidden || screen == Adjust) ? 0
                                                     : sort;
    const auto &x = a.second;
    const auto &y = b.second;
    switch (s) {
    case 0:
      return a.first.name < b.first.name;
    case 1:
      return x.seconds < y.seconds;
    case 2:
      return x.seconds > y.seconds;
    case 3:
      return x.launches < y.launches;
    case 4:
      return x.launches > y.launches;
    case 5:
      return x.first != 0 && (y.first == 0 || x.first < y.first);
    default:
      return x.last > y.last;
    }
  });
  if (idx && (screen == Recent || screen == Details || screen == Events)) {
    bars = idx->queryHistogram(uid(), screen == Recent ? 0 : activeTitle, edges,
                               screen == Recent ? &cfg.hidden : nullptr);
    if (augment) {
      auto extra =
          idx->queryHistogram(WithoutUser, screen == Recent ? 0 : activeTitle,
                              edges, screen == Recent ? &cfg.hidden : nullptr);
      for (size_t i = 0; i < bars.size() && i < extra.size(); ++i)
        bars[i] += extra[i];
    }
    if (screen == Details || screen == Events) {
      auto addSessions = [&](UserId source) {
        for (auto si : idx->sessionsFor(source, activeTitle)) {
          auto &s = idx->sessionAt(si);
          bool valid = s.start >= from && s.start < to;
          for (auto &p : s.spans)
            valid = valid || (p.end > from && p.start < to);
          if (valid)
            sessionRows.push_back(si);
        }
      };
      addSessions(uid());
      if (augment)
        addSessions(WithoutUser);
      std::sort(sessionRows.begin(), sessionRows.end(),
                [&](uint32_t a, uint32_t b) {
                  return idx->sessionAt(a).start > idx->sessionAt(b).start;
                });
      total = 0;
      for (auto v : bars)
        total += v;
    }
  }
  if (screen == Events)
    prepareEvents();
  selection = std::clamp(selection, 0, std::max(0, itemCount() - 1));
  scroll = std::clamp(scroll, 0, std::max(0, contentHeight() - 559));
  dirty = true;
}
void App::text(const std::string &s, int x, int y, int px, Rgba c, int max) {
  font.draw(*canvas, max ? font.fit(s, px, max) : s, x, y, px, c);
}
void App::center(const std::string &s, int x, int y, int px, Rgba c) {
  text(s, x - int(font.width(s, px) / 2), y, px, c);
}
void App::line(int x, int y, int w) {
  canvas->fillRect(x, y, w, 1, (x == 30 || x == 270) ? colors.fg : colors.line);
}
void App::focus(int x, int y, int w, int h) {
  canvas->focusRect(x, y, w, h, colors.focus, colors.highlight);
}
void App::image(const std::shared_ptr<Image> &im, int x, int y, int size) {
  if (im && im->size == size)
    canvas->drawThumbnail(x, y, size, 0, im->pixels.data());
  else if (im) {
    if (im->displaySize != size) {
      im->displayPixels =
          filterIcon(im->size, im->size, size, [&](int xx, int yy) {
            auto v = im->pixels[size_t(yy) * im->size + xx];
            return std::array<int, 3>{((v >> 11) & 31) * 255 / 31,
                                      ((v >> 5) & 63) * 255 / 63,
                                      (v & 31) * 255 / 31};
          });
      im->displaySize = size;
    }
    if (!im->displayPixels.empty())
      canvas->drawThumbnail(x, y, size, 0, im->displayPixels.data());
  } else {
    canvas->fillRect(x, y, size, size, colors.alt);
    canvas->fillRect(x + size / 4, y + size / 3, size / 2,
                     std::max(2, size / 24), colors.line);
    canvas->fillRect(x + size / 4, y + size / 2, size / 3,
                     std::max(2, size / 24), colors.line);
  }
}
void App::addHit(int x, int y, int w, int h, std::function<void()> f) {
  int top = std::max(y, 88), bottom = std::min(y + h, 647);
  if (bottom > top)
    hits.push_back({x, top, w, bottom - top, std::move(f)});
}
void App::drawHeader() {
  if (screen == Users && !viewChooserReturn) {
    text("NX Activity Log", 65, 55, 30, colors.text);
    return;
  }
  if (screen == Hidden || screen == Adjust) {
    text(tr(screen == Hidden ? "hideTitles.heading" : "adjustPlaytime.heading"),
         65, font.baselineAt(44, 28), 28, colors.text, 850);
    if (screen == Adjust && !data.users.empty()) {
      auto &u = data.users[user];
      userIcon(user, 1155, 14);
      text(u.name, 1135 - int(font.width(u.name, 20)), font.baselineAt(44, 20),
           20, colors.muted, 200);
    }
    return;
  }
  bool detail = screen == Details || screen == Events;
  auto u = data.users.empty() ? User{} : data.users[user];
  if (detail) {
    auto t = data.title(activeTitle);
    data.request(activeTitle);
    image(data.icon(activeTitle), 65, 14, 60);
    text(t.name, 145, font.baselineAt(44, 28), 28, colors.text, 800);
    userIcon(user, 1155, 14);
    auto name = viewName(user);
    if (includesUserless())
      name += " + " + tr("lean.withoutUser");
    text(name, 1135 - int(font.width(name, 20)), font.baselineAt(44, 20), 20,
         colors.muted, 200);
  } else {
    userIcon(user, 65, 14);
    auto heading = specialUser(uid())
                       ? viewName(user)
                       : subst(tr("common.heading"), "name", u.name);
    if (includesUserless())
      heading += " + " + tr("lean.withoutUser");
    text(heading, 150, font.baselineAt(44, 28), 28, colors.text, 650);
    auto summary =
        data.loaded && !activityLoading()
            ? tr("common.totalPlaytime.heading") + " " + duration(total)
            : tr("lean.loading");
    text(summary, 1215 - int(font.width(summary, 20)), font.baselineAt(44, 20),
         20, colors.muted);
  }
}
bool App::activityLoading() const {
  if (screen != Recent && screen != All && screen != Details)
    return false;
  // Worker completion alone must not reveal an empty/provisional pane between
  // the revision check and repaint. Rebuild publishes rows and readiness
  // together.
  return activityPending;
}
bool App::includesUserless() const {
  return cfg.includesUserless(uid()) && screen != Users && screen != Hidden &&
         screen != Adjust;
}
void App::userIcon(int index, int x, int y, int size) {
  if (index < 0 || index >= int(data.users.size()))
    return;
  auto &u = data.users[index];
  if (!specialUser(u.id)) {
    image(u.icon, x, y, size);
    return;
  }
  canvas->fillRect(x, y, size, size, colors.alt);
  center(u.id == WithoutUser ? "—" : "Σ", x + size / 2,
         font.baselineAt(y + size / 2, size * 2 / 5), size * 2 / 5,
         colors.accent);
}
Stats App::allTimeStats(U64 title) {
  Stats own{};
  if (idx) {
    auto it = idx->totals.find({uid(), title});
    if (it != idx->totals.end())
      own = it->second;
  }
  if (specialUser(uid())) {
    auto totals = data.allUsersTotals(uid());
    auto it = totals.find(title);
    return it == totals.end() ? own : it->second;
  }
  own.seconds = cfg.adjusted(own.seconds, uid(), title);
  // Adjustment-only fallback applies to this user's own data, never to
  // Userless.
  if (!own.launches && own.seconds) {
    own.launches = 1;
    own.first = own.last = time(nullptr);
  }
  if (includesUserless()) {
    auto extra = data.allUsersTotals(WithoutUser);
    auto it = extra.find(title);
    if (it != extra.end())
      own.mergeDisjoint(it->second);
  }
  return own;
}
std::string App::viewName(int index) {
  if (index < 0 || index >= int(data.users.size()))
    return "";
  auto id = data.users[index].id;
  if (id == WithoutUser)
    return tr("lean.withoutUser");
  if (id == AllUsers)
    return tr("lean.combinedActivity");
  return data.users[index].name;
}
void App::openViewChooser() {
  if (viewChooserReturn)
    return;
  viewChooserReturn = std::make_unique<ViewState>(ViewState{
      screen, selection, scroll, menu, headerPart, sidebar, activeTitle});
  pickerSelection =
      std::clamp(user, 0, std::max(0, int(data.users.size()) - 1));
  pickerScroll = 0;
  ensureUserPickerVisible();
  dirty = true;
}
void App::cancelViewChooser() {
  if (!viewChooserReturn)
    return;
  auto old = *viewChooserReturn;
  viewChooserReturn.reset();
  activeTitle = old.title;
  change(old.screen);
  selection = old.selection;
  scroll = old.scroll;
  menu = old.menu;
  headerPart = old.headerPart;
  sidebar = old.sidebar;
  rebuild();
}
void App::resetToInitialChooser() {
  viewChooserReturn.reset();
  backStack.clear();
  user = 0;
  menu = 0;
  activeTitle = 0;
  activeSession = 0;
  returnScreen = All;
  period = cfg.view;
  sort = cfg.sort;
  date = time(nullptr);
  toast.clear();
  heldButtons = repeatHeld = repeatAt = 0;
  repeating = repeatFast = false;
  change(Users);
  makePeriod();
}
void App::chooseView(int index) {
  if (index < 0 || index >= int(data.users.size()))
    return;
  user = index;
  if (specialUser(uid()) || cfg.includesUserless(uid()))
    data.requestAllUsers(uid() == AllUsers);
  if (viewChooserReturn) {
    cancelViewChooser();
    return;
  }
  change(cfg.screen ? All : Recent);
}
void App::drawMenu() {
  const char *keys[] = {"recentActivity", "allActivity", "settings"};
  int active = screen == Users    ? 3
               : screen == Recent ? 0
               : screen == All    ? 1
                                  : 2;
  for (int i = 0; i < 3; ++i) {
    int y = i == 2 ? 297 : 128 + i * 70;
    if (sidebar && i == menu)
      focus(80, y, 288, 70);
    if (i == active)
      canvas->fillRect(88, y + 9, 4, 52, colors.accent);
    text(tr(std::string("common.screen.") + keys[i]), 104,
         font.baselineAt(y + 35, 22), 22,
         i == active ? colors.accent : colors.text, 250);
    addHit(80, y, 288, 70, [this, i] {
      menu = i;
      change(i == 0 ? Recent : i == 1 ? All : Settings);
    });
  }
  canvas->fillRect(104, 526, 240, 1, colors.line);
  if (sidebar && menu == 3)
    focus(96, 546, 256, 48);
  text("↔", 112, font.baselineAt(572, 22), 22,
       sidebar && menu == 3 ? colors.accent : colors.text);
  text(tr("lean.switchView"), 150, font.baselineAt(572, 19), 19,
       sidebar && menu == 3 ? colors.accent : colors.text, 186);
  addHit(96, 548, 256, 48, [this] {
    menu = 3;
    openViewChooser();
  });
  line(80, 282, 288);
}
void App::drawGraph(int x, int y, int w) {
  center(periodLabel, x + w / 2, y + 60, 24, colors.text);
  center(tr(period == 0 ? "common.playtimeMinutes" : "common.playtimeHours",
            period == 0 ? "Playtime (in minutes)" : "Playtime (in hours)"),
         x + w / 2, y + 86, 16, colors.muted);
  const int arrowY = y + 40;
  if (!sidebar && selection == 0) {
    int bx = headerPart == 0 ? x : x + w - 80;
    focus(bx, arrowY - 3, 80, 50);
  }
  text("\uE0E4", x + 10, font.baselineAt(arrowY + 25, 20), 20, colors.muted);
  text("\uE149", x + 52, font.baselineAt(arrowY + 25, 26), 26, colors.text);
  text("\uE14A", x + w - 70, font.baselineAt(arrowY + 25, 26), 26, colors.text);
  text("\uE0E5", x + w - 27, font.baselineAt(arrowY + 25, 20), 20,
       colors.muted);
  addHit(x, arrowY, 80, 50, [this] {
    selection = 0;
    headerPart = 0;
    sidebar = false;
    shiftDate(-1);
  });
  addHit(x + w - 80, arrowY, 80, 50, [this] {
    selection = 0;
    headerPart = 1;
    sidebar = false;
    shiftDate(1);
  });
  if ((screen == Recent || screen == Details) && data.loaded && total == 0)
    return;
  U64 peak = 0;
  for (auto v : bars)
    peak = std::max(peak, v);
  auto scale =
      activityGraphScale(period, screen == Details, peak, cfg.monthMinimum);
  double unit = period == 0 ? 60. : 3600.;
  int widest = 0;
  for (int i = 1; i <= scale.steps; ++i)
    widest = std::max(
        widest, int(font.width(
                    std::to_string(int(scale.maximum * i / scale.steps)), 16)));
  int gx = x + widest + 10, gy = y + 110, gw = x + w - gx - 2;
  int graphHeight = screen == Details ? 350 : 300;
  int axisHeight = graphHeight - scale.labelPixels - 10, base = gy + axisHeight;
  double gap = double(axisHeight) / (scale.steps + .5),
         plotHeight = gap * scale.steps;
  for (int i = 1; i <= scale.steps; ++i) {
    int yy = base - int(gap * i) + 1;
    auto label = std::to_string(int(scale.maximum * i / scale.steps));
    line(gx + 2, yy, gw);
    text(label, gx - 10 - int(font.width(label, 16)), font.baselineAt(yy, 16),
         16, colors.text);
  }
  canvas->fillRect(gx, gy, 2, axisHeight + 10, colors.line);
  canvas->fillRect(gx + 2, base, gw, 2, colors.line);
  if (bars.empty())
    return;
  float step = float(gw) / bars.size();
  for (size_t i = 0; i < bars.size(); ++i) {
    double value = bars[i] / unit;
    int bh = int(plotHeight * std::min(value, scale.maximum) / scale.maximum);
    int bx = gx + 2 + int(step * i + step * .25f),
        bw = std::max(2, int(step * .5f));
    canvas->fillRect(bx, base - bh, bw, bh, colors.accent);
    canvas->fillRect(gx + 2 + int(step * (i + 1)), base, 1, 5, colors.line);
    if (bars[i] && cfg.graph)
      center(activityGraphValue(value, scale), bx + bw / 2, base - bh - 5,
             scale.labelPixels, colors.accent);
    int stride = period == 0 ? (cfg.h24 ? 2 : 3) : period == 1 ? 3 : 1;
    if (i % stride == 0) {
      std::string label;
      if (period == 2) {
        time_t t = edges[i];
        tm v{};
        localtime_r(&t, &v);
        label = tr(std::string("common.month.short.") + monthKeys[v.tm_mon]);
      } else if (period == 0) {
        time_t t = edges[i];
        tm v{};
        localtime_r(&t, &v);
        int hour = v.tm_hour;
        if (cfg.h24)
          label = std::to_string(hour);
        else {
          label = subst(tr("common.12H"), "h",
                        std::to_string(hour % 12 ? hour % 12 : 12));
          label = subst(label, "s", tr(hour < 12 ? "common.am" : "common.pm"));
        }
      } else {
        int day = i + 1;
        const char *suffix = day % 100 >= 11 && day % 100 <= 13 ? "th"
                             : day % 10 == 1                    ? "st"
                             : day % 10 == 2                    ? "nd"
                             : day % 10 == 3                    ? "rd"
                                                                : "th";
        label = std::to_string(day) +
                tr(std::string("common.dateSuffix.") + suffix);
      }
      center(
          label, bx + bw / 2,
          font.baselineAt(base + 10 + scale.labelPixels / 2, scale.labelPixels),
          scale.labelPixels, colors.text);
    }
  }
}

int App::itemCount() const {
  switch (screen) {
  case Users:
    return data.users.size();
  case Recent:
    return data.loaded && total == 0 ? 1 : rows.size() + 1;
  case All:
  case Hidden:
  case Adjust:
    return rows.size();
  case Details:
    return data.loaded && total == 0 ? 1 : sessionRows.size() + 2;
  case Events:
    return eventLines.size();
  case Settings:
    return 17;
  case Custom:
    return 12;
  }
  return 0;
}
int App::itemHeight(int n) const {
  if ((screen == Recent || screen == Details) && n == 0)
    return 50;
  if (screen == Details && n == 1)
    return 30;
  if (screen == Events)
    return n >= 0 && n < int(eventLines.size()) ? eventLines[n].height : 0;
  if (screen == Settings)
    return n == 16 && settingsHints.size() > 16
               ? 106 + int(settingsHints[16].size()) * 20
               : 70;
  if (screen == Custom)
    return 70;
  if (screen == Hidden)
    return 80;
  if (screen == Adjust)
    return 105;
  return screen == Users ? 96 : screen == Details ? 85 : 120;
}
int App::itemTop(int n) const {
  if (screen == Settings && n < int(settingsTops.size()))
    return settingsTops[n];
  if (screen == Recent)
    return n ? 490 + (n - 1) * 120 : 40;
  if (screen == Details)
    return n == 0 ? 40 : n == 1 ? 530 : 560 + (n - 2) * 85;
  if (screen == Events)
    return n >= 0 && n < int(eventLines.size()) ? eventLines[n].top : 0;
  if (screen == Hidden || screen == Adjust)
    return toolsTopPadding + n * itemHeight(n);
  if (screen == All)
    return 64 + n * 120;
  if (screen == Users)
    return (viewChooserReturn ? 108 : 172) + n * 96 +
           (n >= 0 && n < int(data.users.size()) &&
                    specialUser(data.users[n].id)
                ? 24
                : 0);
  return 40 + n * itemHeight(n);
}
int App::contentHeight() const {
  if (screen == Settings)
    return settingsEnd + 40;
  int n = itemCount();
  return n ? itemTop(n - 1) + itemHeight(n - 1) : 0;
}
void App::ensureVisible() {
  if (sidebar)
    return;
  // The first control includes the screen's leading heading/padding in its
  // viewport. Merely revealing its focus rectangle leaves those 40/64/90 pixels
  // clipped on return.
  if (selection == 0) {
    scroll = 0;
    dirty = true;
    return;
  }
  if (screen == Users) {
    int y = 88 + itemTop(selection);
    int top = viewChooserReturn ? 220 : 284;
    if (y - scroll < top)
      scroll = std::max(0, y - top);
    if (y + 88 - scroll > 639)
      scroll = y + 88 - 639;
    scroll = std::clamp(scroll, 0, std::max(0, contentHeight() - 559));
    dirty = true;
    return;
  }
  int viewport = screen == Events ? 429 : 535;
  int top = itemTop(selection), bottom = top + itemHeight(selection);
  constexpr int padding =
      40; // Shared leading inset for every scrollable list screen.
  if (top < scroll + padding)
    scroll = std::max(0, top - padding);
  if (bottom > scroll + viewport)
    scroll = bottom - viewport;
  scroll = std::clamp(scroll, 0, std::max(0, contentHeight() - viewport));
  dirty = true;
}
void App::drawRows() {
  bool recent = screen == Recent;
  int offset = recent ? 1 : 0;
  canvas->setClip(420, 88, 810, 559);
  if (recent && scroll < 490) {
    drawGraph(470, 88 - scroll, 710);
    if (data.loaded && total == 0) {
      center(tr("common.noActivity"), 825, font.baselineAt(350, 20), 20,
             colors.muted);
      canvas->resetClip();
      return;
    }
    text(tr("recentActivity.titleHeading", "Titles Played"), 488,
         88 + 460 - scroll, 22, colors.text);
    canvas->fillRect(470, 88 + 437 - scroll, 4, 30, colors.muted);
  }
  if (!recent) {
    auto title = screen == Hidden ? tr("settings.other.hide")
                 : screen == Adjust
                     ? tr("settings.other.adjust")
                     : tr(std::string("allActivity.sort.") + sortKeys[sort]);
    center(title, 825, 128 - scroll, 18, colors.muted);
  }
  int base = recent ? 88 : 152;
  int listScroll = scroll;
  for (int i = std::max(0, (scroll - (recent ? 490 : 64)) / 120);
       i < int(rows.size()); ++i) {
    int y = base + (recent ? 490 : 0) + i * 120 - listScroll;
    if (y > 647)
      break;
    if (y + 120 < 88)
      continue;
    auto &t = rows[i].first;
    auto &s = rows[i].second;
    int si = i + offset;
    if (!sidebar && selection == si)
      focus(470, y, 710, 120);
    line(470, y, 710);
    data.request(t.id);
    image(data.icon(t.id), 480, y + 10, 100);
    text(t.name, 600, font.baselineAt(y + 30, 22), 22, colors.text, 515);
    if (screen == Hidden) {
      text(cfg.hidden.count(t.id) ? "☑ " + tr("lean.hidden")
                                  : "☐ " + tr("lean.visible"),
           600, y + 76, 22, colors.accent);
    } else if (screen == Adjust) {
      text(duration(cfg.adjusted(s.seconds, uid(), t.id)), 600, y + 70, 20,
           colors.accent);
      auto it = cfg.adjustments.find({uid(), t.id});
      text(subst(tr("lean.adjustmentValue"), "value",
                 std::to_string(it == cfg.adjustments.end() ? 0 : it->second)),
           600, y + 102, 18, colors.muted);
    } else if (!data.loaded) {
      text(tr("lean.loading"), 600, y + 68, 20, colors.muted);
    } else {
      text(duration(s.seconds, "common.playedFor"), 600,
           font.baselineAt(y + 63, 18), 18, colors.accent, 550);
      if (!recent)
        text(lastPlayed(s.last), 600, font.baselineAt(y + 94, 18), 18,
             colors.muted, 400);
      std::string launches =
          subst(tr(s.launches == 1 ? "common.timesPlayed.once"
                                   : "common.timesPlayed.multiple"),
                "t", std::to_string(s.launches));
      text(launches, recent ? 600 : 1165 - int(font.width(launches, 16)),
           font.baselineAt(y + 94, 16), 16, colors.muted);
      if (!recent && sort != 0) {
        auto rank = "#" + std::to_string(i + 1);
        text(rank, 1165 - int(font.width(rank, 18)),
             font.baselineAt(y + 27, 18), 18, colors.muted);
      }
    }
    addHit(470, y, 710, 120, [this, si] {
      selection = si;
      sidebar = false;
      activate();
    });
  }
  if (rows.empty() && data.loaded)
    center(tr("common.noActivity", "No activity found"), 825,
           recent ? 620 : 340, 20, colors.muted);
  canvas->resetClip();
}
void App::prepareEvents() {
  eventLines.clear();
  if (!idx || !idx->hasSession(activeSession))
    return;
  const auto &origin = idx->sourceForSession(activeSession);
  auto visible = visibleSessionEvents(origin, idx->sessionAt(activeSession));
  tm previous{};
  bool haveDate = false;
  time_t now = time(nullptr);
  tm current{};
  localtime_r(&now, &current);
  int top = 40;
  const char *keys[] = {"appLaunched", "appClosed", "appResumed",
                        "appSuspended"};
  for (const auto &row : visible) {
    const auto &e = origin.events[row.index];
    time_t clock = e.clock;
    tm date{};
    localtime_r(&clock, &date);
    if (!haveDate || date.tm_year != previous.tm_year ||
        date.tm_yday != previous.tm_yday) {
      eventLines.push_back({dateTemplate(tr(date.tm_year == current.tm_year
                                                ? "common.dateFormat"
                                                : "common.dateFormatYear"),
                                         date),
                            "", top, 42, true});
      top += 42;
      previous = date;
      haveDate = true;
    }
    char buf[24];
    strftime(buf, sizeof buf, cfg.h24 ? "%H:%M" : "%I:%M", &date);
    std::string label = buf;
    if (!cfg.h24) {
      if (label[0] == '0')
        label.erase(0, 1);
      label += tr(date.tm_hour < 12 ? "common.am" : "common.pm");
    }
    label += " - " + tr(std::string("details.break.") + keys[e.kind]);
    eventLines.push_back(
        {label, row.hasDuration ? "(" + duration(row.seconds) + ")" : "", top,
         27, false});
    top += 27;
  }
}
void App::drawEvents() {
  // Repaint the parent at its saved position, then shade it like the original
  // overlay.
  int savedScroll = scroll, savedSelection = selection;
  screen = Details;
  if (!backStack.empty()) {
    scroll = backStack.back().scroll;
    selection = backStack.back().selection;
  }
  drawDetails();
  screen = Events;
  scroll = savedScroll;
  selection = savedSelection;
  hits.clear();
  canvas->fillRect(0, 0, 1280, 720, rgba(0, 0, 0, 160));
  canvas->fillRect(240, 0, 800, 720, colors.bg);
  text(tr("details.break.heading"), 290, font.baselineAt(45, 28), 28,
       colors.text, 700);
  line(270, 87, 740);
  canvas->setClip(280, 88, 710, 449);
  for (const auto &row : eventLines) {
    int y = 88 + row.top - scroll;
    if (y + row.height < 88 || y >= 537)
      continue;
    int middle = y + (row.date ? 21 : 11);
    text(row.label, 290, font.baselineAt(middle, 18), 18,
         row.date ? colors.text : colors.muted, 690);
    if (!row.burst.empty()) {
      int x = 300 + int(font.width(row.label, 18));
      text(row.burst, x, font.baselineAt(middle, 16), 16, colors.accent,
           std::max(1, 990 - x));
    }
  }
  canvas->resetClip();
  if (contentHeight() > 429) {
    int track = 409, maximum = contentHeight() - 429;
    int h = std::max(20, track * 429 / contentHeight());
    canvas->fillRect(1008,
                     108 + (track - h) * std::min(scroll, maximum) / maximum, 2,
                     h, colors.muted);
  }
  line(270, 537, 740);
  center(tr("details.break.playtime"), 440, font.baselineAt(567, 20), 20,
         colors.text);
  center(tr("details.break.length"), 840, font.baselineAt(567, 20), 20,
         colors.text);
  if (idx && idx->hasSession(activeSession)) {
    const auto &s = idx->sessionAt(activeSession);
    center(duration(s.seconds), 440, font.baselineAt(597, 18), 18,
           colors.accent);
    center(duration(s.end >= s.start ? s.end - s.start : 0), 840,
           font.baselineAt(597, 18), 18, colors.accent);
  }
  line(270, 647, 740);
  std::string close = tr("common.close");
  int w = int(font.width(close, 22));
  text("\uE0E1", 960 - w - 38, font.baselineAt(683, 25), 25, colors.text);
  text(close, 960 - w, font.baselineAt(683, 22), 22, colors.text);
  hits.push_back({285, 647, 710, 73, [this] { input(HidNpadButton_B); }});
}
void App::drawDetails() {
  canvas->fillRect(890, 88, 360, 559, colors.alt);
  Stats all = allTimeStats(activeTitle);
  center(tr("details.allTime"), 1070, font.baselineAt(133, 24), 24,
         colors.text);
  std::vector<std::pair<std::string, std::string>> info = {
      {tr("details.playtime"), duration(all.seconds)},
      {tr("details.avgPlaytime"),
       duration(all.launches ? all.seconds / all.launches : 0)},
      {tr("details.timesPlayed.heading"),
       subst(tr(all.launches == 1 ? "details.timesPlayed.once"
                                  : "details.timesPlayed.multiple"),
             "t", std::to_string(all.launches))},
      {tr("details.firstPlayed"), dateString(all.first)},
      {tr("details.lastPlayed"), dateString(all.last)}};
  for (int i = 0; i < 5; ++i) {
    center(info[i].first, 1070, font.baselineAt(203 + i * 90, 22), 22,
           colors.text);
    center(info[i].second, 1070, font.baselineAt(231 + i * 90, 20), 20,
           colors.accent);
  }
  canvas->setClip(40, 88, 835, 559);
  if (scroll < 560) {
    drawGraph(90, 88 - scroll, 740);
    if (data.loaded && total == 0) {
      center((specialUser(uid()) || includesUserless())
                 ? tr("lean.noDatedActivity")
                 : tr("common.noActivity"),
             460, font.baselineAt(350, 20), 20, colors.muted);
      if (specialUser(uid()) || includesUserless())
        center(tr("lean.osSessionsUnavailable"), 460, font.baselineAt(385, 18),
               18, colors.muted);
      canvas->resetClip();
      return;
    }
    center(tr("common.totalPlaytime.heading") + " " + duration(total), 460,
           88 + 508 - scroll, 21, colors.accent);
    text(tr("details.playSessions"), 108,
         font.baselineAt(88 + 545 - scroll, 22), 22, colors.text);
    canvas->fillRect(90, 88 + 530 - scroll, 4, 30, colors.muted);
    int helpY = 88 + 530 - scroll;
    if (!sidebar && selection == 1)
      focus(791, helpY - 8, 48, 46);
    center("?", 815, font.baselineAt(helpY + 15, 24), 24, colors.muted);
    addHit(791, helpY - 8, 48, 46, [this] {
      selection = 1;
      sessionHelp();
    });
  }
  for (int i = std::max(0, (scroll - 560) / 85); i < int(sessionRows.size());
       ++i) {
    int y = 88 + 560 + i * 85 - scroll;
    if (y > 647)
      break;
    if (y + 85 < 88)
      continue;
    auto &s = idx->sessionAt(sessionRows[i]);
    if (selection == i + 2)
      focus(90, y, 740, 85);
    line(90, y, 740);
    time_t startTime = s.start, endTime = s.end;
    tm start{}, end{};
    localtime_r(&startTime, &start);
    localtime_r(&endTime, &end);
    auto clock = [&](const tm &t) {
      char b[32];
      strftime(b, sizeof b, cfg.h24 ? "%H:%M" : "%I:%M", &t);
      std::string out = b;
      if (!cfg.h24) {
        if (out[0] == '0')
          out.erase(0, 1);
        out += tr(t.tm_hour < 12 ? "common.am" : "common.pm");
      }
      return out;
    };
    std::string first =
        period ? dateTemplate(tr("common.dateFormat"), start) + " " : "";
    std::string last = (period && start.tm_yday != end.tm_yday)
                           ? dateTemplate(tr("common.dateFormat"), end) + " "
                           : "";
    first += clock(start);
    last += clock(end);
    text(first + " - " + last + (s.start < from || s.end > to ? "*" : ""), 106,
         font.baselineAt(y + 27, 20), 20, colors.text, 708);
    U64 secs = 0;
    for (auto &p : s.spans)
      secs += Index::overlap(p, from, to);
    text(duration(secs), 106, font.baselineAt(y + 62, 20), 20, colors.accent,
         560);
    double percent = total ? 100. * secs / total : 0.;
    char percentage[32];
    snprintf(percentage, sizeof percentage, "%.2f%%", percent);
    std::string label = percent < .01 ? "< 0.01%" : percentage;
    text(label, 814 - int(font.width(label, 20)), font.baselineAt(y + 62, 20),
         20, colors.muted);
    addHit(90, y, 740, 85, [this, i] {
      selection = i + 2;
      activate();
    });
  }
  canvas->resetClip();
}
void App::drawOption(int n, const std::string &name, const std::string &value,
                     const std::string &hint) {
  int y = 88 + itemTop(n) - scroll;
  const auto comments =
      screen == Settings ? settingsHints[n] : font.wrap(hint, 16, 674);
  int fullHeight = 70 + (comments.empty() ? 0 : 36 + int(comments.size()) * 20);
  if (y + fullHeight < 88 || y > 647)
    return;
  bool enabled = selectable(n);
  if (!sidebar && selection == n && enabled)
    focus(470, y, 710, 70);
  line(470, y + 70, 710);
  int valueWidth =
      value.empty() ? 0 : std::min(360, int(font.width(value, 22)));
  text(name, 486, font.baselineAt(y + 35, 22), 22,
       enabled ? colors.text : colors.muted,
       660 - valueWidth - (valueWidth ? 25 : 0));
  if (!value.empty())
    text(font.fit(value, 22, 360), 1164 - valueWidth,
         font.baselineAt(y + 35, 22), 22,
         enabled ? colors.accent : colors.muted);
  for (size_t i = 0; i < comments.size(); ++i)
    text(comments[i], 488, font.baselineAt(y + 98 + int(i) * 20, 16), 16,
         colors.muted, 674);
  if (enabled)
    addHit(470, y, 710, 70, [this, n] {
      selection = n;
      sidebar = false;
      activate();
    });
}
void App::settingsLayout() {
  settingsTops.clear();
  settingsHints.clear();
  settingsSections.clear();
  int y = 40;
  auto section = [&](const char *key) {
    settingsSections.push_back({y, tr(key)});
    y += 50;
  };
  section("settings.appearance.heading");
  const char *hints[] = {"",
                         "settings.appearance.themeHint",
                         "",
                         "",
                         "",
                         "",
                         "settings.launch.screenHint",
                         "settings.launch.sortHint",
                         "settings.launch.viewHint",
                         "settings.importExport.exportHint",
                         "settings.importExport.importHint",
                         "settings.importExport.deleteImportHint",
                         "settings.other.adjustHint",
                         "settings.other.hideHint",
                         "settings.other.replaceHint",
                         "",
                         "",
                         "",
                         ""};
  for (int i = 0; i < 17; ++i) {
    if (i == 3)
      y += 30;
    if (i == 6 || i == 9 || i == 12) {
      y += 30;
      section(i == 6   ? "settings.launch.heading"
              : i == 9 ? "settings.importExport.heading"
                       : "settings.other.heading");
    }
    settingsTops.push_back(y);
    auto lines = *hints[i] ? font.wrap(tr(hints[i]), 16, 674)
                           : std::vector<std::string>{};
    if (i == 14)
      lines = font.wrap(
          tr("settings.other.replaceHint") +
              " NRO: sdmc:/switch/NX-Activity-Log/NX-Activity-Log.nro",
          16, 674);
    if (i == 15)
      lines = font.wrap(tr("lean.includeUserlessHint"), 16, 674);
    if (i == 16)
      lines = font.wrap("NX Activity Log Lean 1.1.0", 16, 674);
    settingsHints.push_back(lines);
    y += 70 + (lines.empty() ? 0 : 36 + int(lines.size()) * 20);
  }
  settingsEnd = y;
}
void App::drawSettings() {
  canvas->setClip(420, 88, 810, 559);
  for (const auto &heading : settingsSections) {
    int y = 88 + heading.first - scroll;
    canvas->fillRect(470, y, 5, 30, colors.muted);
    text(heading.second, 488, font.baselineAt(y + 15, 20), 20, colors.text,
         680);
  }
  auto yes = [&](bool b) {
    return tr(b ? "common.yes" : "common.no", b ? "Yes" : "No");
  };
  auto themeName = tr(cfg.theme == 0   ? "settings.appearance.theme.auto"
                      : cfg.theme == 1 ? "settings.appearance.theme.light"
                      : cfg.theme == 2 ? "settings.appearance.theme.dark"
                                       : "settings.appearance.theme.custom");
  drawOption(0, tr("settings.appearance.language"),
             languageNames[cfg.language]);
  drawOption(1, tr("settings.appearance.theme.heading"), themeName,
             tr("settings.appearance.themeHint"));
  drawOption(2, tr("settings.appearance.themeEdit"), "",
             tr("customTheme.heading", "Colours and background image"));
  drawOption(3, tr("settings.appearance.graph"), yes(cfg.graph));
  drawOption(4, tr("settings.appearance.24H"), yes(cfg.h24));
  drawOption(5, tr("lean.monthMinimum"),
             std::to_string(cfg.monthMinimum) + " h");
  drawOption(6, tr("settings.launch.screen"),
             tr(cfg.screen ? "common.screen.allActivity"
                           : "common.screen.recentActivity"));
  drawOption(7, tr("settings.launch.sort"),
             tr(std::string("common.sort.") + sortKeys[cfg.sort]));
  drawOption(8, tr("settings.launch.view"),
             tr(cfg.view == 2   ? "common.view.year"
                : cfg.view == 1 ? "common.view.month"
                                : "common.view.day"));
  drawOption(9, tr("settings.importExport.export"), "",
             tr("settings.importExport.exportHint"));
  drawOption(10, tr("settings.importExport.import"), "",
             tr("settings.importExport.importHint"));
  drawOption(11, tr("settings.importExport.deleteImport"), "");
  drawOption(12, tr("settings.other.adjust"), "",
             tr("settings.other.adjustHint"));
  drawOption(13, tr("settings.other.hide"), "", tr("settings.other.hideHint"));
  drawOption(14, tr("settings.other.replace"),
             exists("sdmc:/atmosphere/contents/0100000000001013/exefs.nsp")
                 ? tr("common.enabled")
                 : tr("common.disabled"));
  drawOption(15, tr("lean.includeUserless"),
             specialUser(uid()) ? "—" : yes(cfg.includesUserless(uid())),
             tr("lean.includeUserlessHint"));
  drawOption(16, tr("common.buttonHint.exit"), "");
  canvas->resetClip();
}
int App::userPickerOffset(int index) const {
  bool separate = false;
  for (int i = 0; i <= index && i < int(data.users.size()); ++i)
    if (specialUser(data.users[i].id) && i > 0 &&
        !specialUser(data.users[i - 1].id))
      separate = true;
  return index * 160 + (separate ? 36 : 0);
}
void App::ensureUserPickerVisible() {
  constexpr int viewport = 1136;
  int count = data.users.size();
  if (!count) {
    pickerScroll = 0;
    return;
  }
  int left = userPickerOffset(pickerSelection), right = left + 144;
  if (left < pickerScroll)
    pickerScroll = left;
  if (right > pickerScroll + viewport)
    pickerScroll = right - viewport;
  pickerScroll =
      std::clamp(pickerScroll, 0,
                 std::max(0, userPickerOffset(count - 1) + 144 - viewport));
  dirty = true;
}
void App::drawUserPicker() {
  constexpr int top = 320, viewport = 1136;
  canvas->fillRect(0, 0, 1280, 720, rgba(0, 0, 0, 160));
  canvas->fillRect(0, top, 1280, 720 - top, colors.alt);
  text(tr("lean.switchView"), 72, font.baselineAt(top + 40, 24), 24,
       colors.text, viewport);
  line(30, top + 72, 1220);
  int count = data.users.size();
  int full = count ? userPickerOffset(count - 1) + 144 : 0;
  int origin = 72 + std::max(0, (viewport - full) / 2);
  canvas->setClip(68, 410, viewport + 8, 210);
  for (int i = 0; i < count; ++i) {
    int x = origin + userPickerOffset(i) - pickerScroll;
    if (x + 144 < 72 || x > 1208)
      continue;
    if (i == pickerSelection)
      focus(x, 416, 144, 174);
    if (specialUser(data.users[i].id) && i > 0 &&
        !specialUser(data.users[i - 1].id))
      canvas->fillRect(x - 26, 438, 1, 126, colors.line);
    userIcon(i, x + 24, 430, 96);
    auto name = font.wrap(viewName(i), 18, 116);
    for (int n = 0; n < std::min(2, int(name.size())); ++n)
      center(font.fit(name[n], 18, 116), x + 72,
             font.baselineAt(550 + n * 24, 18), 18, colors.text);
    if (i == user)
      canvas->fillCircle(x + 72, 603, 3, colors.accent);
    int left = std::max(72, x), right = std::min(1208, x + 144);
    if (right > left)
      hits.push_back(
          {left, 416, right - left, 174, [this, i] { chooseView(i); }});
  }
  canvas->resetClip();
  if (full > viewport) {
    int width = std::max(24, viewport * viewport / full);
    canvas->fillRect(72 + (viewport - width) * pickerScroll / (full - viewport),
                     625, width, 2, colors.muted);
  }
  if (!count)
    center(tr("lean.noUsers"), 640, 510, 24, colors.muted);
  line(30, 647, 1220);
  pickerFooter(false);
}
void App::userPickerInput(U64 d) {
  if (d & HidNpadButton_B) {
    cancelViewChooser();
    return;
  }
  if (d & HidNpadButton_Left)
    pickerSelection = std::max(0, pickerSelection - 1);
  if (d & HidNpadButton_Right)
    pickerSelection =
        std::min(std::max(0, int(data.users.size()) - 1), pickerSelection + 1);
  ensureUserPickerVisible();
  if (d & HidNpadButton_A)
    chooseView(pickerSelection);
}
void App::drawUsers() {
  center("NX Activity Log", 640, 160, 34, colors.text);
  center(tr("lean.switchView"), 640, 215, 24, colors.muted);
  canvas->setClip(395, 244, 490, 396);
  for (int i = 0; i < int(data.users.size()); ++i) {
    int y = 88 + itemTop(i) - scroll;
    if (specialUser(data.users[i].id) &&
        (i == 0 || !specialUser(data.users[i - 1].id)))
      canvas->fillRect(420, y - 18, 440, 1, colors.line);
    if (y + 90 < 230 || y > 640)
      continue;
    if (selection == i)
      focus(400, y, 480, 88);
    userIcon(i, 420, y + 14);
    if (viewChooserReturn && i == user)
      canvas->fillRect(406, y + 22, 4, 44, colors.accent);
    text(viewName(i), 510, font.baselineAt(y + 44, 26), 26, colors.text, 330);
    int top = std::max(244, y), bottom = std::min(640, y + 88);
    if (bottom <= top)
      continue;
    hits.push_back({400, top, 480, bottom - top, [this, i] { chooseView(i); }});
  }
  canvas->resetClip();
  if (data.users.empty())
    center(tr("lean.noUsers"), 640, 350, 24, colors.muted);
}
int App::modalBodyCapacity() const {
  if (!modal || modal->body.empty())
    return 0;
  int visible = std::min(2, int(modal->options.size()));
  return std::max(1, (534 - 224 - visible * 62 - 16) / 32);
}
void App::drawModal() {
  if (!modal)
    return;
  // Choices, confirmations and follow-up results use one typography/geometry
  // path.
  constexpr int width = 625, x = (1280 - width) / 2, rowHeight = 62,
                fontSize = 23;
  auto body = font.wrap(modal->body, fontSize, width);
  int count = modal->options.size(),
      visible = std::min(body.empty() ? 5 : 2, count);
  int bodyLines = std::min(modalBodyCapacity(), int(body.size()));
  modal->bodyOffset = std::clamp(modal->bodyOffset, 0,
                                 std::max(0, int(body.size()) - bodyLines));
  int bodyHeight = bodyLines ? bodyLines * 32 + 16 : 0;
  int height = 224 + visible * rowHeight + bodyHeight, top = 720 - height;
  canvas->fillRect(0, 0, 1280, 720, rgba(0, 0, 0, 160));
  canvas->fillRect(0, top, 1280, height, colors.alt);
  text(modal->title, 72, font.baselineAt(top + 40, fontSize), fontSize,
       colors.text, 1136);
  line(30, top + 72, 1220);
  for (int i = 0; i < bodyLines; ++i)
    center(body[modal->bodyOffset + i], 640,
           font.baselineAt(top + 128 + i * 32, fontSize), fontSize,
           colors.text);
  const int listTop = top + 112 + bodyHeight, listHeight = visible * rowHeight;
  const bool scrolling = count > visible;
  // Four full choices plus clipped half-row previews in a five-row viewport.
  // Half a blank row at the true ends keeps the first/last choice fully
  // visible.
  const int fullRows = std::max(1, visible - 1);
  const int maximum = scrolling ? (count - fullRows) * rowHeight : 0;
  const int offset =
      scrolling ? std::clamp((modal->selected - fullRows / 2) * rowHeight, 0,
                             maximum) -
                      rowHeight / 2
                : 0;
  canvas->setClip(x - 5, listTop, width + 10, listHeight);
  int first = std::max(0, offset / rowHeight);
  for (int i = first; i < count; ++i) {
    int y = listTop + i * rowHeight - offset;
    if (y >= listTop + listHeight)
      break;
    if (i == modal->selected)
      focus(x, y, width, rowHeight);
    line(x, y, width);
    line(x, y + rowHeight, width);
    if (body.empty())
      text(modal->options[i], x + 16,
           font.baselineAt(y + rowHeight / 2, fontSize), fontSize,
           i == modal->current ? colors.accent : colors.text, width - 80);
    else
      center(modal->options[i], 640,
             font.baselineAt(y + rowHeight / 2, fontSize), fontSize,
             colors.text);
    if (i == modal->current) {
      int cx = x + width - 29, cy = y + rowHeight / 2;
      canvas->fillCircle(cx, cy, 13, colors.accent);
      canvas->thickLine(cx - 6, cy, cx - 1, cy + 5, 2.5, colors.alt);
      canvas->thickLine(cx - 1, cy + 5, cx + 7, cy - 5, 2.5, colors.alt);
    }
    const int hitTop = std::max(y, listTop);
    const int hitBottom = std::min(y + rowHeight, listTop + listHeight);
    if (hitBottom > hitTop)
      hits.push_back({x, hitTop, width, hitBottom - hitTop, [this, i] {
                        modal->selected = i;
                        input(HidNpadButton_A);
                      }});
  }
  canvas->resetClip();
  if (scrolling) {
    int track = listHeight, h = std::max(20, track * fullRows / count);
    canvas->fillRect(999,
                     listTop + (track - h) * (offset + rowHeight / 2) /
                                   std::max(1, maximum),
                     2, h, colors.muted);
  }
  if (int(body.size()) > bodyLines) {
    int track = bodyLines * 32,
        h = std::max(20, track * bodyLines / int(body.size()));
    canvas->fillRect(999,
                     top + 112 +
                         (track - h) * modal->bodyOffset /
                             std::max(1, int(body.size()) - bodyLines),
                     2, h, colors.muted);
    text("↑ / ↓  " + tr("lean.scroll"), 72, font.baselineAt(683, 18), 18,
         colors.muted, 400);
  }
  line(30, 647, 1220);
  pickerFooter(false);
}
void App::footer() {
  line(30, 647, 1220);
  std::vector<std::pair<std::string, std::string>> buttons = {
      {"\uE0E0", tr("common.buttonHint.ok")},
      {"\uE0E1", tr("common.buttonHint.back")}};
  if ((screen == Users && !viewChooserReturn) ||
      (userPage && (screen == Users || screen == Recent || screen == All ||
                    screen == Settings)))
    buttons[1].second = tr("common.buttonHint.exit");
  if (screen == Custom)
    buttons.push_back({"\uE0E2", tr("customTheme.apply")});
  if (screen == All) {
    buttons.push_back({"\uE0E2", tr("common.buttonHint.sort")});
  }
  if (screen == Recent || screen == Details) {
    buttons.push_back({"\uE0E2", tr("common.buttonHint.date")});
    buttons.push_back({"\uE0E3", tr("common.buttonHint.view")});
  }
  if (screen == Hidden || screen == Adjust)
    buttons.push_back({"\uE0E2", tr("adjustPlaytime.save", "Save")});
  int right = 1235;
  for (auto &b : buttons) {
    int iconWidth = font.width(b.first, 25),
        labelWidth = font.width(b.second, 22),
        width = 40 + iconWidth + 13 + labelWidth;
    int left = right - width;
    text(b.first, left + 20, font.baselineAt(683, 25), 25, colors.text);
    text(b.second, left + 20 + iconWidth + 13, font.baselineAt(683, 22), 22,
         colors.text);
    hits.push_back({left, 647, width, 73, [this, b] {
                      input(b.first == "\uE0E0"   ? HidNpadButton_A
                            : b.first == "\uE0E1" ? HidNpadButton_B
                            : b.first == "\uE0E2" ? HidNpadButton_X
                                                  : HidNpadButton_Y);
                    }});
    right = left;
  }
}
void App::draw() {
  Palette originalColors = colors;
  hits.clear();
  canvas->resetClip();
  canvas->clear(colors.bg);
  if (cfg.theme == 3 && cfg.background) {
    backgroundLoad();
    if (!background.empty())
      for (int y = 0; y < 720; ++y)
        for (int x = 0; x < 1280; ++x) {
          auto v = background[y * 1280 + x];
          canvas->blendPixel(x, y,
                             rgba(((v >> 11) & 31) * 255 / 31,
                                  ((v >> 5) & 63) * 255 / 63,
                                  (v & 31) * 255 / 31),
                             255);
        }
  }
  if ((screen == Recent || screen == All || screen == Settings ||
       screen == Custom || (screen == Users && viewChooserReturn)) &&
      !(cfg.theme == 3 && cfg.background))
    canvas->fillRect(400, 88, 850, 559, colors.alt);
  drawHeader();
  line(30, 87, 1220);
  if (screen == Users)
    drawUsers();
  else if (activityLoading()) {
    if (screen != Details)
      drawMenu();
    int cx = screen == Details ? 460 : 825;
    center("NX Activity Log", cx, font.baselineAt(300, 30), 30, colors.text);
    center(tr("lean.loading"), cx, font.baselineAt(350, 20), 20, colors.muted);
    center(tr("lean.loadingBody"), cx, font.baselineAt(386, 16), 16,
           colors.muted);
  } else if (screen == Details)
    drawDetails();
  else if (screen == Events) {
    drawEvents();
  } else if (screen == Hidden || screen == Adjust)
    drawTools();
  else {
    if (screen == Recent || screen == All || screen == Settings)
      drawMenu();
    else {
      text(screen == Hidden   ? tr("settings.other.hide")
           : screen == Adjust ? tr("settings.other.adjust")
                              : tr("settings.appearance.themeEdit"),
           85, 165, 24, colors.accent, 300);
      if (screen != Custom)
        text("B  " + tr("common.buttonHint.back"), 105, 230, 21, colors.muted);
    }
    if (screen == Settings)
      drawSettings();
    else if (screen == Custom) {
      drawCustom();
    } else
      drawRows();
  }
  if (screen != Users && screen != Events &&
      (idx || data.loaded || screen == Settings || screen == Custom) &&
      contentHeight() > 559) {
    constexpr int track = 519;
    int maximum = std::max(1, contentHeight() - 535),
        h = std::max(24, track * 535 / contentHeight());
    int y =
        108 + int((track - h) * double(std::min(scroll, maximum)) / maximum);
    canvas->fillRect(screen == Details  ? 876
                     : screen == Hidden ? 856
                     : screen == Adjust ? 1076
                                        : 1226,
                     y, 2, h, colors.muted);
  }
  if (screen != Events)
    footer();
  if ((specialUser(uid()) || includesUserless()) && screen != Users &&
      data.loaded && !activityLoading()) {
    std::string status = uid() == AllUsers ? viewName(user)
                         : data.allUsersStatsFailed
                             ? tr("lean.osTotalsUnavailable")
                             : (includesUserless() ? tr("lean.userlessIncluded")
                                                   : viewName(user));
    if (screen != Events)
      text(status, 50, font.baselineAt(683, 14), 14, colors.muted, 355);
  }
  if (activityLoading() && data.loaded) {
    text(tr(uid() == AllUsers && data.extendedReady(false) ? "lean.buildIndex"
                                                           : "lean.readNative"),
         50, font.baselineAt(683, 16), 16, colors.muted, 355);
  }
  if (!data.loaded && screen != Users) {
    auto stage = data.stage.load();
    const char *phase = "lean.readNative";
    switch (stage) {
    case Data::Stage::ReadingNative:
      break;
    case Data::Stage::NativeIndex:
      phase = "lean.buildIndex";
      break;
    case Data::Stage::ReadingImport:
      phase = "lean.readImport";
      break;
    case Data::Stage::Finalizing:
      phase = "lean.finishIndex";
      break;
    case Data::Stage::Ready:
      phase = "lean.ready";
      break;
    }
    std::string s = tr(phase);
    if (stage == Data::Stage::ReadingNative ||
        stage == Data::Stage::ReadingImport)
      s += "… " + std::to_string(data.progress.load()) + "%";
    else
      s += "…";
    text(s, 50, font.baselineAt(683, 16), 16, colors.muted, 355);
  }
  if (!toast.empty()) {
    canvas->fillRect(200, 555, 880, 74, colors.alt);
    center(font.fit(toast, 21, 840), 640, 601, 21, colors.accent);
  }
  if (timeEdit) {
    hits.clear();
    drawTimePicker();
  }
  if (dateEdit) {
    hits.clear();
    drawDatePicker();
  }
  if (colorEdit) {
    hits.clear();
    drawColorPicker();
  }
  if (modal) {
    hits.clear();
    drawModal();
  }
  if (viewChooserReturn) {
    hits.clear();
    drawUserPicker();
  }
  if (busy) {
    hits.clear();
    canvas->fillRect(0, 0, 1280, 720, rgba(0, 0, 0, 160));
    if (jobPhase == Data::OperationPhase::None) {
      canvas->fillRect(330, 285, 620, 150, colors.alt);
      center(font.fit(jobHeading, 23, 580), 640, font.baselineAt(335, 23), 23,
             colors.text);
      center(std::to_string(jobProgress) + "%", 640, font.baselineAt(385, 23),
             23, colors.accent);
    } else {
      const char *phase = "lean.finishImport";
      bool measured = false;
      switch (jobPhase) {
      case Data::OperationPhase::PreparingImport:
        phase = "lean.prepareImport";
        break;
      case Data::OperationPhase::ReadingImport:
        phase = "lean.readImport";
        measured = true;
        break;
      case Data::OperationPhase::MergingImport:
        phase = "lean.mergeImport";
        measured = true;
        break;
      case Data::OperationPhase::IndexingImport:
        phase = "lean.buildIndex";
        break;
      case Data::OperationPhase::SavingImport:
        phase = "lean.saveImport";
        measured = true;
        break;
      default:
        break;
      }
      canvas->fillRect(330, 260, 620, 200, colors.alt);
      center(font.fit(jobHeading, 23, 580), 640, font.baselineAt(303, 23), 23,
             colors.text);
      center(font.fit(tr(phase), 20, 580), 640, font.baselineAt(353, 20), 20,
             colors.muted);
      if (measured)
        center(std::to_string(jobProgress) + "%", 640, font.baselineAt(410, 23),
               23, colors.accent);
    }
  }
  colors = originalColors;
  dirty = false;
  u32 stride;
  auto *p = static_cast<uint8_t *>(framebufferBegin(&fb, &stride));
  for (int y = 0; y < 720; ++y)
    memcpy(p + y * stride, pixels.data() + y * 1280 * 4, 1280 * 4);
  framebufferEnd(&fb);
}
void App::showModal(const std::string &t, const std::vector<std::string> &o,
                    std::function<void(int)> fn, int s) {
  modal = std::make_unique<Modal>(
      Modal{t,
            o,
            std::clamp(s, 0, std::max(0, int(o.size()) - 1)),
            0,
            s >= 0 && s < int(o.size()) ? s : -1,
            std::move(fn),
            {}});
  dirty = true;
}
void App::message(const std::string &s) {
  showModal("NX Activity Log", {tr("common.buttonHint.ok")}, [](int) {});
  modal->body = s;
}
void App::notify(const std::string &s) {
  toast = s;
  toastUntil = ms() + 4500;
  dirty = true;
}
void App::save() {
  if (!cfg.save())
    message(tr("lean.saveError"));
}
static int calendarDays(int year, int month) {
  static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  return days[month - 1] +
         (month == 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0));
}
void App::datePicker() {
  tm t{};
  localtime_r(&date, &t);
  dateEdit = std::make_unique<DateEdit>(
      DateEdit{std::clamp(t.tm_year + 1900, 2000, 2200), t.tm_mon + 1,
               t.tm_mday, period});
  dateEdit->day =
      std::min(dateEdit->day, calendarDays(dateEdit->year, dateEdit->month));
  dirty = true;
}
void App::adjustDateField(int delta) {
  if (!dateEdit)
    return;
  auto &v = *dateEdit;
  if (v.field == 0) {
    int days = calendarDays(v.year, v.month);
    v.day = (v.day - 1 + delta + days) % days + 1;
  }
  if (v.field == 1)
    v.month = (v.month - 1 + delta + 12) % 12 + 1;
  if (v.field == 2)
    v.year = std::clamp(v.year + delta, 2000, 2200);
  v.day = std::min(v.day, calendarDays(v.year, v.month));
  dirty = true;
}
void App::acceptDate() {
  if (!dateEdit)
    return;
  auto v = *dateEdit;
  tm t{};
  t.tm_year = v.year - 1900;
  t.tm_mon = period == 2 ? 0 : v.month - 1;
  t.tm_mday = period ? 1 : v.day;
  t.tm_isdst = -1;
  time_t parsed = mktime(&t);
  if (parsed == time_t(-1))
    return;
  date = parsed;
  dateEdit.reset();
  selection = 0;
  scroll = 0;
  rebuild();
}
void App::dateInput(U64 down) {
  if (down & HidNpadButton_B) {
    dateEdit.reset();
    dirty = true;
    return;
  }
  if (down & HidNpadButton_Left)
    dateEdit->field = std::max(period, dateEdit->field - 1);
  if (down & HidNpadButton_Right)
    dateEdit->field = std::min(2, dateEdit->field + 1);
  if (down & HidNpadButton_Up)
    adjustDateField(1);
  if (down & HidNpadButton_Down)
    adjustDateField(-1);
  if (down & HidNpadButton_A)
    acceptDate();
  dirty = true;
}
void App::drawDatePicker() {
  canvas->fillRect(0, 0, 1280, 720, rgba(0, 0, 0, 160));
  canvas->fillRect(0, 250, 1280, 470, colors.alt);
  text(tr(period == 0   ? "common.datePanel.headingDate"
          : period == 1 ? "common.datePanel.headingMonth"
                        : "common.datePanel.headingYear"),
       72, font.baselineAt(290, 23), 23, colors.text);
  line(30, 322, 1220);
  line(30, 647, 1220);
  int fields = 3 - period, start = 640 - (fields * 180 + (fields - 1) * 40) / 2;
  const char *labels[] = {"common.datePanel.day", "common.datePanel.month",
                          "common.datePanel.year"};
  for (int i = period; i < 3; ++i) {
    int x = start + (i - period) * 220;
    if (i == dateEdit->field)
      focus(x, 408, 180, 144);
    center(tr(labels[i]), x + 90, font.baselineAt(373, 18), 18, colors.muted);
    int val = i == 0   ? dateEdit->day
              : i == 1 ? dateEdit->month
                       : dateEdit->year;
    center(std::to_string(val), x + 90, font.baselineAt(480, 39), 39,
           colors.text);
    center("▲", x + 90, font.baselineAt(433, 18), 18, colors.accent);
    center("▼", x + 90, font.baselineAt(529, 18), 18, colors.accent);
    hits.push_back({x, 395, 180, 83, [this, i] {
                      dateEdit->field = i;
                      adjustDateField(1);
                    }});
    hits.push_back({x, 485, 180, 80, [this, i] {
                      dateEdit->field = i;
                      adjustDateField(-1);
                    }});
  }
  tm display{};
  display.tm_year = dateEdit->year - 1900;
  display.tm_mon = dateEdit->month - 1;
  display.tm_mday = dateEdit->day;
  std::string preview =
      period == 0   ? dateTemplate(tr("common.dateFormatYear"), display)
      : period == 1 ? dateTemplate("$[m] $[y]", display)
                    : std::to_string(dateEdit->year) + tr("common.yearSuffix");
  center(preview, 640, font.baselineAt(603, 19), 19, colors.muted);
  pickerFooter(false);
}
void App::pickerFooter(bool /*color*/) {
  // Same footer geometry as the app, but no date/view shortcuts beneath this
  // overlay.
  int right = 1235;
  for (int n = 0; n < 2; ++n) {
    std::string icon = n ? "\uE0E1" : "\uE0E0",
                label =
                    tr(n ? "common.buttonHint.back" : "common.buttonHint.ok");
    int iw = font.width(icon, 25), w = 40 + iw + 13 + font.width(label, 19),
        left = right - w;
    text(icon, left + 20, font.baselineAt(683, 25), 25, colors.text);
    text(label, left + 33 + iw, font.baselineAt(683, 19), 19, colors.text);
    hits.push_back({left, 647, w, 73, [this, n] {
                      input(n ? HidNpadButton_B : HidNpadButton_A);
                    }});
    right = left;
  }
}
void App::finishTools(bool apply) {
  if (apply) {
    auto oldHidden = cfg.hidden;
    auto oldAdjustments = cfg.adjustments;
    if (screen == Hidden)
      cfg.hidden = hiddenDraft;
    else
      cfg.adjustments = adjustmentDraft;
    if (!cfg.save()) {
      cfg.hidden = std::move(oldHidden);
      cfg.adjustments = std::move(oldAdjustments);
      message(tr("lean.saveError"));
      return;
    }
  }
  hiddenDraft.clear();
  adjustmentDraft.clear();
  toolsPanel = false;
  timeEdit.reset();
  popScreen(Settings);
}
void App::drawTools() {
  bool hide = screen == Hidden;
  if (hide && !(cfg.theme == 3 && cfg.background))
    canvas->fillRect(890, 88, 360, 559, colors.alt);
  int x = hide ? 30 : 200, w = hide ? 800 : 850;
  canvas->setClip(x, 88, w + 30, 559);
  int rowHeight = itemHeight(0), iconSize = hide ? 60 : 85,
      labelX = x + iconSize + 25;
  for (int i = std::max(0, (scroll - toolsTopPadding) / rowHeight);
       i < int(rows.size()); ++i) {
    int y = 88 + itemTop(i) - scroll;
    if (y >= 647)
      break;
    auto &t = rows[i].first;
    auto &stats = rows[i].second;
    if (selection == i && !toolsPanel)
      focus(x, y, w, rowHeight);
    line(x, y, w);
    data.request(t.id);
    image(data.icon(t.id), x + 10, y + 10, iconSize);
    text(t.name, labelX, font.baselineAt(y + (hide ? 26 : 22), 20), 20,
         colors.text, x + w - labelX - (hide ? 90 : 20));
    if (hide) {
      text(hex(t.id), labelX, font.baselineAt(y + 55, 16), 16, colors.muted,
           x + w - labelX - 90);
      int cx = x + w - 50, cy = y + rowHeight / 2;
      bool checked = hiddenDraft.count(t.id);
      canvas->strokeRoundRect(cx - 16, cy - 16, 32, 32, 16, 2,
                              checked ? colors.accent : colors.muted);
      if (checked) {
        canvas->thickLine(cx - 8, cy, cx - 2, cy + 6, 3, colors.accent);
        canvas->thickLine(cx - 2, cy + 6, cx + 9, cy - 7, 3, colors.accent);
      }
    } else {
      text(duration(stats.seconds), labelX, font.baselineAt(y + 53, 16), 16,
           colors.muted, x + w - labelX - 20);
      auto it = adjustmentDraft.find({uid(), t.id});
      int64_t v = it == adjustmentDraft.end() ? 0 : it->second;
      U64 magnitude = v < 0 ? U64(-(v + 1)) + 1 : U64(v);
      text(std::string(v < 0 ? "− " : "+ ") + duration(magnitude), labelX,
           font.baselineAt(y + 81, 16), 16, colors.accent, x + w - labelX - 20);
    }
    addHit(x, y, w, rowHeight, [this, i] {
      selection = i;
      toolsPanel = false;
      activate();
    });
  }
  if (rows.empty())
    center(tr("common.noActivity"), x + w / 2, font.baselineAt(350, 20), 20,
           colors.muted);
  canvas->resetClip();
  if (hide) {
    center(std::to_string(hiddenDraft.size()), 1070, font.baselineAt(215, 30),
           30, colors.text);
    center(tr(hiddenDraft.size() == 1 ? "hideTitles.titleHidden"
                                      : "hideTitles.titlesHidden"),
           1070, font.baselineAt(260, 20), 20, colors.muted);
    canvas->fillRect(980, 500, 180, 60, colors.accent);
    if (toolsPanel)
      focus(976, 496, 188, 68);
    center(tr("hideTitles.save"), 1070, font.baselineAt(530, 22), 22,
           toolsPanel ? colors.text : colors.bg);
    addHit(976, 496, 188, 68, [this] { finishTools(true); });
  }
}
void App::editAdjustment(U64 tid) {
  if (!idx || !data.loaded) {
    message(tr("lean.waitLoading"));
    return;
  }
  auto it = adjustmentDraft.find({uid(), tid});
  int64_t val = it == adjustmentDraft.end() ? 0 : it->second;
  timeEdit = std::make_unique<TimeEdit>(
      TimeEdit{tid, 0, std::clamp<int64_t>(val / 3600, -10000000, 10000000),
               int(val / 60 % 60), int(val % 60)});
  dirty = true;
}
void App::adjustTimeField(int delta) {
  auto &v = *timeEdit;
  int step = (heldButtons & (HidNpadButton_ZL | HidNpadButton_ZR)) ? 10 : 1;
  if (v.field == 0)
    v.hours = std::clamp<int64_t>(v.hours + delta * step, -10000000, 10000000);
  else {
    int &n = v.field == 1 ? v.minutes : v.seconds;
    n = std::clamp(n + delta * step, -59, 59);
  }
  dirty = true;
}
void App::timeInput(U64 d) {
  if (d & HidNpadButton_B) {
    timeEdit.reset();
    dirty = true;
    return;
  }
  if (d & HidNpadButton_Left)
    timeEdit->field = std::max(0, timeEdit->field - 1);
  if (d & HidNpadButton_Right)
    timeEdit->field = std::min(2, timeEdit->field + 1);
  if (d & HidNpadButton_Up)
    adjustTimeField(1);
  if (d & HidNpadButton_Down)
    adjustTimeField(-1);
  if (d & HidNpadButton_A) {
    auto v = *timeEdit;
    adjustmentDraft[{uid(), v.title}] =
        v.hours * 3600 + v.minutes * 60 + v.seconds;
    timeEdit.reset();
  }
  dirty = true;
}
void App::drawTimePicker() {
  canvas->fillRect(0, 0, 1280, 720, rgba(0, 0, 0, 160));
  canvas->fillRect(0, 250, 1280, 470, colors.alt);
  text(data.title(timeEdit->title).name, 72, font.baselineAt(290, 23), 23,
       colors.text, 1136);
  line(30, 322, 1220);
  const char *labels[] = {"adjustPlaytime.picker.hour",
                          "adjustPlaytime.picker.minute",
                          "adjustPlaytime.picker.second"};
  for (int i = 0; i < 3; ++i) {
    int x = 310 + i * 220;
    center(tr(labels[i]), x + 90, font.baselineAt(373, 18), 18, colors.muted);
    if (i == timeEdit->field)
      focus(x, 408, 180, 144);
    int64_t n = i == 0   ? timeEdit->hours
                : i == 1 ? timeEdit->minutes
                         : timeEdit->seconds;
    char digits[32];
    snprintf(digits, sizeof digits,
             i == 0  ? "%lld"
             : n < 0 ? "-%02lld"
                     : "%02lld",
             static_cast<long long>(i == 0 ? n : std::abs(n)));
    int px = font.width(digits, 39) > 156 ? 25 : 39;
    center(digits, x + 90, font.baselineAt(480, px), px, colors.text);
    center("▲", x + 90, font.baselineAt(433, 18), 18, colors.accent);
    center("▼", x + 90, font.baselineAt(529, 18), 18, colors.accent);
    hits.push_back({x, 395, 180, 83, [this, i] {
                      timeEdit->field = i;
                      adjustTimeField(1);
                    }});
    hits.push_back({x, 485, 180, 80, [this, i] {
                      timeEdit->field = i;
                      adjustTimeField(-1);
                    }});
  }
  center(tr("lean.adjustTip"), 640, font.baselineAt(604, 16), 16, colors.muted);
  line(30, 647, 1220);
  pickerFooter(false);
}
std::string App::colorLabel(int n) {
  static const char *labels[] = {
      "accent",      "altBackground", "background", "line",     "highlight1",
      "highlightBG", "mutedLine",     "mutedText",  "selected", "text"};
  return tr(n == 4 ? "lean.highlight"
                   : std::string("customTheme.") + labels[n]);
}
void App::drawSwatch(int x, int y, int size, Rgba color) {
  for (int yy = 0; yy < size; yy += 8)
    for (int xx = 0; xx < size; xx += 8)
      canvas->fillRect(
          x + xx, y + yy, std::min(8, size - xx), std::min(8, size - yy),
          ((xx / 8 + yy / 8) % 2) ? rgba(115, 115, 115) : rgba(205, 205, 205));
  canvas->fillRect(x, y, size, size, color);
}
void App::beginCustom() {
  themeBackup = custom;
  backgroundBackup = cfg.background;
  themeEditing = true;
  pushScreen(Custom);
}
bool App::writeTheme() {
  std::string out;
  for (auto &kv : custom) {
    auto c = kv.second;
    out += "[" + kv.first + "]\nr=" + std::to_string(c.r) +
           "\ng=" + std::to_string(c.g) + "\nb=" + std::to_string(c.b) +
           "\na=" + std::to_string(c.a) + "\n";
  }
  return atomicWrite(std::string(ConfigRoot) + "theme.ini", out);
}
void App::finishCustom(bool apply) {
  if (apply) {
    if (!writeTheme() || !cfg.save()) {
      message(tr("lean.saveError"));
      return;
    }
  } else if (themeEditing) {
    custom = themeBackup;
    cfg.background = backgroundBackup;
  }
  themeEditing = false;
  themeBackup.clear();
  backgroundRead = false;
  background.clear();
  palette();
  popScreen(Settings);
}
void App::loadPreset(bool light) {
  Rgba accent = light ? rgba(50, 80, 240) : rgba(0, 255, 203),
       bg = light ? rgba(235, 235, 235) : rgba(45, 45, 45),
       alt = light ? rgba(231, 231, 231) : rgba(49, 49, 49),
       textColor = light ? rgba(0, 0, 0) : rgba(255, 255, 255),
       lineColor = light ? rgba(200, 200, 200) : rgba(100, 100, 100);
  custom = {{"accent", accent},
            {"bg", bg},
            {"altBG", alt},
            {"text", textColor},
            {"fg", lineColor},
            {"mutedLine", lineColor},
            {"mutedText", light ? rgba(130, 130, 130) : rgba(160, 160, 160)},
            {"highlight1", light ? rgba(0, 200, 190) : rgba(0, 220, 220)},
            {"highlight2", rgba(0, 250, 250)},
            {"highlightBG", light ? rgba(253, 253, 253) : rgba(35, 35, 40)},
            {"selected", rgba(0, 250, 200, 50)}};
  palette();
  dirty = true;
}
void App::drawCustom() {
  canvas->setClip(420, 88, 810, 559);
  drawOption(0, tr("customTheme.preset"), "");
  drawOption(1, tr("customTheme.image"),
             cfg.background ? tr("common.enabled") : tr("common.disabled"));
  for (int i = 0; i < 10; ++i) {
    auto c = custom[colorKeys[i]];
    int y = 88 + itemTop(i + 2) - scroll;
    drawOption(i + 2, colorLabel(i), "");
    if (y + 70 < 88 || y > 647)
      continue;
    char value[16];
    snprintf(value, sizeof value, "#%02X%02X%02X%02X", c.r, c.g, c.b, c.a);
    text(value, 945, font.baselineAt(y + 35, 18), 18, colors.muted, 160);
    drawSwatch(1120, y + 17, 36, c);
  }
  canvas->resetClip();
  text("X  " + tr("customTheme.apply"), 85, 290, 20, colors.accent, 295);
  text("B  " + tr("common.buttonHint.cancel"), 85, 327, 20, colors.muted, 295);
  auto hint = font.wrap(tr("customTheme.imageHint"), 16, 285);
  for (size_t i = 0; i < hint.size() && i < 11; ++i)
    text(hint[i], 85, 390 + int(i) * 21, 16, colors.muted, 285);
}
void App::editColor(int n) {
  if (n < 0 || n >= 10)
    return;
  colorEdit =
      std::make_unique<ColorEdit>(ColorEdit{n, 0, custom[colorKeys[n]]});
  dirty = true;
}
void App::adjustColor(int delta) {
  if (!colorEdit)
    return;
  auto &v = colorEdit->value;
  uint8_t *channels[] = {&v.r, &v.g, &v.b, &v.a};
  auto *c = channels[colorEdit->field];
  *c = uint8_t(std::clamp(int(*c) + delta, 0, 255));
  dirty = true;
}
void App::colorInput(U64 down) {
  if (down & HidNpadButton_B) {
    colorEdit.reset();
    dirty = true;
    return;
  }
  if (down & HidNpadButton_Left)
    colorEdit->field = std::max(0, colorEdit->field - 1);
  if (down & HidNpadButton_Right)
    colorEdit->field = std::min(3, colorEdit->field + 1);
  int step = heldButtons & (HidNpadButton_ZL | HidNpadButton_ZR) ? 10 : 1;
  if (down & HidNpadButton_Up)
    adjustColor(step);
  if (down & HidNpadButton_Down)
    adjustColor(-step);
  if (down & HidNpadButton_A) {
    custom[colorKeys[colorEdit->index]] = colorEdit->value;
    colorEdit.reset();
    palette();
  }
  dirty = true;
}
void App::drawColorPicker() {
  // A stable high-contrast editing surface remains readable even when editing
  // transparent text/background.
  Palette saved = colors;
  colors = {rgba(0, 255, 203),   rgba(45, 45, 45),    rgba(49, 49, 49),
            rgba(255, 255, 255), rgba(170, 170, 170), rgba(100, 100, 100),
            rgba(35, 35, 40),    rgba(0, 220, 220)};
  colors.fg = colors.line;
  canvas->fillRect(0, 0, 1280, 720, rgba(0, 0, 0, 160));
  canvas->fillRect(0, 250, 1280, 470, colors.alt);
  line(30, 322, 1220);
  line(30, 647, 1220);
  text(colorLabel(colorEdit->index), 72, font.baselineAt(290, 23), 23,
       colors.text, 650);
  auto c = colorEdit->value;
  char value[16];
  snprintf(value, sizeof value, "#%02X%02X%02X%02X", c.r, c.g, c.b, c.a);
  text(value, 925, font.baselineAt(290, 18), 18, colors.text);
  drawSwatch(1138, 270, 40, c);
  const char *labels[] = {"red", "green", "blue", "alpha"};
  int channels[] = {c.r, c.g, c.b, c.a};
  for (int i = 0; i < 4; ++i) {
    int x = 250 + i * 210;
    center(tr(std::string("customTheme.picker.") + labels[i]), x + 75,
           font.baselineAt(373, 18), 18, colors.muted);
    if (i == colorEdit->field)
      focus(x, 408, 150, 144);
    center("▲", x + 75, font.baselineAt(433, 18), 18, colors.accent);
    center(std::to_string(channels[i]), x + 75, font.baselineAt(480, 39), 39,
           colors.text);
    center("▼", x + 75, font.baselineAt(529, 18), 18, colors.accent);
    hits.push_back({x, 395, 150, 83, [this, i] {
                      colorEdit->field = i;
                      adjustColor(1);
                    }});
    hits.push_back({x, 485, 150, 80, [this, i] {
                      colorEdit->field = i;
                      adjustColor(-1);
                    }});
  }
  center(tr("customTheme.picker.tip"), 640, font.baselineAt(603, 16), 16,
         colors.muted);
  pickerFooter(true);
  colors = saved;
}

void App::launchJob(int type) {
  if (busy)
    return;
  if (job.joinable())
    job.join();
  busy = true;
  data.operationProgress = 0;
  jobProgress = 0;
  jobPhase = type == 1 ? Data::OperationPhase::PreparingImport
                       : Data::OperationPhase::None;
  data.operationPhase = jobPhase;
  jobHeading = tr(type == 0   ? "settings.importExport.exporting"
                  : type == 1 ? "settings.importExport.importing"
                              : "settings.importExport.deleteImport");
  jobDone = false;
  dirty = true;
  job = std::thread([this, type] {
    std::string err;
    bool ok = type == 0   ? data.exportJson(err)
              : type == 1 ? data.importJson(err)
                          : data.deleteImport(err);
    jobResult = ok ? (type == 0   ? "settings.importExport.exportSuccessful"
                      : type == 1 ? "settings.importExport.importSuccessful"
                                  : "settings.importExport.deleteSuccessful")
                   : err;
    jobDone = true;
  });
}
void App::forwarder() {
  const std::vector<std::string> bases = {"sdmc:/atmosphere/contents/",
                                          "sdmc:/ReiNX/contents/",
                                          "sdmc:/sxos/titles/"};
  bool present = false;
  for (auto &b : bases)
    present = present || exists(b + "0100000000001013/exefs.nsp");
  if (present) {
    showModal(tr("lean.removeForwarderQuestion"),
              {tr("common.buttonHint.cancel"), tr("lean.removeForwarder")},
              [this, bases](int i) {
                if (!i)
                  return;
                bool ok = true;
                for (auto &b : bases) {
                  auto path = b + "0100000000001013/exefs.nsp";
                  if (exists(path) && remove(path.c_str()))
                    ok = false;
                }
                message(
                    tr(ok ? "lean.forwarderRemoved" : "lean.forwarderError"));
              });
    return;
  }
  if (!exists(std::string(Root) + "NX-Activity-Log.nro")) {
    message(tr("settings.other.replaceBox.errorMsg1") +
            "\n/switch/NX-Activity-Log/NX-Activity-Log.nro");
    return;
  }
  showModal(tr("settings.other.replace"),
            {tr("common.buttonHint.cancel"), tr("lean.installForwarder")},
            [this, bases](int i) {
              if (!i)
                return;
              bool any = false, ok = true;
              for (auto &b : bases)
                if (exists(b)) {
                  any = true;
                  auto dir = b + "0100000000001013";
                  mkdir(dir.c_str(), 0777);
                  ok = copyFile("romfs:/exefs.nsp", dir + "/exefs.nsp") && ok;
                }
              message(tr(!any ? "lean.noCfw"
                         : ok ? "lean.forwarderInstalled"
                              : "lean.forwarderError"));
            });
}
void App::setting(int n) {
  if (specialUser(uid()) && (n == 9 || n == 10 || n == 11)) {
    message(tr("lean.readOnlyExport"));
    return;
  }
  switch (n) {
  case 0:
    showModal(
        tr("settings.appearance.language"), languageNames,
        [this](int i) {
          const char *names[] = {"Default",  "English",
                                 "French",   "German",
                                 "Italian",  "Portugese",
                                 "Russian",  "Spanish",
                                 "Turkish",  "ChineseTraditional",
                                 "Chinese",  "Korean",
                                 "Japanese", "Ukrainian"};
          cfg.language = i;
          cfg.ini["general.language"] = names[i];
          save();
          loadLanguage();
          rebuild();
        },
        cfg.language);
    break;
  case 1:
    showModal(
        tr("settings.appearance.theme.heading"),
        {tr("settings.appearance.theme.auto"),
         tr("settings.appearance.theme.light"),
         tr("settings.appearance.theme.dark"),
         tr("settings.appearance.theme.custom")},
        [this](int i) {
          cfg.theme = i;
          palette();
          save();
        },
        cfg.theme);
    break;
  case 2:
    if (cfg.theme == 3)
      beginCustom();
    break;
  case 3:
    cfg.graph = !cfg.graph;
    save();
    break;
  case 4:
    cfg.h24 = !cfg.h24;
    save();
    break;
  case 5:
    showModal(
        tr("lean.monthMinimum"),
        {duration(4 * 3600), duration(8 * 3600), duration(12 * 3600)},
        [this](int i) {
          cfg.monthMinimum = 4 + i * 4;
          save();
        },
        cfg.monthMinimum / 4 - 1);
    break;
  case 6:
    showModal(
        tr("settings.launch.screen"),
        {tr("common.screen.recentActivity"), tr("common.screen.allActivity")},
        [this](int i) {
          cfg.screen = i;
          save();
        },
        cfg.screen);
    break;
  case 7: {
    std::vector<std::string> o;
    for (int id : sortOrder)
      o.push_back(tr(std::string("common.sort.") + sortKeys[id]));
    showModal(
        tr("settings.launch.sort"), o,
        [this](int i) {
          cfg.sort = sortOrder[i];
          save();
        },
        sortChoice(cfg.sort));
    break;
  }
  case 8:
    showModal(
        tr("settings.launch.view"),
        {tr("common.view.day"), tr("common.view.month"),
         tr("common.view.year")},
        [this](int i) {
          cfg.view = i;
          period = i;
          save();
        },
        cfg.view);
    break;
  case 9:
    showModal(
        tr("lean.exportQuestion"),
        {tr("common.buttonHint.cancel"), tr("settings.importExport.export")},
        [this](int i) {
          if (i)
            launchJob(0);
        });
    break;
  case 10:
    showModal(
        tr("lean.importQuestion"),
        {tr("common.buttonHint.cancel"), tr("settings.importExport.import")},
        [this](int i) {
          if (i)
            launchJob(1);
        });
    break;
  case 11:
    showModal(tr("settings.importExport.confirmDelete"),
              {tr("common.buttonHint.cancel"), tr("common.delete")},
              [this](int i) {
                if (i)
                  launchJob(2);
              });
    break;
  case 12:
    if (specialUser(uid())) {
      message(tr("lean.readOnlyAdjust"));
      break;
    }
    adjustmentDraft = cfg.adjustments;
    toolsPanel = false;
    pushScreen(Adjust);
    break;
  case 13:
    hiddenDraft = cfg.hidden;
    toolsPanel = false;
    pushScreen(Hidden);
    break;
  case 14:
    forwarder();
    break;
  case 15:
    if (!specialUser(uid())) {
      bool enabled = !cfg.includesUserless(uid());
      cfg.setIncludesUserless(uid(), enabled);
      if (!cfg.save()) {
        cfg.setIncludesUserless(uid(), !enabled);
        message(tr("lean.saveError"));
      } else if (enabled)
        data.requestAllUsers();
      rebuild();
    }
    break;
  case 16:
    running = false;
    break;
  }
  dirty = true;
}
void App::activate() {
  if (screen == Events)
    return;
  if (screen == Users) {
    if (viewChooserReturn && sidebar) {
      if (menu == 3) {
        sidebar = false;
        ensureVisible();
      } else
        change(menu == 0 ? Recent : menu == 1 ? All : Settings);
      return;
    }
    if (data.users.empty())
      return;
    chooseView(selection);
    return;
  }
  if (sidebar && (screen == Recent || screen == All || screen == Settings)) {
    if (menu == 3)
      openViewChooser();
    else
      change(menu == 0 ? Recent : menu == 1 ? All : Settings);
    return;
  }
  if (activityLoading())
    return;
  if (screen == Settings) {
    if (!selectable(selection))
      return;
    setting(selection);
    return;
  }
  if (screen == Custom) {
    if (selection == 0)
      showModal(tr("customTheme.preset"),
                {tr("settings.appearance.theme.dark"),
                 tr("settings.appearance.theme.light")},
                [this](int i) { loadPreset(i == 1); });
    else if (selection == 1) {
      cfg.background = !cfg.background;
      backgroundRead = false;
      background.clear();
      if (cfg.background) {
        backgroundLoad();
        if (background.empty()) {
          cfg.background = false;
          message(tr("customTheme.imageError.body"));
        }
      }
      dirty = true;
    } else
      editColor(selection - 2);
    return;
  }
  if ((screen == Recent || screen == Details) && selection == 0) {
    shiftDate(headerPart == 0 ? -1 : 1);
    return;
  }
  if (screen == Events)
    return;
  if (screen == Details) {
    if (selection == 1)
      sessionHelp();
    else if (selection >= 2 && selection < int(sessionRows.size()) + 2) {
      activeSession = sessionRows[selection - 2];
      pushScreen(Events);
    }
    return;
  }
  int i = selection - (screen == Recent ? 1 : 0);
  if (i < 0 || i >= int(rows.size()))
    return;
  U64 tid = rows[i].first.id;
  if (screen == Hidden) {
    if (hiddenDraft.count(tid))
      hiddenDraft.erase(tid);
    else
      hiddenDraft.insert(tid);
    dirty = true;
    return;
  }
  if (screen == Adjust) {
    editAdjustment(tid);
    return;
  }
  activeTitle = tid;
  returnScreen = screen;
  pushScreen(Details);
}
void App::input(U64 d) {
  if (busy)
    return;
  if (viewChooserReturn) {
    userPickerInput(d);
    return;
  }
  if (timeEdit) {
    timeInput(d);
    return;
  }
  if (colorEdit) {
    colorInput(d);
    return;
  }
  if (dateEdit) {
    dateInput(d);
    return;
  }
  if (modal) {
    if (d & HidNpadButton_B) {
      modal.reset();
      dirty = true;
      return;
    }
    int overflow = std::max(0, int(font.wrap(modal->body, 23, 625).size()) -
                                   modalBodyCapacity());
    if (overflow && modal->options.size() == 1) {
      if (d & HidNpadButton_Up)
        modal->bodyOffset = std::max(0, modal->bodyOffset - 1);
      if (d & HidNpadButton_Down)
        modal->bodyOffset = std::min(overflow, modal->bodyOffset + 1);
    } else {
      if (d & HidNpadButton_Up)
        modal->selected = std::max(0, modal->selected - 1);
      if (d & HidNpadButton_Down)
        modal->selected =
            std::min(int(modal->options.size()) - 1, modal->selected + 1);
    }
    if (d & HidNpadButton_A) {
      auto fn = modal->chosen;
      int selected = modal->selected;
      modal.reset();
      if (fn)
        fn(selected);
    }
    dirty = true;
    return;
  }
  if (screen == Hidden || screen == Adjust) {
    if (d & HidNpadButton_X) {
      finishTools(true);
      return;
    }
    if (screen == Hidden) {
      if (d & HidNpadButton_Right) {
        toolsPanel = true;
        dirty = true;
        return;
      }
      if (d & HidNpadButton_Left) {
        toolsPanel = false;
        dirty = true;
        return;
      }
      if (toolsPanel && (d & HidNpadButton_A)) {
        finishTools(true);
        return;
      }
      if (toolsPanel && (d & (HidNpadButton_Up | HidNpadButton_Down)))
        return;
    }
  }
  if (screen == Custom && (d & HidNpadButton_X)) {
    finishCustom(true);
    return;
  }
  if (d & HidNpadButton_Plus) {
    running = false;
    return;
  }
  if (d & HidNpadButton_B) {
    if (screen == Hidden || screen == Adjust) {
      finishTools(false);
      return;
    }
    if (screen == Events)
      popScreen(Details);
    else if (screen == Details)
      popScreen(returnScreen);
    else if (screen == Custom)
      finishCustom(false);
    else if (screen == Hidden || screen == Adjust)
      popScreen(Settings);
    else if (userPage || (screen == Users && !viewChooserReturn))
      running = false;
    else
      resetToInitialChooser();
    return;
  }
  if (screen == Users && viewChooserReturn) {
    if (d & HidNpadButton_Left) {
      sidebar = true;
      menu = 3;
      dirty = true;
    }
    if (d & HidNpadButton_Right) {
      sidebar = false;
      ensureVisible();
    }
  }
  if (activityLoading() && !sidebar &&
      (screen == Recent || screen == All || screen == Details) &&
      (d & (HidNpadButton_Up | HidNpadButton_Down | HidNpadButton_ZL |
            HidNpadButton_ZR | HidNpadButton_A)))
    return;
  if (screen == Events) {
    int direction = (d & HidNpadButton_Down) ? 1
                    : (d & HidNpadButton_Up) ? -1
                                             : 0;
    if (direction) {
      scroll = std::clamp(scroll + direction * 24, 0,
                          std::max(0, contentHeight() - 429));
      dirty = true;
    }
    return;
  }
  // While native history is loading, sidebar navigation, Settings, switching
  // user and B remain live. Only history-dependent pane actions wait.
  if (activityLoading() && !sidebar) {
    if (d & HidNpadButton_Left) {
      sidebar = true;
      dirty = true;
    }
    return;
  }
  if (!activityLoading() && (screen == Recent || screen == Details) &&
      (d & (HidNpadButton_L | HidNpadButton_R)))
    shiftDate(d & HidNpadButton_L ? -1 : 1);
  if (!activityLoading() && (screen == Recent || screen == Details) &&
      (d & HidNpadButton_Y)) {
    showModal(
        tr("common.view.heading"),
        {tr("common.view.day"), tr("common.view.month"),
         tr("common.view.year")},
        [this](int i) { switchPeriod(i); }, period);
    return;
  }
  if (!activityLoading() && (d & HidNpadButton_X)) {
    if (screen == All) {
      std::vector<std::string> o;
      for (int id : sortOrder)
        o.push_back(tr(std::string("common.sort.") + sortKeys[id]));
      showModal(
          tr("common.sort.heading"), o,
          [this](int i) {
            sort = sortOrder[i];
            selection = 0;
            scroll = 0;
            rebuild();
          },
          sortChoice(sort));
    } else if (screen == Recent || screen == Details)
      datePicker();
    return;
  }
  if (sidebar && menu == 3 &&
      (screen == Recent || screen == All || screen == Settings) &&
      (d & (HidNpadButton_Left | HidNpadButton_Right))) {
    sidebar = false;
    ensureVisible();
    return;
  }
  if ((screen == Recent || screen == Details) && !sidebar && selection == 0) {
    if (d & HidNpadButton_Right) {
      headerPart = 1;
      dirty = true;
    }
    if (d & HidNpadButton_Left) {
      if (headerPart == 1) {
        headerPart = 0;
        dirty = true;
      } else if (screen == Recent) {
        sidebar = true;
        dirty = true;
      }
    }
  } else if (screen == Recent || screen == All || screen == Settings) {
    if (d & HidNpadButton_Left) {
      sidebar = true;
      dirty = true;
    }
    if (d & HidNpadButton_Right) {
      sidebar = false;
      ensureVisible();
    }
  }
  if (d & HidNpadButton_Up) {
    if (sidebar)
      menu = std::max(0, menu - 1);
    else
      moveSelection(-1);
    ensureVisible();
    dirty = true;
  }
  if (d & HidNpadButton_Down) {
    if (sidebar)
      menu = std::min(3, menu + 1);
    else
      moveSelection(1);
    ensureVisible();
    dirty = true;
  }
  if (d & HidNpadButton_A)
    activate();
}
U64 App::stickButtons(int lx, int ly, int rx, int ry) {
  int x = std::abs(rx) > std::abs(lx) ? rx : lx,
      y = std::abs(ry) > std::abs(ly) ? ry : ly;
  return (x > 16000 ? HidNpadButton_Right : 0) |
         (x < -16000 ? HidNpadButton_Left : 0) |
         (y > 16000 ? HidNpadButton_Up : 0) |
         (y < -16000 ? HidNpadButton_Down : 0);
}
U64 App::navigationRepeat(U64 held, U64 now) {
  U64 mask =
      held & (HidNpadButton_Up | HidNpadButton_Down | HidNpadButton_Left |
              HidNpadButton_Right | HidNpadButton_L | HidNpadButton_R);
  bool fast = held & (HidNpadButton_ZL | HidNpadButton_ZR);
  U64 result = 0;
  if (mask != repeatHeld) {
    result = mask & ~repeatHeld;
    repeatHeld = mask;
    repeatAt = now + 400;
    repeating = false;
  } else if (mask) {
    if (repeating && fast != repeatFast)
      repeatAt = now + (fast ? 30 : 100);
    if (now >= repeatAt) {
      result = mask;
      repeating = true;
      repeatAt = now + (fast ? 30 : 100);
    }
  }
  repeatFast = fast;
  return result;
}
void App::run() {
  repeatHeld = repeatAt = 0;
  repeating = repeatFast = false;
  static int lastX = 0, lastY = 0;
  bool wasTouch = false, moved = false;
  int startY = 0;
  U64 progressRedrawAt = 0;
  unsigned totalsRevision = 0;
  while (running && appletMainLoop()) {
    U64 now = ms();
    if (data.revision.load() != rev && !busy) {
      rev = data.revision.load();
      auto nextTotalsRevision = data.summaryRevision.load();
      bool totalsChanged = nextTotalsRevision != totalsRevision;
      totalsRevision = nextTotalsRevision;
      auto next = data.snapshot(specialUser(uid()) || includesUserless(),
                                uid() == AllUsers);
      if (screen == Events && idx) {
        // Session offsets belong to this snapshot until the user goes back.
        dirty = true;
      } else if (next != idx || !next ||
                 (totalsChanged &&
                  (specialUser(uid()) || includesUserless()))) {
        U64 selectedTitle = 0;
        int offset = screen == Recent ? 1 : 0;
        if ((screen == Recent || screen == All || screen == Hidden ||
             screen == Adjust) &&
            selection >= offset && selection - offset < int(rows.size()))
          selectedTitle = rows[selection - offset].first.id;
        rebuild();
        if (selectedTitle) {
          for (int i = 0; i < int(rows.size()); ++i)
            if (rows[i].first.id == selectedTitle) {
              selection = i + offset;
              ensureVisible();
              break;
            }
        }
        auto error = data.errorText();
        if (!error.empty())
          message(statusText(error));
      } else {
        for (auto &r : rows)
          r.first = data.title(r.first.id);
        if ((sort == 0 && screen == All) || screen == Hidden ||
            screen == Adjust) {
          U64 selectedId =
              selection < int(rows.size()) ? rows[selection].first.id : 0;
          std::stable_sort(rows.begin(), rows.end(),
                           [](const auto &a, const auto &b) {
                             return a.first.name < b.first.name;
                           });
          for (int i = 0; i < int(rows.size()); ++i)
            if (rows[i].first.id == selectedId)
              selection = i;
          ensureVisible();
        }
        dirty = true;
      }
    }
    auto progress = data.progress.load();
    if (progress != lastProgress && now >= progressRedrawAt) {
      lastProgress = progress;
      progressRedrawAt = now + 250;
      dirty = true;
    }
    static U64 nextJobPaint = 0;
    if (busy && now >= nextJobPaint) {
      nextJobPaint = now + 150;
      unsigned progress = data.operationProgress.load();
      auto phase = data.operationPhase.load();
      if (progress != jobProgress || phase != jobPhase) {
        jobProgress = progress;
        jobPhase = phase;
        dirty = true;
      }
    }
    if (jobDone.exchange(false)) {
      if (job.joinable())
        job.join();
      busy = false;
      rebuild();
      message(statusText(jobResult));
    }
    if (!toast.empty() && now >= toastUntil) {
      toast.clear();
      dirty = true;
    }
    padUpdate(&pad);
    U64 down = padGetButtonsDown(&pad), held = padGetButtons(&pad);
    auto left = padGetStickPos(&pad, 0), right = padGetStickPos(&pad, 1);
    held |= stickButtons(left.x, left.y, right.x, right.y);
    heldButtons = held;
    down |= navigationRepeat(held, now);
    if (down)
      input(down);
    HidTouchScreenState ts{};
    hidGetTouchScreenStates(&ts, 1);
    if (ts.count) {
      int x = ts.touches[0].x, y = ts.touches[0].y;
      if (!wasTouch) {
        startY = y;
        moved = false;
      } else if (std::abs(y - startY) > 12 && modal && !busy) {
        moved = true;
        if (y > 258 && y < 647 && std::abs(y - lastY) >= 3) {
          input(y < lastY ? HidNpadButton_Down : HidNpadButton_Up);
          startY = y;
        }
      } else if (std::abs(y - startY) > 12 && !modal && !dateEdit &&
                 !colorEdit && !timeEdit && !busy) {
        moved = true;
        if ((screen == Hidden   ? x < 860
             : screen == Adjust ? (x > 200 && x < 1080)
             : screen == Events ? (x > 240 && x < 1040)
                                : x > 420) &&
            y > 88 && y < (screen == Events ? 537 : 647)) {
          scroll = std::clamp(
              scroll + lastY - y, 0,
              std::max(0, contentHeight() - (screen == Events ? 429 : 535)));
          dirty = true;
        }
      }
      lastX = x;
      lastY = y;
      wasTouch = true;
    } else if (wasTouch) {
      wasTouch = false;
      if (!moved && !busy) {
        auto copy = hits;
        for (auto it = copy.rbegin(); it != copy.rend(); ++it)
          if (lastX >= it->x && lastX < it->x + it->w && lastY >= it->y &&
              lastY < it->y + it->h) {
            it->action();
            dirty = true;
            break;
          }
      }
    }
    if (dirty) {
      draw();
    } else
      svcSleepThread(8000000);
  }
}
} // namespace lean
