// ============================================================================
// [L1] 文件：v5/json.h
// 模块：v5 · 城市包格式与 sidecar 协议
// 职责：声明一个轻量 JSON 值模型（JsonValue / JsonMember）以及解析、序列化、
//       字符串转义接口，供 v5 城市包读写与 sidecar 协议复用。
// 依赖：<cstddef>、<string>、ds/dynamic_array.h。
// 关系：json.cpp 实现这些声明；package.cpp 用 JsonValue 拼装 cuc5 负载，
//       city_io.cpp 负责把 manifest/map/network 文本与业务对象互转。
// 关键概念：
//   - JsonValue 用 type 标签区分 Null/Bool/Number/String/Array/Object；
//   - array 与 object 里的子值与成员是堆上的 JsonValue，所有权归父 JsonValue；
//   - 拷贝是深拷贝，移动是所有权转移，析构递归释放子树；
//   - 只覆盖项目用到的 JSON 子集，不是通用 JSON 库。
// 相关文档：docs/答辩/软件架构说明书.html
// ============================================================================

// [L4] #pragma once：头文件保护。同一编译单元里多次 include 时只展开一次，
//      避免 JsonValue / JsonMember 被重复定义。
#pragma once

// [L4] <cstddef> 提供 std::size_t：数组/对象长度与下标统一用它；它是无符号类型。
#include <cstddef>
// [L4] <string> 提供 std::string：键名、字符串值和错误信息都以 UTF-8 字节序列保存。
#include <string>

// [L4] ds/dynamic_array.h：JsonValue::array 与 JsonValue::object 用项目手写的
//      DynamicArray 存储，它负责扩容与元素生命周期（含移动/拷贝）。
#include "ds/dynamic_array.h"

// [L4] namespace uc：项目统一命名空间，避免与标准库或第三方库的符号重名。
namespace uc {
// [L4] namespace v5：v5 城市包格式（cuc5 系列）所在子命名空间，版本化隔离旧格式。
namespace v5 {

// 轻量 JSON 值：供 v5 城市包读写与 sidecar 协议使用。
// 只实现项目需要的能力（对象、数组、字符串、数字、布尔、null）。
// [L2] JsonType：JSON 值的类型标签。
// JsonValue 在任意时刻只表示其中一种；读取某个字段前应先看 type。
// [L4] enum class：强类型枚举，取值不会隐式转换成 int，也不会与其它枚举混用。
enum class JsonType {
    Null,
    Bool,
    Number,
    String,
    Array,
    Object,
};

// [L4] 前向声明：JsonMember 需要保存 JsonValue*，而 JsonValue 又包含
//      DynamicArray<JsonMember>，两者互相引用；先声明 JsonValue 这个名字，
//      之后才能定义 JsonMember。
struct JsonValue;

// [L2] JsonMember：对象（Object）数组里的一项，等于“键 + 拥有一个 JsonValue*”。
// 成员变量表：
//   key   成员名（JSON 对象的键），std::string 值语义，随 JsonMember 一起拷贝/移动；
//   value 指向堆上 JsonValue 的指针；本结构体拥有它，析构时负责 delete。
// 所有权：value 由 JsonMember 独占。拷贝构造会深拷贝 value 指向的子树；
//         移动构造把指针“搬走”并把源置为 nullptr，避免 double free。
// 不变量：value 为 nullptr（表示无值/已释放）或指向一个仍存活的 JsonValue。
// 生命周期：解析器把临时 JsonMember 放进 DynamicArray 时走移动构造，
//           临时对象析构时 value 已是 nullptr，不会误删。
struct JsonMember {
    // [L4] key 按值保存键名；拷贝/移动由 std::string 自己处理，不需要手写。
    std::string key;
    // [L4] 裸指针默认初始化为 nullptr：明确表示“当前没有值”，也避免未初始化指针。
    //      所有权在本结构体，析构/重置必须 delete，否则泄漏。
    JsonValue* value = nullptr;

    // [L4] 默认构造 = default：key 为空、value 为 nullptr。
    // 带参构造接管 valuePtr 的所有权：调用方在构造后不应再 delete 该指针。
    JsonMember() = default;
    JsonMember(const std::string& keyValue, JsonValue* valuePtr)
        : key(keyValue), value(valuePtr) {}
    // [L3] 拷贝/移动/赋值/析构都手写：因为成员里有裸指针，默认浅拷贝会导致
    //      两个 JsonMember 指向同一 JsonValue，析构时重复 delete（double free）。
    //      拷贝=深拷贝；移动=转移所有权并把源置空。
    JsonMember(const JsonMember& other);
    JsonMember(JsonMember&& other) noexcept;
    JsonMember& operator=(const JsonMember& other);
    JsonMember& operator=(JsonMember&& other) noexcept;
    ~JsonMember();

    // [L3] reset：释放 value 并把指针置空；对象本身仍可继续使用。
    // 析构函数和移动赋值都会调用它。副作用：delete 掉堆上的子值。
    void reset();
};

// [L2] JsonValue：一个 JSON 值，用 type 标签 + 若干“备用槽”表示不同种类。
// 成员变量表：
//   type    当前类型标签，决定下面哪个成员有效；
//   boolean 当 type==Bool 时有意义；
//   number  当 type==Number 时有意义（double）；
//   string  当 type==String 时有意义（UTF-8 字节序列）；
//   array   当 type==Array 时有意义，元素是 JsonValue*，每个由本对象拥有；
//   object  当 type==Object 时有意义，元素 JsonMember 内部各自拥有 value。
// 所有权：array 中的指针、object 中 JsonMember 的 value 都由本 JsonValue 拥有；
//         析构/重置时递归释放整棵子树。
// 不变量：type 与有效成员一致；array/object 中的子指针非空且归本对象所有。
// 生命周期：拷贝=深拷贝；移动=搬走容器并清空源；析构=递归释放。
struct JsonValue {
    // [L4] type 默认 Null；其余成员只是“备用槽”，只有 type 匹配时才有业务意义。
    JsonType type = JsonType::Null;
    // [L4] 标量槽 boolean/number/string：只有 type 对应时才会被读取；
    //      其它类型时保持默认值，不代表任何信息。
    bool boolean = false;
    double number = 0.0;
    std::string string;
    // [L4] DynamicArray<JsonValue*>：存的是指针而不是值，所有权在本对象；
    //      析构时必须逐个 delete（见 releaseChildren）。
    DynamicArray<JsonValue*> array;
    // [L4] DynamicArray<JsonMember>：JsonMember 内部拥有各自的 value；
    //      数组析构会自动析构每个 JsonMember，JsonMember 析构再 delete 子值。
    DynamicArray<JsonMember> object;

    // [L3] 默认构造：type=Null，所有槽为默认值。
    // [L4] 拷贝构造：深拷贝整棵子树（内部委托给 operator=）。
    // [L4] 移动构造 noexcept：只搬运容器/字符串，不抛异常；源对象被置为 Null。
    // [L4] 析构：调用 releaseChildren 递归释放动态子节点，属于 RAII。
    JsonValue() = default;
    JsonValue(const JsonValue& other);
    JsonValue(JsonValue&& other) noexcept;
    JsonValue& operator=(const JsonValue& other);
    JsonValue& operator=(JsonValue&& other) noexcept;
    ~JsonValue();

    void reset();
    void clear();

    // [L3] 静态工厂：构造一个指定类型的 JsonValue 并按值返回。
    // 参数：value 为布尔/数字/字符串内容。返回：对应类型的 JsonValue。
    // 用途：调用 set()/push() 的按值重载时，直接写 JsonValue::makeNumber(1)。
    // 复杂度：O(1)（字符串工厂 O(字符串长度)）。
    // [L4] static 成员函数：不属于某个对象，用类名调用，不需要先构造实例。
    static JsonValue null();
    static JsonValue makeBool(bool value);
    static JsonValue makeNumber(double value);
    static JsonValue makeString(const std::string& value);
    static JsonValue makeArray();
    static JsonValue makeObject();

    // [L4] isNull/isObject/...：只读判断 type，全部是 const 成员函数，
    //      承诺不修改对象；编译器会把它们内联成一次比较，开销很小。
    bool isNull() const { return type == JsonType::Null; }
    bool isObject() const { return type == JsonType::Object; }
    bool isArray() const { return type == JsonType::Array; }
    bool isString() const { return type == JsonType::String; }
    bool isNumber() const { return type == JsonType::Number; }
    bool isBool() const { return type == JsonType::Bool; }

    // 对象成员访问；不存在返回 nullptr。
    // [L3] find（const 版本）：在本对象是 Object 时按 key 线性查找成员。
    // 参数：key 成员名。返回：子 JsonValue 的只读指针；不存在或类型不是
    //       Object 时返回 nullptr（空指针，调用方必须先判空再解引用）。
    // 复杂度：O(成员数)。调用方：package.cpp 读取 cuc5 负载各段。
    const JsonValue* find(const std::string& key) const;
    // [L4] 非 const 重载：返回可写的 JsonValue*，用于就地修改找到的成员。
    //      编译器根据调用对象是否为 const 自动选择 const / 非 const 版本。
    JsonValue* find(const std::string& key);

    // [L3] 取值辅助：类型匹配时返回真实值，否则返回调用方给的 fallback。
    // 目的：避免调用方在每个读取点重复写 if (type == ...) 判断。
    // 均为 const 成员函数，不修改对象。
    std::string stringOr(const std::string& fallback) const;
    double numberOr(double fallback) const;
    bool boolOr(bool fallback) const;

    // [L3] set(key, JsonValue*)：把 valuePtr 挂到对象成员上，本对象取得所有权。
    // 规则：key 已存在则先 delete 旧值再替换（不会产生重复键）；否则追加。
    // 副作用：强制把 type 设为 Object。调用方之后不要再 delete valuePtr。
    void set(const std::string& key, JsonValue* value);
    // [L4] 按值重载：先 new 一份移动构造出来的副本，再交给上面的指针版本管理；
    //      调用方不需要关心 delete，所有权在 new 之后转给本对象。
    void set(const std::string& key, JsonValue value);
    // [L3] push(JsonValue*)：向数组末尾追加一个元素并接管所有权。
    // 副作用：把 type 设为 Array。调用方之后不要再 delete valuePtr。
    void push(JsonValue* value);
    // [L4] 按值重载：new 一份移动构造的副本，再交给指针版本；上层无需手动 delete。
    void push(JsonValue value);

    // 深度优先释放动态分配的成员值。
    // [L3] releaseChildren：深度优先释放 array 中的每个 JsonValue，
    // 然后清空 array/object 并把 type 设为 Null。
    // 注意：它只清理“孩子”，不 delete 自己；析构和 reset 都复用它。
    void releaseChildren();
    // [L5] 本类型小结：JsonValue 是一棵“拥有子节点”的树，核心是三件事——
    // 拷贝时深拷贝、移动时转移所有权、析构时递归释放。只要遵守这三点，
    // 解析器/序列化器就可以安全地把子树交给 set()/push() 管理。
};

// 解析 JSON 文本；失败时返回 false 并写入错误信息。
    // [L3] parseJson：把 JSON 文本解析到 out 指向的 JsonValue。
    // 参数：text 输入；out 输出（不能为空）；error 失败原因输出指针，可传 nullptr。
    // 返回：成功 true，失败 false。副作用：先清空 out 的旧内容；失败时 *error 被写入。
    // 调用方：package.cpp 读取 cuc5 负载。复杂度与文本长度线性相关。
bool parseJson(const std::string& text, JsonValue* out, std::string* error);

// 序列化；compact=false 时输出带缩进的可读格式。
    // [L3] jsonToString：把 JsonValue 序列化成文本。
    // 参数：compact=true 输出无空白的单行（存储/传输紧凑）；false 输出带缩进的可读格式。
    // 返回：序列化后的 std::string。不修改输入（const 引用）。
std::string jsonToString(const JsonValue& value, bool compact = true);

// 字符串转义工具（供手写 JSON 输出复用）。
    // [L3] jsonEscape：只做字符串转义，返回“带双引号”的 JSON 字符串字面量。
    // 供调用方手写 JSON 时复用，例如 city_package.cpp 里逐字段拼装。
std::string jsonEscape(const std::string& text);

}  // namespace v5
}  // namespace uc
