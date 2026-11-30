#pragma once

#include <cstddef>
#include <string>

#include "ds/dynamic_array.h"

namespace uc {
namespace v5 {

// 轻量 JSON 值：供 v5 城市包读写与 sidecar 协议使用。
// 只实现项目需要的能力（对象、数组、字符串、数字、布尔、null）。
enum class JsonType {
    Null,
    Bool,
    Number,
    String,
    Array,
    Object,
};

struct JsonValue;

struct JsonMember {
    std::string key;
    JsonValue* value = nullptr;

    JsonMember() = default;
    JsonMember(const std::string& keyValue, JsonValue* valuePtr)
        : key(keyValue), value(valuePtr) {}
    JsonMember(const JsonMember& other);
    JsonMember(JsonMember&& other) noexcept;
    JsonMember& operator=(const JsonMember& other);
    JsonMember& operator=(JsonMember&& other) noexcept;
    ~JsonMember();

    void reset();
};

struct JsonValue {
    JsonType type = JsonType::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    DynamicArray<JsonValue*> array;
    DynamicArray<JsonMember> object;

    JsonValue() = default;
    JsonValue(const JsonValue& other);
    JsonValue(JsonValue&& other) noexcept;
    JsonValue& operator=(const JsonValue& other);
    JsonValue& operator=(JsonValue&& other) noexcept;
    ~JsonValue();

    void reset();
    void clear();

    static JsonValue null();
    static JsonValue makeBool(bool value);
    static JsonValue makeNumber(double value);
    static JsonValue makeString(const std::string& value);
    static JsonValue makeArray();
    static JsonValue makeObject();

    bool isNull() const { return type == JsonType::Null; }
    bool isObject() const { return type == JsonType::Object; }
    bool isArray() const { return type == JsonType::Array; }
    bool isString() const { return type == JsonType::String; }
    bool isNumber() const { return type == JsonType::Number; }
    bool isBool() const { return type == JsonType::Bool; }

    // 对象成员访问；不存在返回 nullptr。
    const JsonValue* find(const std::string& key) const;
    JsonValue* find(const std::string& key);

    std::string stringOr(const std::string& fallback) const;
    double numberOr(double fallback) const;
    bool boolOr(bool fallback) const;

    void set(const std::string& key, JsonValue* value);
    void set(const std::string& key, JsonValue value);
    void push(JsonValue* value);
    void push(JsonValue value);

    // 深度优先释放动态分配的成员值。
    void releaseChildren();
};

// 解析 JSON 文本；失败时返回 false 并写入错误信息。
bool parseJson(const std::string& text, JsonValue* out, std::string* error);

// 序列化；compact=false 时输出带缩进的可读格式。
std::string jsonToString(const JsonValue& value, bool compact = true);

// 字符串转义工具（供手写 JSON 输出复用）。
std::string jsonEscape(const std::string& text);

}  // namespace v5
}  // namespace uc
