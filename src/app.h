#pragma once
#include "core/json.h"
#include "data.h"
#include "ui/font.h"
#include <functional>
namespace lean {
class App {
  friend struct HostFixture;
  Data data;
  Config cfg;
  Font font;
  Framebuffer fb{};
  bool fbOpen = false, plOpen = false, romOpen = false;
  PadState pad{};
  std::vector<uint8_t> pixels;
  std::unique_ptr<Canvas> canvas;
  enum Screen {
    Users,
    Recent,
    All,
    Settings,
    Details,
    Hidden,
    Adjust,
    Custom,
    Events
  };
  Screen screen = Users, returnScreen = All;
  int user = 0, menu = 0, selection = 0, scroll = 0, period = 0, sort = 6;
  bool sidebar = true, running = true, dirty = true;
  bool activityPending =
      true; // UI publication state, not live worker progress.
  U64 heldButtons = 0;
  U64 repeatHeld = 0, repeatAt = 0;
  bool repeating = false, repeatFast = false;
  U64 navigationRepeat(U64 held, U64 now);
  int modalBodyCapacity() const;
  static U64 stickButtons(int lx, int ly, int rx, int ry);
  bool userPage = false;
  int headerPart = 0; // independently focusable previous/next date arrows
  struct ViewState {
    Screen screen;
    int selection, scroll, menu, headerPart;
    bool sidebar;
    U64 title;
  };
  std::vector<ViewState> backStack;
  std::unique_ptr<ViewState> viewChooserReturn;
  int pickerSelection = 0, pickerScroll = 0;
  int userPickerOffset(int index) const;
  void ensureUserPickerVisible();
  void drawUserPicker();
  void userPickerInput(U64 down);
  void openViewChooser();
  void chooseView(int index);
  void cancelViewChooser();
  void resetToInitialChooser();
  std::string viewName(int index);
  void userIcon(int index, int x, int y, int size = 60);
  bool includesUserless() const;
  bool activityLoading() const;
  Stats allTimeStats(U64 title);
  void pushScreen(Screen screen);
  void popScreen(Screen fallback);
  bool selectable(int n) const;
  void moveSelection(int direction);
  void sessionHelp();
  U64 activeTitle = 0;
  uint32_t activeSession = 0;
  struct EventLine {
    std::string label, burst;
    int top, height;
    bool date;
  };
  std::vector<EventLine> eventLines;
  void prepareEvents();
  void drawEvents();
  time_t date = 0;
  unsigned rev = 0, lastProgress = 0;
  std::vector<std::pair<Title, Stats>> rows;
  std::vector<uint32_t> sessionRows;
  std::shared_ptr<const Index> idx;
  std::vector<U64> edges, bars;
  U64 from = 0, to = 0, total = 0;
  std::string periodLabel;
  std::map<std::string, std::string> english, strings;
  std::vector<std::string> languageNames, languageFiles;
  struct Palette {
    Rgba accent, bg, alt, text, muted, line, focus, highlight;
    Rgba fg{};
  };
  Palette colors;
  std::map<std::string, Rgba> custom;
  std::vector<uint16_t> background;
  bool backgroundRead = false;
  struct Modal {
    std::string title;
    std::vector<std::string> options;
    int selected = 0;
    int bodyOffset = 0;
    int current = -1;
    std::function<void(int)> chosen;
    std::string body;
  };
  std::unique_ptr<Modal> modal;
  std::string toast;
  U64 toastUntil = 0;
  std::thread job;
  std::atomic<bool> busy{false}, jobDone{false};
  std::string jobResult, jobHeading;
  unsigned jobProgress = 0;
  Data::OperationPhase jobPhase = Data::OperationPhase::None;
  struct Hit {
    int x, y, w, h;
    std::function<void()> action;
  };
  std::vector<Hit> hits;
  int touchY = 0, touchStart = 0;
  bool touching = false, dragged = false;
  void loadLanguage();
  std::string tr(const std::string &key, const std::string &fallback = "");
  std::string subst(std::string s, const std::string &key,
                    const std::string &v);
  std::string duration(U64 seconds,
                       const std::string &prefix = "common.playtime");
  std::string dateString(U64 timestamp, bool clock = false);
  std::string dateTemplate(const std::string &pattern, const tm &date);
  std::string lastPlayed(U64 timestamp);
  UserId uid() const;
  void palette();
  void backgroundLoad();
  void change(Screen s);
  void rebuild();
  void makePeriod();
  void shiftDate(int n);
  void switchPeriod(int next);
  std::string statusText(const std::string &status);
  void text(const std::string &s, int x, int y, int px, Rgba c, int max = 0);
  void center(const std::string &s, int x, int y, int px, Rgba c);
  void line(int x, int y, int w);
  void focus(int x, int y, int w, int h);
  void image(const std::shared_ptr<Image> &im, int x, int y, int size);
  void addHit(int x, int y, int w, int h, std::function<void()> f);
  void draw();
  void drawHeader();
  void drawMenu();
  void drawGraph(int x, int y, int w);
  void drawRows();
  void drawDetails();
  void drawSettings();
  void settingsLayout();
  std::vector<int> settingsTops;
  std::vector<std::vector<std::string>> settingsHints;
  std::vector<std::pair<int, std::string>> settingsSections;
  int settingsEnd = 0;
  void drawUsers();
  void drawModal();
  void footer();
  void drawOption(int index, const std::string &name, const std::string &value,
                  const std::string &hint = "");
  int itemCount() const;
  int itemTop(int n) const;
  int itemHeight(int n) const;
  int contentHeight() const;
  void ensureVisible();
  void activate();
  void input(U64 down);
  void showModal(const std::string &title, const std::vector<std::string> &opts,
                 std::function<void(int)> fn, int selected = -1);
  void message(const std::string &s);
  void notify(const std::string &s);
  void save();
  void setting(int n);
  void launchJob(int type);
  void forwarder();
  void editAdjustment(U64 tid);
  struct TimeEdit {
    U64 title;
    int field;
    int64_t hours;
    int minutes, seconds;
  };
  std::unique_ptr<TimeEdit> timeEdit;
  std::set<U64> hiddenDraft;
  std::map<Key, int64_t> adjustmentDraft;
  bool toolsPanel = false;
  void finishTools(bool apply);
  void drawTools();
  void timeInput(U64 down);
  void adjustTimeField(int delta);
  void drawTimePicker();
  void editColor(int n);
  void drawCustom();
  void drawSwatch(int x, int y, int size, Rgba color);
  std::string colorLabel(int n);
  struct ColorEdit {
    int index, field;
    Rgba value;
  };
  std::unique_ptr<ColorEdit> colorEdit;
  std::map<std::string, Rgba> themeBackup;
  bool themeEditing = false, backgroundBackup = false;
  void beginCustom();
  void finishCustom(bool apply);
  bool writeTheme();
  void loadPreset(bool light);
  void colorInput(U64 down);
  void drawColorPicker();
  void adjustColor(int delta);
  void pickerFooter(bool color);
  struct DateEdit {
    int year, month, day, field;
  };
  std::unique_ptr<DateEdit> dateEdit;
  void datePicker();
  void drawDatePicker();
  void dateInput(U64 down);
  void adjustDateField(int delta);
  void acceptDate();

public:
  ~App();
  bool init();
  void run();
};
} // namespace lean
