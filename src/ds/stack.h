// ============================================================================
// [L1] 文件：ds/stack.h
// 模块：ds · 基础数据结构
// 职责：用 DynamicArray 实现一个后进先出（LIFO）的栈。
// 关系：只依赖 ds/dynamic_array.h；属于课程要求的手写数据结构。
//       当前核心代码尚未直接使用它，保留为通用容器，可复用于深度优先搜索、
//       回溯或撤销类逻辑。
// 关键概念：
//   - 模板类：T 是元素类型，编译期确定；
//   - 对象拥有 data_（DynamicArray），元素内存由 DynamicArray 管理；
//   - 栈顶固定在数组末尾，入栈/出栈都是末尾操作；
//   - top() 在空栈时抛异常，pop() 在空栈时什么都不做。
// 相关文档：docs/答辩/软件架构说明书.html
// ============================================================================

// [L4] #pragma once：头文件保护。同一个 .cpp 里即使多次 include 本文件，
//      编译器也只会展开一次，避免类/函数重复定义。
#pragma once

// [L4] <stdexcept> 提供标准异常类型；本文件的 top() 在空栈时抛 std::out_of_range。
#include <stdexcept>

// [L4] 项目内头文件：Stack 用 DynamicArray 作为底层存储，不自己管理内存。
#include "ds/dynamic_array.h"

// [L4] namespace uc：项目统一命名空间，避免与标准库或第三方库的符号重名。
namespace uc {

// ---------------------------------------------------------------------------
// [L2] Stack<T>：栈适配器。
// 对象状态（成员变量）：
//   data_  底层动态数组，按“栈底 -> 栈顶”的顺序保存元素；由本对象拥有。
// 不变量：
//   - 栈顶永远是 data_.back()；
//   - 元素个数 = data_.size()；
//   - 不直接暴露底层数组，外部只能通过 push/top/pop 访问栈顶。
// 设计取舍：
//   - 复用 DynamicArray，避免重复实现扩容与内存管理；
//   - 只限制“从一端进出”，不改变底层存储；
//   - 所有操作都是 O(1)（push 的扩容是均摊 O(1)）。
// 生命周期：无手写析构；DynamicArray 负责释放元素内存，拷贝/移动语义也由它提供。
// ---------------------------------------------------------------------------

// [L4] template <class T>：模板声明。T 不是某个具体类型，而是由调用方在编译期指定；
//      Stack<int> 和 Stack<Line> 会被编译器生成成两个不同的类。
template <class T>
class Stack {
public:
    // [L3] empty：判断栈是否为空。
    // 返回：空返回 true；复杂度 O(1)。
    // [L4] 函数名后面的 const 表示“这个成员函数不修改对象状态”；
    //      const Stack 对象也只能调用带 const 的成员函数。
    bool empty() const { return data_.empty(); }

    // [L3] size：返回当前元素个数。
    // 返回：元素数量；复杂度 O(1)。
    // [L4] std::size_t 是标准库的无符号大小类型，用于表示“数量/下标”；
    //      它和 int 不同，不能表示负数。
    std::size_t size() const { return data_.size(); }

    // [L3] push（左值版本）：把一个已有对象压入栈顶。
    // 参数：value 是 const 引用，表示只读、不拷贝实参本身；
    //      进入函数后 DynamicArray 会复制一份元素存入数组。
    // 复杂度：均摊 O(1)。
    // [L4] const T& 是“只读引用”：函数拿到的是调用方对象的别名，
    //      不会先复制一份再传进来；适合大对象或不想修改实参的场景。
    void push(const T& value) { data_.push_back(value); }

    // [L3] push（右值版本）：把一个临时对象/即将销毁的对象“移动”进栈。
    // 参数：T&& 是右值引用，只能绑定临时对象或 std::move 后的对象。
    // [L4] static_cast<T&&>(value) 把形参重新转成右值引用，
    //      让 DynamicArray 调用移动构造而不是拷贝构造，避免深拷贝。
    //      这是 C++11 之后“移动语义”的常见写法。
    void push(T&& value) { data_.push_back(static_cast<T&&>(value)); }

    // [L3] top（可修改版本）：返回栈顶元素的引用。
    // 返回：T&，外部可以通过它修改栈顶元素。
    // 异常：空栈时抛 std::out_of_range；调用前应先用 empty() 判断。
    // 复杂度：O(1)。
    // [L4] 返回类型是 T&（引用）而不是 T（值）：调用方拿到的是栈内元素的别名，
    //      修改它等于修改栈内元素，也不会产生一次拷贝。
    T& top() {
        if (empty()) {
            throw std::out_of_range("Stack::top on empty stack");
        }
        // [L4] 栈顶约定为数组末尾；back() 直接返回最后一个元素。
        return data_.back();
    }

    // [L3] top（只读版本）：const 对象调用这个重载，返回 const 引用。
    // [L4] const 成员函数承诺“不修改对象状态”；
    //      同一个函数名按对象是否 const 选择不同重载，这叫常量重载。
    // [L4] 返回 const T&：仍然是引用（不拷贝），但只能读，不能通过它改栈内元素。
    const T& top() const {
        if (empty()) {
            throw std::out_of_range("Stack::top on empty stack");
        }
        return data_.back();
    }

    // [L3] pop：弹出栈顶元素（只删除，不返回）。
    // 复杂度：O(1)。
    // [L4] 这里不检查空栈：DynamicArray::pop_back() 在空数组上会直接返回，
    //      所以空栈调用 pop() 是安全的“无操作”。
    //      如果需要“取出并删除”，应先 top() 再 pop()，与 std::stack 的用法一致。
    void pop() { data_.pop_back(); }

    // [L3] clear：清空所有元素。
    // [L4] 只把大小设为 0，不释放已分配的容量；
    //      这样再次 push 时可以复用内存，避免频繁申请。
    void clear() { data_.clear(); }

private:
    // [L5] 本类小结：Stack 是一个很薄的适配器，真正的内存管理、扩容、
    // 拷贝/移动都在 DynamicArray 里完成。这样既满足“手写数据结构”的要求，
    // 又避免在每个容器里重复处理内存细节。
    // [L4] 这是“组合”（has-a）而不是继承：Stack 拥有一个 DynamicArray 成员。
    //      成员对象的生命周期跟随 Stack：不需要 new/delete，Stack 析构时自动析构。
    DynamicArray<T> data_;
};

}  // namespace uc
