#pragma once
#include "core/model.h"
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <set>
#include <switch.h>
#include <thread>
namespace lean {
constexpr const char *Root = "sdmc:/switch/NX-Activity-Log/";
constexpr const char *ConfigRoot = "sdmc:/config/NX-Activity-Log/";
struct Image {
  int size = 0;
  std::vector<uint16_t> pixels;
  // Session-only display-size variant, never written to disk. UI-thread owned.
  int displaySize = 0;
  std::vector<uint16_t> displayPixels;
};
std::shared_ptr<Image> decodeImage(const uint8_t *data, size_t size,
                                   int target = 110);
struct User {
  UserId id;
  std::string name;
  std::shared_ptr<Image> icon;
};
struct Title {
  U64 id = 0;
  std::string name;
  bool installed = false, resolved = false;
};
struct Config {
  int theme = 0, screen = 0, sort = 6, view = 0, language = 0;
  int monthMinimum = 8;
  bool graph = true, h24 = false, background = false;
  std::map<std::string, std::string> ini;
  std::set<U64> hidden;
  std::map<Key, int64_t> adjustments;
  std::set<UserId> userlessUsers;
  void load();
  bool save();
  bool includesUserless(UserId user) const;
  void setIncludesUserless(UserId user, bool enabled);
  int64_t adjusted(U64 n, UserId u, U64 title) const;
};
bool atomicWrite(const std::string &path, const std::string &bytes);
bool exists(const std::string &path);
bool copyFile(const std::string &from, const std::string &to,
              std::atomic<unsigned> *progress = nullptr);
class Data {
  friend struct HostFixture;
  std::mutex mutex;
  std::mutex indexMutation;
  std::map<U64, Title> titles;
  struct IconEntry {
    std::shared_ptr<Image> image;
    U64 age;
  };
  std::map<U64, IconEntry> icons;
  std::deque<U64> requests;
  std::set<U64> queued;
  U64 age = 0;
  std::thread worker;
  std::atomic<bool> stop{false};
  bool extendedAtStartup =
      false; // Set before worker launch; never mutated concurrently.
  std::shared_ptr<const Index> index;
  std::shared_ptr<const Index> nativeIndex;
  std::shared_ptr<const Index> extendedIndex, totalsIndex;
  std::shared_ptr<Index>
      extendedNativeIndex; // Worker-only, frozen before view publication.
  std::atomic<unsigned> historyGeneration{0};
  std::map<U64, Stats> systemStats, userlessSystemStats;
  std::atomic<bool> allUsersRequested{false}, totalsRequested{false};
#ifndef __SWITCH__
  std::atomic<unsigned> importReads{0}; // Host-only regression instrumentation.
#endif
  void run();
  void metadata(U64 id, bool withIcon);
  bool readPdm(Index &idx);
  bool readPdmExtended(Index &idx);
  bool readImport(Index &idx, const char *name,
                  std::map<U64, std::string> *names = nullptr);
  void commitNames(const std::map<U64, std::string> &names);

public:
  enum class Stage {
    ReadingNative,
    NativeIndex,
    ReadingImport,
    Finalizing,
    Ready
  };
  // Explicit import only. Percentages describe the current measured phase,
  // not estimated overall elapsed time. Index/commit phases are indeterminate.
  enum class OperationPhase {
    None,
    PreparingImport,
    ReadingImport,
    MergingImport,
    IndexingImport,
    SavingImport,
    FinishingImport
  };

private:
  void setOperationPhase(OperationPhase phase);

public:
  std::atomic<OperationPhase> operationPhase{OperationPhase::None};
  std::atomic<Stage> stage{Stage::ReadingNative};
  std::vector<User> users;
  std::atomic<unsigned> revision{0}, progress{0}, operationProgress{0};
  std::atomic<bool> loaded{false};
  std::string error; // guarded by mutex
  ~Data();
  void start(bool extendedFirst = false);
  void shutdown();
  void requestAllUsers(bool withTotals = false) {
    if (withTotals)
      totalsRequested = true;
    allUsersRequested = true;
  }
  std::atomic<bool> allUsersStatsDone{false};
  std::atomic<unsigned> summaryRevision{0}, extendedReadProgress{0};
  std::atomic<unsigned> allUsersStatsFailed{0};
  std::map<U64, Stats> allUsersTotals(UserId view = AllUsers);
  static Stats mergeSystemTotals(Stats events, const Stats &system);
  std::vector<Title> titleList();
  Title title(U64 id);
  std::shared_ptr<Image> icon(U64 id);
  void request(U64 id);
  std::shared_ptr<const Index> snapshot(bool extended = false,
                                        bool withTotals = false);
  bool extendedReady(bool withSummaries, bool withTotals = false) const {
    if (withSummaries && !allUsersStatsDone.load())
      return false;
    auto ready = withTotals ? std::atomic_load(&totalsIndex)
                            : std::atomic_load(&extendedIndex);
    if (!ready)
      ready = std::atomic_load(&index);
    return ready && ready->aggregateEnabled;
  }
  std::string errorText();
  bool exportJson(std::string &err);
  bool importJson(std::string &err);
  bool deleteImport(std::string &err);
};
} // namespace lean
