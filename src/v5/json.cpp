#include "v5/json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace uc {
namespace v5 {
namespace {

void appendUtf8(std::string& out, unsigned int code) {
    if (code <= 0x7f) {
        out += static_cast<char>(code);
    } else if (code <= 0x7ff) {
        out += static_cast<char>(0xc0 | (code >> 6));
        out += static_cast<char>(0x80 | (code & 0x3f));
    } else if (code <= 0xffff) {
        out += static_cast<char>(0xe0 | (code >> 12));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
        out += static_cast<char>(0x80 | (code & 0x3f));
    } else {
        out += static_cast<char>(0xf0 | (code >> 18));
        out += static_cast<char>(0x80 | ((code >> 12) & 0x3f));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3f));
        out += static_cast<char>(0x80 | (code & 0x3f));
    }
}

bool isHex(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

int hexValue(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    return c - 'A' + 10;
}

class Parser {
public:
    explicit Parser(const std::string& text) : text_(text) {}

    bool parse(JsonValue* out, std::string* error) {
        skipWhitespace();
        if (!parseValue(out, 0)) {
            if (error != nullptr) {
                *error = error_;
            }
            return false;
        }
        skipWhitespace();
        if (position_ != text_.size()) {
            fail("unexpected trailing characters");
            if (error != nullptr) {
                *error = error_;
            }
            return false;
        }
        return true;
    }

private:
    bool fail(const char* message) {
        if (error_.empty()) {
            error_ = std::string(message) + " at offset " + std::to_string(position_);
        }
        return false;
    }

    void skipWhitespace() {
        while (position_ < text_.size()) {
            const char c = text_[position_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                ++position_;
            } else {
                break;
            }
        }
    }

    bool consume(const char* literal) {
        const std::size_t length = std::strlen(literal);
        if (text_.compare(position_, length, literal) != 0) {
            return false;
        }
        position_ += length;
        return true;
    }

    bool parseValue(JsonValue* out, int depth) {
        if (depth > 256) {
            return fail("nesting too deep");
        }
        skipWhitespace();
        if (position_ >= text_.size()) {
            return fail("unexpected end of input");
        }
        const char c = text_[position_];
        if (c == '{') {
            return parseObject(out, depth);
        }
        if (c == '[') {
            return parseArray(out, depth);
        }
        if (c == '"') {
            out->type = JsonType::String;
            return parseString(&out->string);
        }
        if (c == 't') {
            if (!consume("true")) {
                return fail("invalid literal");
            }
            out->type = JsonType::Bool;
            out->boolean = true;
            return true;
        }
        if (c == 'f') {
            if (!consume("false")) {
                return fail("invalid literal");
            }
            out->type = JsonType::Bool;
            out->boolean = false;
            return true;
        }
        if (c == 'n') {
            if (!consume("null")) {
                return fail("invalid literal");
            }
            out->type = JsonType::Null;
            return true;
        }
        return parseNumber(out);
    }

    bool parseObject(JsonValue* out, int depth) {
        ++position_;  // {
        out->type = JsonType::Object;
        skipWhitespace();
        if (position_ < text_.size() && text_[position_] == '}') {
            ++position_;
            return true;
        }
        while (true) {
            skipWhitespace();
            if (position_ >= text_.size() || text_[position_] != '"') {
                return fail("expected object key");
            }
            std::string key;
            if (!parseString(&key)) {
                return false;
            }
            skipWhitespace();
            if (position_ >= text_.size() || text_[position_] != ':') {
                return fail("expected ':'");
            }
            ++position_;
            JsonValue* value = new JsonValue();
            if (!parseValue(value, depth + 1)) {
                delete value;
                return false;
            }
            out->object.push_back(JsonMember(key, value));
            skipWhitespace();
            if (position_ >= text_.size()) {
                return fail("unterminated object");
            }
            if (text_[position_] == ',') {
                ++position_;
                continue;
            }
            if (text_[position_] == '}') {
                ++position_;
                return true;
            }
            return fail("expected ',' or '}'");
        }
    }

    bool parseArray(JsonValue* out, int depth) {
        ++position_;  // [
        out->type = JsonType::Array;
        skipWhitespace();
        if (position_ < text_.size() && text_[position_] == ']') {
            ++position_;
            return true;
        }
        while (true) {
            JsonValue* value = new JsonValue();
            if (!parseValue(value, depth + 1)) {
                delete value;
                return false;
            }
            out->array.push_back(value);
            skipWhitespace();
            if (position_ >= text_.size()) {
                return fail("unterminated array");
            }
            if (text_[position_] == ',') {
                ++position_;
                continue;
            }
            if (text_[position_] == ']') {
                ++position_;
                return true;
            }
            return fail("expected ',' or ']'");
        }
    }

    bool parseString(std::string* out) {
        ++position_;  // opening quote
        out->clear();
        while (position_ < text_.size()) {
            const char c = text_[position_++];
            if (c == '"') {
                return true;
            }
            if (c == '\\') {
                if (position_ >= text_.size()) {
                    return fail("unterminated escape");
                }
                const char escape = text_[position_++];
                switch (escape) {
                    case '"':
                        *out += '"';
                        break;
                    case '\\':
                        *out += '\\';
                        break;
                    case '/':
                        *out += '/';
                        break;
                    case 'b':
                        *out += '\b';
                        break;
                    case 'f':
                        *out += '\f';
                        break;
                    case 'n':
                        *out += '\n';
                        break;
                    case 'r':
                        *out += '\r';
                        break;
                    case 't':
                        *out += '\t';
                        break;
                    case 'u': {
                        if (position_ + 4 > text_.size()) {
                            return fail("invalid unicode escape");
                        }
                        unsigned int code = 0;
                        for (int i = 0; i < 4; ++i) {
                            const char digit = text_[position_ + static_cast<std::size_t>(i)];
                            if (!isHex(digit)) {
                                return fail("invalid unicode escape");
                            }
                            code = code * 16 + static_cast<unsigned int>(hexValue(digit));
                        }
                        position_ += 4;
                        if (code >= 0xd800 && code <= 0xdbff && position_ + 6 <= text_.size() &&
                            text_[position_] == '\\' && text_[position_ + 1] == 'u') {
                            unsigned int low = 0;
                            bool valid = true;
                            for (int i = 0; i < 4; ++i) {
                                const char digit = text_[position_ + 2 + static_cast<std::size_t>(i)];
                                if (!isHex(digit)) {
                                    valid = false;
                                    break;
                                }
                                low = low * 16 + static_cast<unsigned int>(hexValue(digit));
                            }
                            if (valid && low >= 0xdc00 && low <= 0xdfff) {
                                code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
                                position_ += 6;
                            }
                        }
                        appendUtf8(*out, code);
                        break;
                    }
                    default:
                        return fail("unknown escape");
                }
            } else {
                *out += c;
            }
        }
        return fail("unterminated string");
    }

    bool parseNumber(JsonValue* out) {
        const std::size_t start = position_;
        if (position_ < text_.size() && text_[position_] == '-') {
            ++position_;
        }
        while (position_ < text_.size() &&
               ((text_[position_] >= '0' && text_[position_] <= '9') || text_[position_] == '.' ||
                text_[position_] == 'e' || text_[position_] == 'E' || text_[position_] == '+' ||
                text_[position_] == '-')) {
            ++position_;
        }
        if (start == position_) {
            return fail("invalid number");
        }
        const std::string token = text_.substr(start, position_ - start);
        char* end = nullptr;
        const double value = std::strtod(token.c_str(), &end);
        if (end == nullptr || *end != '\0' || !std::isfinite(value)) {
            return fail("invalid number");
        }
        out->type = JsonType::Number;
        out->number = value;
        return true;
    }

    const std::string& text_;
    std::size_t position_ = 0;
    std::string error_;
};

void writeEscaped(std::string& out, const std::string& text) {
    out += '"';
    for (char c : text) {
        switch (c) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            case '\b':
                out += "\\b";
                break;
            case '\f':
                out += "\\f";
                break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buffer[8];
                    std::snprintf(buffer, sizeof(buffer), "\\u%04x",
                                  static_cast<unsigned int>(static_cast<unsigned char>(c)));
                    out += buffer;
                } else {
                    out += c;
                }
        }
    }
    out += '"';
}

void writeValue(std::string& out, const JsonValue& value, bool compact, int indent) {
    switch (value.type) {
        case JsonType::Null:
            out += "null";
            return;
        case JsonType::Bool:
            out += value.boolean ? "true" : "false";
            return;
        case JsonType::Number: {
            char buffer[64];
            if (value.number == std::floor(value.number) && std::fabs(value.number) < 1e15) {
                std::snprintf(buffer, sizeof(buffer), "%.0f", value.number);
            } else {
                std::snprintf(buffer, sizeof(buffer), "%.10g", value.number);
                // Keep compact existing records when possible, and round-trip longer fractions.
                if (std::strtod(buffer, nullptr) != value.number) {
                    std::snprintf(buffer, sizeof(buffer), "%.*g",
                                  std::numeric_limits<double>::max_digits10, value.number);
                }
            }
            out += buffer;
            return;
        }
        case JsonType::String:
            writeEscaped(out, value.string);
            return;
        case JsonType::Array: {
            if (value.array.empty()) {
                out += "[]";
                return;
            }
            out += '[';
            for (std::size_t i = 0; i < value.array.size(); ++i) {
                if (i > 0) {
                    out += ',';
                }
                if (!compact) {
                    out += '\n';
                    out.append(static_cast<std::size_t>(indent + 2), ' ');
                }
                writeValue(out, *value.array[i], compact, indent + 2);
            }
            if (!compact) {
                out += '\n';
                out.append(static_cast<std::size_t>(indent), ' ');
            }
            out += ']';
            return;
        }
        case JsonType::Object: {
            if (value.object.empty()) {
                out += "{}";
                return;
            }
            out += '{';
            for (std::size_t i = 0; i < value.object.size(); ++i) {
                if (i > 0) {
                    out += ',';
                }
                if (!compact) {
                    out += '\n';
                    out.append(static_cast<std::size_t>(indent + 2), ' ');
                }
                writeEscaped(out, value.object[i].key);
                out += ':';
                if (!compact) {
                    out += ' ';
                }
                writeValue(out, *value.object[i].value, compact, indent + 2);
            }
            if (!compact) {
                out += '\n';
                out.append(static_cast<std::size_t>(indent), ' ');
            }
            out += '}';
            return;
        }
    }
}

}  // namespace

JsonMember::JsonMember(const JsonMember& other)
    : key(other.key), value(other.value == nullptr ? nullptr : new JsonValue(*other.value)) {}

JsonMember::JsonMember(JsonMember&& other) noexcept : key(std::move(other.key)), value(other.value) {
    other.value = nullptr;
}

JsonMember& JsonMember::operator=(const JsonMember& other) {
    if (this != &other) {
        JsonMember copy(other);
        std::swap(key, copy.key);
        std::swap(value, copy.value);
    }
    return *this;
}

JsonMember& JsonMember::operator=(JsonMember&& other) noexcept {
    if (this != &other) {
        reset();
        key = std::move(other.key);
        value = other.value;
        other.value = nullptr;
    }
    return *this;
}

JsonMember::~JsonMember() { reset(); }

void JsonMember::reset() {
    delete value;
    value = nullptr;
}

JsonValue::JsonValue(const JsonValue& other) { *this = other; }

JsonValue::JsonValue(JsonValue&& other) noexcept { *this = std::move(other); }

JsonValue& JsonValue::operator=(const JsonValue& other) {
    if (this != &other) {
        JsonValue copy;
        copy.type = other.type;
        copy.boolean = other.boolean;
        copy.number = other.number;
        copy.string = other.string;
        for (std::size_t i = 0; i < other.array.size(); ++i) {
            copy.array.push_back(new JsonValue(*other.array[i]));
        }
        copy.object = other.object;
        *this = std::move(copy);
    }
    return *this;
}

JsonValue& JsonValue::operator=(JsonValue&& other) noexcept {
    if (this != &other) {
        releaseChildren();
        type = other.type;
        boolean = other.boolean;
        number = other.number;
        string = std::move(other.string);
        array = std::move(other.array);
        object = std::move(other.object);
        other.type = JsonType::Null;
        other.boolean = false;
        other.number = 0.0;
    }
    return *this;
}

JsonValue::~JsonValue() { releaseChildren(); }

void JsonValue::releaseChildren() {
    for (std::size_t i = 0; i < array.size(); ++i) {
        delete array[i];
    }
    array.clear();
    object.clear();
    type = JsonType::Null;
}

void JsonValue::reset() {
    releaseChildren();
}

JsonValue JsonValue::null() { return JsonValue(); }

JsonValue JsonValue::makeBool(bool value) {
    JsonValue result;
    result.type = JsonType::Bool;
    result.boolean = value;
    return result;
}

JsonValue JsonValue::makeNumber(double value) {
    JsonValue result;
    result.type = JsonType::Number;
    result.number = value;
    return result;
}

JsonValue JsonValue::makeString(const std::string& value) {
    JsonValue result;
    result.type = JsonType::String;
    result.string = value;
    return result;
}

JsonValue JsonValue::makeArray() {
    JsonValue result;
    result.type = JsonType::Array;
    return result;
}

JsonValue JsonValue::makeObject() {
    JsonValue result;
    result.type = JsonType::Object;
    return result;
}

const JsonValue* JsonValue::find(const std::string& key) const {
    if (type != JsonType::Object) {
        return nullptr;
    }
    for (std::size_t i = 0; i < object.size(); ++i) {
        if (object[i].key == key) {
            return object[i].value;
        }
    }
    return nullptr;
}

JsonValue* JsonValue::find(const std::string& key) {
    if (type != JsonType::Object) {
        return nullptr;
    }
    for (std::size_t i = 0; i < object.size(); ++i) {
        if (object[i].key == key) {
            return object[i].value;
        }
    }
    return nullptr;
}

std::string JsonValue::stringOr(const std::string& fallback) const {
    return type == JsonType::String ? string : fallback;
}

double JsonValue::numberOr(double fallback) const {
    return type == JsonType::Number ? number : fallback;
}

bool JsonValue::boolOr(bool fallback) const {
    return type == JsonType::Bool ? boolean : fallback;
}

void JsonValue::set(const std::string& key, JsonValue* valuePtr) {
    type = JsonType::Object;
    for (std::size_t i = 0; i < object.size(); ++i) {
        if (object[i].key == key) {
            delete object[i].value;
            object[i].value = valuePtr;
            return;
        }
    }
    object.push_back(JsonMember(key, valuePtr));
}

void JsonValue::set(const std::string& key, JsonValue value) {
    set(key, new JsonValue(std::move(value)));
}

void JsonValue::push(JsonValue* valuePtr) {
    type = JsonType::Array;
    array.push_back(valuePtr);
}

void JsonValue::push(JsonValue value) { push(new JsonValue(std::move(value))); }

bool parseJson(const std::string& text, JsonValue* out, std::string* error) {
    if (out == nullptr) {
        if (error != nullptr) {
            *error = "null output";
        }
        return false;
    }
    out->reset();
    Parser parser(text);
    return parser.parse(out, error);
}

std::string jsonToString(const JsonValue& value, bool compact) {
    std::string out;
    writeValue(out, value, compact, 0);
    return out;
}

std::string jsonEscape(const std::string& text) {
    std::string out;
    writeEscaped(out, text);
    return out;
}

}  // namespace v5
}  // namespace uc
