// ============================================================================
// [L1] 文件：ds/binary_heap.h
// 模块：ds · 基础数据结构
// 职责：手写二叉最小堆，支持 push / pop / top，用于 Dijkstra 和 Top-k 候选。
// 关系：只依赖 ds/dynamic_array.h；导航模块用它在时间相关 Dijkstra 中取最早到达。
// 关键概念：
//   - 完全二叉树用数组顺序存储，不需要指针；
//   - 下标 i 的父节点是 (i-1)/2，左右孩子是 2i+1、2i+2；
//   - 小根堆性质：每个节点的 key 不大于它的孩子；
//   - key 相同时用 value 做稳定的第二关键字，保证输出可复现。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <stdexcept> 提供 std::out_of_range；空堆 top/pop 时抛出。
#include <stdexcept>

// [L4] DynamicArray 作为堆的底层存储，省去手写扩容。
#include "ds/dynamic_array.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {

// ---------------------------------------------------------------------------
// [L2] HeapItem：堆中保存的一个条目。
// 成员：
//   key   排序关键字（例如到达时间、路径代价）；
//   value 附带的数据（例如 Dijkstra 的状态编号）。
// 说明：它是 struct，成员默认公开，只作为“数据包”使用，不封装行为。
// ---------------------------------------------------------------------------
struct HeapItem {
    double key = 0.0;
    int value = -1;
};

// ---------------------------------------------------------------------------
// [L2] BinaryMinHeap：数组实现的二叉最小堆。
// 对象状态（成员变量）：
//   items_  按完全二叉树层序保存的堆数组；items_[0] 是堆顶。
// 不变量：
//   - 对任意下标 i，items_[i] 不大于它的左右孩子；
//   - items_ 按层序连续存放，没有空槽；
//   - 允许重复 key；key 相同时按 value 升序决定先后。
// 复杂度：push/pop O(log n)，top O(1)。
// 生命周期：底层 DynamicArray 负责内存，堆本身不需要手写析构。
// ---------------------------------------------------------------------------
// 自写二叉最小堆：完全二叉树顺序存储。
// 用于 Dijkstra、候选 Top-k 等场景。
class BinaryMinHeap {
public:
    // [L3] 默认构造：空堆。
    BinaryMinHeap() = default;

    // [L3] empty：堆是否为空；O(1)。
    bool empty() const { return items_.empty(); }

    // [L3] size：堆中元素个数；O(1)。
    std::size_t size() const { return items_.size(); }

    // [L3] clear：清空堆（保留底层容量）。
    void clear() { items_.clear(); }

    // [L3] push：把 (key, value) 插入堆。
    // 复杂度：O(log n)。
    // [L4] HeapItem{key, value} 是聚合初始化：按成员声明顺序赋值。
    // [L4] 先追加到数组末尾，再从这个位置向上调整（siftUp），
    //      恢复“父节点不大于孩子”的性质。
    void push(double key, int value) {
        items_.push_back(HeapItem{key, value});
        // [L4] 刚追加的元素下标是 size()-1；此时数组非空，减法安全。
        siftUp(items_.size() - 1);
    }

    // [L3] pop：取出并删除堆顶元素。
    // 返回：堆顶的 HeapItem 副本。
    // 异常：空堆时抛 std::out_of_range。
    // 复杂度：O(log n)。
    HeapItem pop() {
        if (items_.empty()) {
            throw std::out_of_range("BinaryMinHeap::pop on empty heap");
        }
        // [L4] 先保存堆顶；再把最后一个元素搬到堆顶，然后删掉末尾。
        //      这样数组仍然连续，只破坏了堆序，需要 siftDown 修复。
        HeapItem top = items_[0];
        items_[0] = items_.back();
        items_.pop_back();
        if (!items_.empty()) {
            siftDown(0);
        }
        return top;
    }

    // [L3] top：只读查看堆顶，不删除。
    // 返回：const 引用，避免复制 HeapItem。
    // 异常：空堆时抛 std::out_of_range。
    // [L4] 返回 const HeapItem&：调用方拿到堆内元素的只读别名；堆修改后引用可能失效。
    const HeapItem& top() const {
        if (items_.empty()) {
            throw std::out_of_range("BinaryMinHeap::top on empty heap");
        }
        return items_[0];
    }

private:
    // [L3] less：定义堆的“更小”顺序。
    // [L4] 先比 key；key 相等时再比 value。
    //      加第二关键字是为了让相同 key 的条目有确定顺序，便于复现测试结果。
    static bool less(const HeapItem& a, const HeapItem& b) {
        if (a.key != b.key) {
            return a.key < b.key;
        }
        return a.value < b.value;
    }

    // [L3] siftUp：从 index 向上调整，直到父节点不大于当前节点。
    // [L4] 完全二叉树中，下标 i 的父节点是 (i-1)/2（整数除法）。
    // [L4] while (index > 0) 保证根节点不会计算负数父下标。
    void siftUp(std::size_t index) {
        while (index > 0) {
            std::size_t parent = (index - 1) / 2;
            if (!less(items_[index], items_[parent])) {
                break;
            }
            swapItems(index, parent);
            index = parent;
        }
    }

    // [L3] siftDown：从 index 向下调整，选择更小的孩子交换。
    // [L4] 下标 i 的左孩子是 2i+1，右孩子是 2i+2；
    //      left < count 的判断防止访问数组外。
    // [L4] 每次只和“更小的那个孩子”交换，才能保持整棵子树仍满足堆序。
    void siftDown(std::size_t index) {
        const std::size_t count = items_.size();
        while (true) {
            std::size_t left = index * 2 + 1;
            std::size_t right = left + 1;
            std::size_t smallest = index;
            if (left < count && less(items_[left], items_[smallest])) {
                smallest = left;
            }
            if (right < count && less(items_[right], items_[smallest])) {
                smallest = right;
            }
            if (smallest == index) {
                break;
            }
            swapItems(index, smallest);
            index = smallest;
        }
    }

    // [L3] swapItems：交换数组中两个位置。
    // [L4] 这里手动用临时变量交换，而不是 std::swap；
    //      HeapItem 很小，复制三次足够，也避免额外头文件依赖。
    void swapItems(std::size_t a, std::size_t b) {
        HeapItem tmp = items_[a];
        items_[a] = items_[b];
        items_[b] = tmp;
    }

    // [L5] 本类小结：用数组层序保存完全二叉树，push 向上调整、pop 把末尾搬到根
    // 再向下调整；key 相同时用 value 保证顺序稳定。堆中允许重复 key，
    // 取出的只是当前最小值，不保证全局唯一。
    DynamicArray<HeapItem> items_;
};

}  // namespace uc
