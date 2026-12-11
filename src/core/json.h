// Minimal JSON reader built for the database files.
//
// versions.json is ~3.5 MB and cheat files can reach ~0.9 MB, so the reader works
// straight off a FILE* and lets callers either parse a member into a small DOM
// or skip it without allocating. Only the members that are needed are kept.
#pragma once

#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace cmx {

struct JsonValue {
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string numberText;
    std::string string;
    std::vector<JsonValue> array;
    std::vector<std::pair<std::string, JsonValue>> object;

    const JsonValue *get(const char *key) const;
};

class JsonParser {
  public:
    explicit JsonParser(FILE *file);
    // Parses text already in memory. The string must outlive the parser.
    explicit JsonParser(const std::string &text);

    // Parses one complete value into out.
    bool parseValue(JsonValue &out);
    // Consumes one complete value without keeping it.
    bool skipValue();
    bool complete();
    bool forEachElement(const std::function<bool()> &handler);
    // Reads an object. For each member the callback is given the key and MUST consume
    // the member's value (parseValue or skipValue) before returning true.
    bool forEachMember(const std::function<bool(const std::string &key)> &onMember);

    const std::string &error() const {
        return error_;
    }

  private:
    class Source {
      public:
        explicit Source(FILE *file) : file_(file) {}
        explicit Source(const std::string &text) : text_(&text) {}
        int peek();
        int get();

      private:
        bool fill();
        FILE *file_ = nullptr;
        const std::string *text_ = nullptr; // used instead of file_ when parsing text in memory
        size_t textPos_ = 0;
        char buf_[4096];
        size_t pos_ = 0;
        size_t len_ = 0;
        bool eof_ = false;
    };

    bool parseValueDepth(JsonValue &out, int depth);
    bool skipValueDepth(int depth);
    bool parseString(std::string &out);
    bool parseHex4(uint32_t &out);
    bool parseNumber(double &out, std::string *raw = nullptr);
    bool parseLiteral(const char *literal);
    void skipWhitespace();
    bool fail(const char *message);

    Source src_;
    std::string error_;
};

} // namespace cmx
