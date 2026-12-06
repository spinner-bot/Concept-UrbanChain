// ============================================================================
// [L1] 文件：ds/queue.h
// 模块：ds · 基础数据结构
// 职责：用 DynamicArray + 头指针实现先进先出（FIFO）队列，并定期压缩前缀空洞。
// 关系：只依赖 DynamicArray；课程要求的手写容器，供 BFS/层序处理等场景使用。
// 关键概念：
//   - 逻辑元素是 [head_, data_.size())，head_ 之前是已弹出的“空洞”；
//   - 入队 push_back，出队只移动 head_，不立即搬元素；
//   - 空洞过多时 compact() 把剩余元素搬到新数组，避免空间无限增长；
//   - push/pop 均摊 O(1)，compact 单次 O(n)。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <cstddef> 提供 std::size_t（head_ 与数组大小）。
#include <cstddef>
// [L4] <stdexcept> 提供 std::out_of_range；空队列 front 时抛出。
#include <stdexcept>

// [L4] DynamicArray 作为队列的底层存储。
#include "ds/dynamic_array.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {

// ---------------------------------------------------------------------------
// [L2] Queue<T>：基于动态数组的 FIFO 队列。
// 对象状态（成员变量）：
//   data_  底层数组，按入队顺序保存元素；
//   head_  队头在 data_ 中的下标；[0, head_) 是已经弹出的空洞。
// 不变量：
//   - 逻辑元素个数 = data_.size() - head_；
//   - head_ <= data_.size()；
//   - 队头是 data_[head_]，队尾是 data_.back()。
// 设计取舍：不搬元素、只移动 head_，让 pop 为 O(1)；
//           代价是数组前部会积累空洞，需要 compact 定期回收。
// 生命周期：底层 DynamicArray 管理内存，无手写析构。
// ---------------------------------------------------------------------------
// 自写队列：用动态数组 + 头指针实现，定期压缩避免空间无限增长。
template <class T>
class Queue {
public:
    // [L3] 默认构造：空队列。
    Queue() = default;

    // [L3] empty：队列是否为空。
    // [L4] 用 head_ >= data_.size() 判断，而不是 size() == 0，
    //      避免每次调用 size() 再做减法。
    bool empty() const { return head_ >= data_.size(); }

    // [L3] size：当前逻辑元素个数。
    // [L4] std::size_t 减法：因为 empty 时 head_ == data_.size()，
    //      这里不会出现负数；调用方应先判断空再取 front。
    std::size_t size() const { return data_.size() - head_; }

    // [L3] push（左值版本）：把已有对象复制到队尾。
    void push(const T& value) { data_.push_back(value); }

    // [L3] push（右值版本）：把临时对象移动到队尾。
    // [L4] static_cast<T&&>(value) 把形参恢复成右值引用，
    //      让 DynamicArray 调用移动构造，避免深拷贝。
    void push(T&& value) { data_.push_back(static_cast<T&&>(value)); }

    // [L3] front（可修改版本）：返回队头元素引用。
    // 异常：空队列时抛 std::out_of_range。
    T& front() {
        if (empty()) {
            throw std::out_of_range("Queue::front on empty queue");
        }
        // [L4] 返回 T&：调用方拿到的是 data_[head_] 的别名，可以直接修改。
        return data_[head_];
    }

    // [L3] front（只读版本）：const 队列调用，返回 const 引用。
    const T& front() const {
        if (empty()) {
            throw std::out_of_range("Queue::front on empty queue");
        }
        return data_[head_];
    }

    // [L3] pop：弹出队头元素（只删除，不返回）。
    // [L4] 只把 head_ 后移一位，不搬运后面的元素，所以是 O(1)。
    //      空队列调用时直接返回，不抛异常。
    void pop() {
        if (empty()) {
            return;
        }
        ++head_;
        // [L4] 压缩条件：空洞超过 64 个，且空洞至少占数组一半。
        //      这样既不会频繁压缩，也能避免数组无限增长。
        if (head_ > 64 && head_ * 2 >= data_.size()) {
            compact();
        }
    }

    // [L3] clear：清空队列，同时把 head_ 归零。
    // [L4] 只清逻辑大小，不释放底层容量；下次 push 可以复用内存。
    void clear() {
        data_.clear();
        head_ = 0;
    }

private:
    // [L3] compact：把 [head_, end) 的剩余元素搬到新数组，丢到前面的空洞。
    // 复杂度：O(剩余元素个数)。
    // [L4] compacted.reserve(size()) 先按剩余数量分配，避免搬移过程中反复扩容。
    // [L4] 搬运时用 static_cast<T&&>(data_[i]) 触发移动，而不是复制。
    // [L4] data_ = static_cast<DynamicArray<T>&&>(compacted) 调用移动赋值：
    //      新数组接管旧数组的存储，compacted 随后析构但已经是空指针，不会重复释放。
    void compact() {
        DynamicArray<T> compacted;
        compacted.reserve(size());
        for (std::size_t i = head_; i < data_.size(); ++i) {
            compacted.push_back(static_cast<T&&>(data_[i]));
        }
        data_ = static_cast<DynamicArray<T>&&>(compacted);
        head_ = 0;
    }

    // [L5] 本类小结：队列用“头指针 + 定期压缩”代替循环数组，
    // 实现简单、pop 稳定 O(1)；压缩是 O(n)，但被足够多次 pop 摊薄。
    // 注意：不是线程安全容器；front 返回的引用在 push/compact 后可能失效。
    DynamicArray<T> data_;
    std::size_t head_ = 0;
};

}  // namespace uc
