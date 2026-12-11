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
std::shared_ptr<Image> decodeImage(const uint8_t *data, size_t size, int target = 110);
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
    void load();
    bool save();
    int64_t adjusted(U64 n, UserId u, U64 title) const;
};
bool atomicWrite(const std::string &path, const std::string &bytes);
bool exists(const std::string &path);
bool copyFile(const std::string &from, const std::string &to);
class Data {
    friend struct HostFixture;
    std::mutex mutex;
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
    std::shared_ptr<const Index> index;
    std::shared_ptr<const Index> nativeIndex;
    void run();
    void metadata(U64 id, bool withIcon);
    bool readPdm(Index &idx);
    bool readImport(Index &idx, const char *name, std::map<U64, std::string> *names = nullptr);
    void commitNames(const std::map<U64, std::string> &names);

  public:
    enum class Stage { ReadingNative, NativeIndex, ReadingImport, Finalizing, Ready };
    std::atomic<Stage> stage{Stage::ReadingNative};
    std::vector<User> users;
    std::atomic<unsigned> revision{0}, progress{0}, operationProgress{0};
    std::atomic<bool> loaded{false};
    std::string error; // guarded by mutex
    ~Data();
    void start();
    void shutdown();
    std::vector<Title> titleList();
    Title title(U64 id);
    std::shared_ptr<Image> icon(U64 id);
    void request(U64 id);
    std::shared_ptr<const Index> snapshot();
    std::string errorText();
    bool exportJson(std::string &err);
    bool importJson(std::string &err);
    bool deleteImport(std::string &err);
};
} // namespace lean
