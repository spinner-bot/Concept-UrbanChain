// ============================================================================
// [L1] 文件：v5/json.cpp
// 模块：v5 · 轻量 JSON 实现
// 职责：实现 JsonMember / JsonValue 的拷贝、移动、析构与所有权管理；
//       递归下降解析器 Parser；JSON 序列化与字符串转义。
// 依赖：v5/json.h；标准库 <cmath>/<cstdio>/<cstdlib>/<cstring>/<limits>。
// 关系：package.cpp 调用 parseJson/jsonToString 处理 cuc5 负载；
//       解析结果以 JsonValue 树交给上层按字段读取。
// 关键概念：
//   - 递归下降解析：每个非终结符对应一个 parseXxx 函数；
//   - 嵌套深度上限 256，防止恶意输入把递归栈打爆；
//   - \u 转义支持 UTF-16 代理对，输出统一编码成 UTF-8；
//   - JsonValue 树由父节点拥有子节点，拷贝深拷贝、移动转移所有权；
//   - 序列化是迭代式字符串拼接，按 compact 决定是否缩进。
// 相关文档：docs/答辩/软件架构说明书.html
// ============================================================================

// [L4] 本文件实现 json.h 中声明的类型与函数。
#include "v5/json.h"

// [L4] <cmath>：std::isfinite 校验数字、std::floor/std::fabs 判断整数格式。
#include <cmath>
// [L4] <cstdio>：std::snprintf 把 double 格式化成 JSON 数字文本。
#include <cstdio>
// [L4] <cstdlib>：std::strtod 把数字 token 转成 double，并用 end 指针校验整段消费。
#include <cstdlib>
// [L4] <cstring>：std::memcpy / std::strlen 等 C 字符串工具。
#include <cstring>
// [L4] <limits>：max_digits10 决定 double 的“可往返”序列化精度。
#include <limits>

// [L4] namespace uc：项目统一命名空间。
namespace uc {
// [L4] namespace v5：v5 城市包格式所在子命名空间。
namespace v5 {
// [L4] 匿名命名空间：下面的辅助函数只在本 .cpp 内有链接，
//      不会污染 uc::v5 的公开符号，也不会和别的文件重名。
namespace {

// [L3] appendUtf8：把一个 Unicode 码点按 UTF-8 编码追加到 out 末尾。
// 参数：code 码点（非负）；out 输出字符串（可增长）。
// 返回：无。副作用：向 out 追加 1~4 个字节。复杂度 O(1)。
// [L4] 按码点范围选择 1/2/3/4 字节模板；每字节高位是指定的 UTF-8 前缀，
//      低 6 位用 (code >> n) & 0x3f 取负载，& 运算用来截取 6 个比特。
// [L4] static_cast<char> 把整数低 8 位当作一个字节写入 std::string。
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

// [L5] appendUtf8 小结：只负责“码点 -> UTF-8 字节”，不做合法性校验；
// 调用方（parseString）保证码点来自 \uXXXX 或代理对合并结果。

// [L3] isHex：判断字符是否是十六进制数字（0-9/a-f/A-F）。
// 返回：是返回 true，否则 false。复杂度 O(1)。
bool isHex(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

// [L3] hexValue：把一个十六进制字符转成 0~15 的数值。
// 前提：只对 isHex 返回 true 的字符调用，否则结果无意义。
// 复杂度 O(1)。返回：int（未用无符号，便于参与 code = code*16 + 值 的累加）。
int hexValue(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    return c - 'A' + 10;
}

// [L2] Parser：一次性的递归下降 JSON 解析器。
// 成员变量表：
//   text_     输入的只读引用（const std::string&）；Parser 不拥有它，
//             必须保证解析期间调用方的字符串一直存活；
//   position_ 当前扫描下标，范围 0..text_.size()；
//   error_    第一条错误信息（含偏移量），只在失败时非空。
// 不变量：position_ 不会越过 text_.size()；fail() 只记录第一个错误。
// 生命周期：在 parseJson 的栈上局部创建，用完即销毁，不持有堆资源。
class Parser {
public:
    // [L4] explicit：禁止从 std::string 隐式构造 Parser，避免意外的类型转换。
    // [L4] text_(text) 用成员初始化列表绑定只读引用，不复制输入文本。
    explicit Parser(const std::string& text) : text_(text) {}

    // [L3] parse：解析入口。跳过前导空白 -> 解析一个值 -> 确认没有多余字符。
    // 参数：out 输出 JsonValue（非空）；error 错误输出指针，可为 nullptr。
    // 返回：成功 true；失败 false 且 *error（若非空）写入原因。
    // [L4] error != nullptr 是“可选输出参数”写法：调用方不关心错误时可传空指针，
    //      函数内部每次写 *error 前都必须判空，避免解引用空指针。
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
    // [L3] fail：记录第一条错误并返回 false，便于在解析函数里写 return fail("...")。
    // [L4] error_.empty() 保证只保留最先出现的错误；后续错误不会覆盖它。
    //      std::to_string(position_) 把当前偏移转成文本，方便定位坏输入。
    bool fail(const char* message) {
        if (error_.empty()) {
            error_ = std::string(message) + " at offset " + std::to_string(position_);
        }
        return false;
    }

    // [L5] fail 小结：它只是“设置错误 + 返回 false”的语法糖，不抛异常，
    // 上层用返回值传播失败，整个解析过程不依赖异常控制流。

    // [L3] skipWhitespace：跳过 JSON 允许的空白字符（空格、\t、\n、\r）。
    // 返回：无。副作用：推进 position_。复杂度与连续空白数成正比。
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

    // [L3] consume：尝试从当前位置匹配一个固定字面量（如 true/false/null）。
    // 返回：匹配则推进 position_ 并返回 true，否则不动并返回 false。
    // [L4] text_.compare(位置, 长度, 字面量) 在越界或不等时返回非 0；
    //      std::strlen 求字面量长度（这些字面量是 C 字符串）。
    bool consume(const char* literal) {
        const std::size_t length = std::strlen(literal);
        if (text_.compare(position_, length, literal) != 0) {
            return false;
        }
        position_ += length;
        return true;
    }

    // [L3] parseValue：根据首字符分派到对象/数组/字符串/字面量/数字解析。
    // 参数：out 接收解析结果；depth 当前嵌套深度（根为 0）。
    // 返回：成功 true，失败 false（error_ 已记录原因）。
    // [L4] depth > 256 直接失败：递归下降每层都占调用栈，恶意深层输入可能栈溢出。
    // [L4] 先检查 position_ >= text_.size()，避免越界访问 text_[position_]。
    // [L4] 其余情况兜底交给 parseNumber；数字是唯一没有单独首字符分支的类型。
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

// [L5] parseValue 小结：它只做分派，真正的语法规则在各 parseXxx 里；
// 深度检查放在最前面，保证任何分支都不会无限递归。

    // [L3] parseObject：解析 {...} 对象。
    // 流程：吃掉 '{' -> 循环解析 "键" : 值 -> 用 ',' 或 '}' 决定继续/结束。
    // 返回：成功 true，失败 false。副作用：向 out->object 追加成员。
    // [L4] new JsonValue() 在堆上分配子值；成功时把所有权交给
    //      out->object 里的 JsonMember；失败时先 delete 再返回，避免泄漏。
    // [L4] JsonMember(key, value) 是临时对象，push_back 时走移动构造把指针搬进数组。
    // 注意：本实现不检查重复键，后出现的同名键会作为另一个成员保留。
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

    // [L5] parseObject 小结：对象是“零个或多个键值对”；空对象 {} 被单独快捷返回。
    // 所有错误路径都保证已分配的子 value 被释放，不留悬空/泄漏。

    // [L3] parseArray：解析 [...] 数组。
    // 流程：吃掉 '[' -> 循环 parseValue -> 用 ',' 或 ']' 决定继续/结束。
    // 返回：成功 true，失败 false。副作用：向 out->array 追加元素指针。
    // [L4] 每个元素 new JsonValue()，成功后所有权交给 out->array；失败 delete。
    // [L4] 空数组 [] 在进入循环前直接返回，避免把 ']' 误当元素开头。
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

    // [L5] parseArray 小结：数组元素类型可以任意混合（JSON 允许），本实现照单全收。

    // [L3] parseString：解析带双引号的 JSON 字符串。
    // 参数：out 输出字符串（会先被 clear）。返回：成功 true，失败 false。
    // 支持：\" \\ \/ \b \f \n \r \t 以及 \uXXXX（含 UTF-16 代理对）。
    // [L4] position_ + 4 > text_.size() 先做边界检查，保证读 4 个十六进制位不越界。
    // [L4] 代理对合并公式：code = 0x10000 + ((high-0xd800)<<10) + (low-0xdc00)，
    //      把两个 UTF-16 码元合成一个大于 0xFFFF 的 Unicode 码点。
    // [L4] 高位代理范围 0xD800-0xDBFF，低位代理范围 0xDC00-0xDFFF；
    //      只有成对出现才合并，否则按普通码点输出。
    // [L4] 最后统一 appendUtf8，把码点编码成 UTF-8 字节。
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

    // [L5] parseString 小结：输入是 UTF-8/转义混合文本，输出统一为 UTF-8 字节串；
    // 非法转义一律失败，不做宽松容错。

    // [L3] parseNumber：解析 JSON 数字（整数/小数/指数）。
    // 流程：先贪婪扫描数字相关字符，再把 token 交给 strtod 转 double。
    // 返回：成功 true，失败 false。副作用：写 out->type/number。
    // [L4] 先手动吃掉可选的 '-'，再扫描 0-9 . e E + -；
    //      这种扫描比严格 JSON 语法宽松，但随后由 strtod 严格校验。
    // [L4] strtod 的 end 指针必须指向 token 末尾（*end == '\0'），
    //      否则说明 token 里有 strtod 不接受的字符；isfinite 拒绝 inf/nan。
    // [L4] token 用 substr 复制出来，保证是独立以 '\0' 结尾的 C 字符串。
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

// [L5] parseNumber 小结：数字统一存成 double；是否整数由序列化阶段再判断。
// 超大/精度不足由 IEEE-754 double 决定，本实现不提供任意精度整数。

// [L2] Parser 的私有成员表（实现细节，外部不可见）：
//   text_     输入文本的 const 引用，只读，生命周期由调用方保证；
//   position_ 扫描游标，初值 0；
//   error_    第一条错误信息。
    const std::string& text_;
    // [L4] std::size_t 表示下标/长度：无符号，能与 string::size() 直接比较；
    //      不要和 int 混用，否则有符号/无符号比较会产生警告或意外结果。
    std::size_t position_ = 0;
    std::string error_;
};

// [L3] writeEscaped：把字符串转义并加上双引号后追加到 out。
// 参数：out 输出缓冲；text 待转义内容（UTF-8）。返回：无。
// 副作用：out 末尾追加带引号的 JSON 字符串。
// [L4] for (char c : text) 是范围 for：逐个取出字节；c 是有符号 char，
//      所以比较 < 0x20 前先 static_cast<unsigned char>，避免负数被当成大数。
// [L4] 控制字符（<0x20）输出成 \u00xx，snprintf 的 %04x 补足 4 位十六进制。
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

// [L5] writeEscaped 小结：只保证 JSON 字符串语法正确，非 ASCII 字节原样输出
// （因为项目内部统一用 UTF-8，JSON 允许直接出现 UTF-8 字符）。

// [L3] writeValue：按 type 递归序列化一个 JsonValue 到 out。
// 参数：value 输入（const 引用，只读）；compact 是否紧凑；indent 当前缩进层数。
// 返回：无。副作用：向 out 追加文本。复杂度与树大小线性相关。
// [L4] Number 格式：若数值是整数且 |x|<1e15，用 "%.0f" 输出成不带小数点的整数；
//      否则先用 "%.10g" 尝试；若 strtod 解析回来与原值不相等，再用 max_digits10
//      重新格式化，保证 double 能精确往返。
// [L4] *value.array[i] / *value.object[i].value 解引用子指针；
//      这些指针按不变量非空，无需判空。
// [L4] 非紧凑模式用 out.append(n, ' ') 追加 n 个空格实现缩进；
//      static_cast<std::size_t>(indent + 2) 把 int 转成 append 要求的 size_t。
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

// [L5] writeValue 小结：序列化只读不改树；空数组/空对象输出 []/{}；
// 数字优先保持整数外观，必要时才用高精度，兼顾“紧凑存储”和“精确往返”。

// [L3] JsonMember 拷贝构造：深拷贝键和子值。
// [L4] other.value 为空时保持 nullptr；否则 new 一份 *other.value（递归深拷贝）。
//      这样两个 JsonMember 拥有彼此独立的子树，析构互不影响。
JsonMember::JsonMember(const JsonMember& other)
    : key(other.key), value(other.value == nullptr ? nullptr : new JsonValue(*other.value)) {}

// [L3] JsonMember 移动构造：转移 key 与 value 指针的所有权。
// [L4] noexcept 让标准容器在扩容时优先使用移动；函数内不会抛异常。
// [L4] 源对象 other.value 置 nullptr，防止它析构时把已搬走的指针再 delete。
JsonMember::JsonMember(JsonMember&& other) noexcept : key(std::move(other.key)), value(other.value) {
    other.value = nullptr;
}

// [L3] JsonMember 拷贝赋值：自赋值保护 + 拷贝后交换（copy-and-swap）。
// [L4] this != &other 防止 a = a 时先销毁自己的数据。
// [L4] 先构造副本 copy，再用 std::swap 交换，副本离开作用域时释放旧值；
//      这样异常安全，且不需要手写 delete。
JsonMember& JsonMember::operator=(const JsonMember& other) {
    if (this != &other) {
        JsonMember copy(other);
        std::swap(key, copy.key);
        std::swap(value, copy.value);
    }
    return *this;
}

// [L3] JsonMember 移动赋值：先释放自己的旧值，再接管 other 的指针。
// [L4] reset() 先 delete 当前 value；然后把 other.value 搬过来并置空源。
JsonMember& JsonMember::operator=(JsonMember&& other) noexcept {
    if (this != &other) {
        reset();
        key = std::move(other.key);
        value = other.value;
        other.value = nullptr;
    }
    return *this;
}

// [L3] 析构：调用 reset() 释放拥有的子值。RAII：对象销毁即释放资源。
JsonMember::~JsonMember() { reset(); }

// [L3] reset：delete value 并把指针置 nullptr。
// 副作用：释放子树；可重复调用（第二次 delete nullptr 是安全的空操作）。
void JsonMember::reset() {
    delete value;
    value = nullptr;
}

// [L3] JsonValue 拷贝构造：复用拷贝赋值完成深拷贝。
// [L4] *this = other 调用的是拷贝赋值（operator=(const JsonValue&)），
//      它会重建 array/object 的深拷贝；成员初始值先由默认构造给出。
JsonValue::JsonValue(const JsonValue& other) { *this = other; }

// [L3] JsonValue 移动构造：复用移动赋值，转移所有权并把源置空。
// [L4] noexcept：移动过程中不分配内存、不抛异常，容器扩容更高效。
JsonValue::JsonValue(JsonValue&& other) noexcept { *this = std::move(other); }

// [L3] 拷贝赋值：深拷贝整棵子树。
// 流程：先造一个空副本 copy，逐字段复制标量，对 array 逐元素 new 深拷贝，
//      再用移动赋值把 copy 搬进 *this（先释放旧数据）。
// [L4] other.array[i] 是 JsonValue*，new JsonValue(*ptr) 触发递归深拷贝。
// [L4] copy.object = other.object 依赖 DynamicArray<JsonMember> 的拷贝赋值，
//      其中 JsonMember 的拷贝构造会深拷贝各自的子值。
// [L4] 先写进临时 copy 再整体移动，保证异常安全：中途 new 失败时 *this 不被破坏。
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

// [L3] 移动赋值：释放自己的子节点后，接管 other 的容器与标量。
// [L4] releaseChildren() 先清空/delete 当前子树，避免旧数据泄漏。
// [L4] array/object 用 std::move 搬走 DynamicArray 的缓冲，不复制元素。
// [L4] 源对象被重置为 Null/默认值，保证它析构时不会释放已转移的资源。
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

// [L3] 析构：releaseChildren() 递归释放 array 子值和 object 成员值。
JsonValue::~JsonValue() { releaseChildren(); }

// [L3] releaseChildren：释放本值拥有的全部子节点。
// [L4] array 里存的是裸指针，必须逐个 delete；object 里存的是 JsonMember，
//      清空 object 时 DynamicArray 会析构每个成员，成员析构再 delete 各自 value，
//      所以 object 不需要手动 delete。
// [L4] 最后把 type 设为 Null，避免留下“类型说自己是数组但内容已空”的不一致状态。
void JsonValue::releaseChildren() {
    for (std::size_t i = 0; i < array.size(); ++i) {
        delete array[i];
    }
    array.clear();
    object.clear();
    type = JsonType::Null;
}

// [L5] releaseChildren/reset 小结：它们只清理孩子、不销毁对象本身；
// 析构、移动赋值、拷贝赋值前的清理都走这条路径，保证资源只释放一次。

// [L3] reset：公开的“清空成 Null”入口，等价于 releaseChildren。
void JsonValue::reset() {
    releaseChildren();
}

// [L3] 静态工厂实现：以下函数都构造一个局部 JsonValue，设置 type 与值后按值返回。
// 返回时通常触发移动（NRVO 也可能直接构造在调用方），不会深拷贝子树。
JsonValue JsonValue::null() { return JsonValue(); }

// [L3] null：返回 Null 值（等价于默认构造）。供调用方显式表示“空”。
JsonValue JsonValue::makeBool(bool value) {
    JsonValue result;
    result.type = JsonType::Bool;
    result.boolean = value;
    return result;
}

// [L3] makeBool / makeNumber / makeString：分别构造 Bool/Number/String 值。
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

// [L3] makeArray / makeObject：构造空的 Array/Object，之后用 push/set 填充。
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

// [L3] find（const）：在 Object 中按 key 线性查找，返回只读子指针。
// 返回：找到返回 JsonValue*（指向对象内部，调用方不得 delete）；否则 nullptr。
// 复杂度 O(成员数)。const 版本不修改对象。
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

// [L4] find（非 const）：逻辑同上，但返回可写指针；按对象是否 const 自动选重载。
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

// [L3] stringOr/numberOr/boolOr：类型匹配就返回真实值，否则返回 fallback。
// 目的：读取配置时少写分支；fallback 让缺失字段有默认行为。
std::string JsonValue::stringOr(const std::string& fallback) const {
    return type == JsonType::String ? string : fallback;
}

double JsonValue::numberOr(double fallback) const {
    return type == JsonType::Number ? number : fallback;
}

bool JsonValue::boolOr(bool fallback) const {
    return type == JsonType::Bool ? boolean : fallback;
}

// [L3] set(key, JsonValue*)：把子值挂到对象成员上并接管所有权。
// 规则：已存在同名键则 delete 旧 value 后替换（保持唯一）；否则追加新成员。
// 副作用：type 被设为 Object。调用方移交所有权后不得再 delete valuePtr。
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

// [L4] set(key, value) 按值版本：new 一份移动构造的副本交给指针版本，
//      调用方写完即可丢开临时对象，所有权已转移。
void JsonValue::set(const std::string& key, JsonValue value) {
    set(key, new JsonValue(std::move(value)));
}

// [L3] push(JsonValue*)：向数组末尾追加一个元素，接管所有权；type 设为 Array。
void JsonValue::push(JsonValue* valuePtr) {
    type = JsonType::Array;
    array.push_back(valuePtr);
}

// [L4] push(value) 按值版本：new 一份移动副本后交给指针版本管理。
void JsonValue::push(JsonValue value) { push(new JsonValue(std::move(value))); }

// [L3] parseJson：解析入口（json.h 声明）。out 为空直接失败；否则先清空 out，
// 再构造 Parser 并转发。返回解析是否成功；失败时 error（若非空）写入原因。
// [L4] out->reset() 很关键：保证失败或成功都不会把新旧两棵树混在一起。
// [L4] Parser parser(text) 里 text 是 const 引用，Parser 不复制文本；
//      text 是本函数的 const 引用参数，其生命周期覆盖整个 parse 调用。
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

// [L5] parseJson 小结：错误通过返回值 + 可选 error 输出传播，不抛异常；
// out 在成功时是一棵可独立使用的树，在失败时是 Null。

// [L3] jsonToString：创建输出缓冲，调用 writeValue 后按值返回文本。
std::string jsonToString(const JsonValue& value, bool compact) {
    std::string out;
    writeValue(out, value, compact, 0);
    return out;
}

// [L3] jsonEscape：创建输出缓冲，调用 writeEscaped 后返回带引号的转义字符串。
std::string jsonEscape(const std::string& text) {
    std::string out;
    writeEscaped(out, text);
    return out;
}

}  // namespace v5
}  // namespace uc
