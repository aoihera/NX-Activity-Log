#include "core/json.h"

#include <cstdlib>
#include <cstring>

namespace cmx {

namespace {
constexpr int kMaxDepth = 64;

void appendUtf8(std::string &out, uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

int hexDigit(int c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}
} // namespace

const JsonValue *JsonValue::get(const char *key) const {
    if (type != Type::Object)
        return nullptr;
    for (const auto &member : object) {
        if (member.first == key)
            return &member.second;
    }
    return nullptr;
}

// ---------------------------------------------------------------------------
// Source

bool JsonParser::Source::fill() {
    if (eof_)
        return false;
    if (text_) {
        const size_t left = text_->size() - textPos_;
        len_ = left < sizeof buf_ ? left : sizeof buf_;
        std::memcpy(buf_, text_->data() + textPos_, len_);
        textPos_ += len_;
    } else {
        len_ = std::fread(buf_, 1, sizeof buf_, file_);
    }
    pos_ = 0;
    if (len_ == 0) {
        eof_ = true;
        return false;
    }
    return true;
}

int JsonParser::Source::peek() {
    if (pos_ >= len_ && !fill())
        return EOF;
    return static_cast<unsigned char>(buf_[pos_]);
}

int JsonParser::Source::get() {
    int c = peek();
    if (c != EOF)
        ++pos_;
    return c;
}

// ---------------------------------------------------------------------------
// Parser

JsonParser::JsonParser(FILE *file) : src_(file) {}

JsonParser::JsonParser(const std::string &text) : src_(text) {}

bool JsonParser::fail(const char *message) {
    if (error_.empty())
        error_ = message;
    return false;
}

void JsonParser::skipWhitespace() {
    for (;;) {
        int c = src_.peek();
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            src_.get();
        } else {
            return;
        }
    }
}

bool JsonParser::parseHex4(uint32_t &out) {
    out = 0;
    for (int i = 0; i < 4; ++i) {
        int d = hexDigit(src_.get());
        if (d < 0)
            return false;
        out = (out << 4) | static_cast<uint32_t>(d);
    }
    return true;
}

bool JsonParser::parseString(std::string &out) {
    out.clear();
    skipWhitespace();
    if (src_.get() != '"')
        return fail("expected string");
    for (;;) {
        int c = src_.get();
        if (c == EOF)
            return fail("unterminated string");
        if (c == '"')
            return true;
        if (c != '\\') {
            out += static_cast<char>(c);
            continue;
        }
        int e = src_.get();
        switch (e) {
        case '"':
            out += '"';
            break;
        case '\\':
            out += '\\';
            break;
        case '/':
            out += '/';
            break;
        case 'b':
            out += '\b';
            break;
        case 'f':
            out += '\f';
            break;
        case 'n':
            out += '\n';
            break;
        case 'r':
            out += '\r';
            break;
        case 't':
            out += '\t';
            break;
        case 'u': {
            uint32_t cp = 0;
            if (!parseHex4(cp))
                return fail("bad \\u escape");
            if (cp >= 0xD800 && cp <= 0xDBFF) {
                uint32_t low = 0;
                if (src_.get() != '\\' || src_.get() != 'u' || !parseHex4(low) || low < 0xDC00 ||
                    low > 0xDFFF) {
                    return fail("bad surrogate pair");
                }
                cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
            }
            appendUtf8(out, cp);
            break;
        }
        default:
            return fail("bad escape");
        }
    }
}

bool JsonParser::parseNumber(double &out, std::string *raw) {
    std::string text;
    for (;;) {
        int c = src_.peek();
        if ((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.' || c == 'e' || c == 'E') {
            text += static_cast<char>(src_.get());
        } else {
            break;
        }
    }
    // Validate JSON's grammar instead of accepting strtod extensions (01, 1., nan, ...).
    size_t i = 0;
    if (i < text.size() && text[i] == '-')
        ++i;
    if (i >= text.size())
        return fail("bad number");
    if (text[i] == '0')
        ++i;
    else {
        if (text[i] < '1' || text[i] > '9')
            return fail("bad number");
        while (i < text.size() && text[i] >= '0' && text[i] <= '9')
            ++i;
    }
    if (i < text.size() && text[i] == '.') {
        ++i;
        auto start = i;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9')
            ++i;
        if (i == start)
            return fail("bad fraction");
    }
    if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
        ++i;
        if (i < text.size() && (text[i] == '+' || text[i] == '-'))
            ++i;
        auto start = i;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9')
            ++i;
        if (i == start)
            return fail("bad exponent");
    }
    if (i != text.size())
        return fail("bad number");
    char *end = nullptr;
    out = std::strtod(text.c_str(), &end);
    if (!end || *end)
        return fail("invalid number");
    if (raw)
        *raw = text;
    return true;
}

bool JsonParser::parseLiteral(const char *literal) {
    for (const char *p = literal; *p; ++p) {
        if (src_.get() != static_cast<unsigned char>(*p))
            return fail("bad literal");
    }
    return true;
}

bool JsonParser::complete() {
    skipWhitespace();
    return src_.peek() == EOF || fail("trailing data");
}

bool JsonParser::parseValue(JsonValue &out) {
    return parseValueDepth(out, 0);
}

bool JsonParser::parseValueDepth(JsonValue &out, int depth) {
    if (depth > kMaxDepth)
        return fail("nesting too deep");
    skipWhitespace();
    int c = src_.peek();
    switch (c) {
    case '{': {
        src_.get();
        out.type = JsonValue::Type::Object;
        out.object.clear();
        skipWhitespace();
        if (src_.peek() == '}') {
            src_.get();
            return true;
        }
        for (;;) {
            std::string key;
            if (!parseString(key))
                return false;
            skipWhitespace();
            if (src_.get() != ':')
                return fail("expected ':'");
            out.object.emplace_back();
            out.object.back().first = std::move(key);
            if (!parseValueDepth(out.object.back().second, depth + 1))
                return false;
            skipWhitespace();
            int sep = src_.get();
            if (sep == ',')
                continue;
            if (sep == '}')
                return true;
            return fail("expected ',' or '}'");
        }
    }
    case '[': {
        src_.get();
        out.type = JsonValue::Type::Array;
        out.array.clear();
        skipWhitespace();
        if (src_.peek() == ']') {
            src_.get();
            return true;
        }
        for (;;) {
            out.array.emplace_back();
            if (!parseValueDepth(out.array.back(), depth + 1))
                return false;
            skipWhitespace();
            int sep = src_.get();
            if (sep == ',')
                continue;
            if (sep == ']')
                return true;
            return fail("expected ',' or ']'");
        }
    }
    case '"':
        out.type = JsonValue::Type::String;
        return parseString(out.string);
    case 't':
        out.type = JsonValue::Type::Bool;
        out.boolean = true;
        return parseLiteral("true");
    case 'f':
        out.type = JsonValue::Type::Bool;
        out.boolean = false;
        return parseLiteral("false");
    case 'n':
        out.type = JsonValue::Type::Null;
        return parseLiteral("null");
    default:
        if (c == '-' || (c >= '0' && c <= '9')) {
            out.type = JsonValue::Type::Number;
            return parseNumber(out.number, &out.numberText);
        }
        return fail("unexpected character");
    }
}

bool JsonParser::skipValue() {
    return skipValueDepth(0);
}

bool JsonParser::skipValueDepth(int depth) {
    if (depth > kMaxDepth)
        return fail("nesting too deep");
    skipWhitespace();
    int c = src_.peek();
    if (c == '{') {
        src_.get();
        skipWhitespace();
        if (src_.peek() == '}') {
            src_.get();
            return true;
        }
        for (;;) {
            std::string key;
            if (!parseString(key))
                return false;
            skipWhitespace();
            if (src_.get() != ':')
                return fail("expected ':'");
            if (!skipValueDepth(depth + 1))
                return false;
            skipWhitespace();
            int sep = src_.get();
            if (sep == ',')
                continue;
            if (sep == '}')
                return true;
            return fail("expected ',' or '}'");
        }
    }
    if (c == '[') {
        src_.get();
        skipWhitespace();
        if (src_.peek() == ']') {
            src_.get();
            return true;
        }
        for (;;) {
            if (!skipValueDepth(depth + 1))
                return false;
            skipWhitespace();
            int sep = src_.get();
            if (sep == ',')
                continue;
            if (sep == ']')
                return true;
            return fail("expected ',' or ']'");
        }
    }
    if (c == '"') {
        // Scan without building the string.
        src_.get();
        for (;;) {
            int ch = src_.get();
            if (ch == EOF)
                return fail("unterminated string");
            if (ch == '\\') {
                if (src_.get() == EOF)
                    return fail("unterminated string");
            } else if (ch == '"') {
                return true;
            }
        }
    }
    if (c == 't')
        return parseLiteral("true");
    if (c == 'f')
        return parseLiteral("false");
    if (c == 'n')
        return parseLiteral("null");
    if (c == '-' || (c >= '0' && c <= '9')) {
        double ignored;
        return parseNumber(ignored);
    }
    return fail("unexpected character");
}

bool JsonParser::forEachMember(const std::function<bool(const std::string &key)> &onMember) {
    skipWhitespace();
    if (src_.get() != '{')
        return fail("expected object");
    skipWhitespace();
    if (src_.peek() == '}') {
        src_.get();
        return true;
    }
    for (;;) {
        std::string key;
        if (!parseString(key))
            return false;
        skipWhitespace();
        if (src_.get() != ':')
            return fail("expected ':'");
        if (!onMember(key))
            return error_.empty() ? fail("member handler failed") : false;
        skipWhitespace();
        int sep = src_.get();
        if (sep == ',')
            continue;
        if (sep == '}')
            return true;
        return fail("expected ',' or '}'");
    }
}

bool JsonParser::forEachElement(const std::function<bool()> &handler) {
    skipWhitespace();
    if (src_.get() != '[')
        return fail("expected array");
    skipWhitespace();
    if (src_.peek() == ']') {
        src_.get();
        return true;
    }
    for (;;) {
        if (!handler())
            return false;
        skipWhitespace();
        int c = src_.get();
        if (c == ']')
            return true;
        if (c != ',')
            return fail("expected comma");
    }
}

} // namespace cmx
