// ============================================================================
// [L1] 文件：ds/union_find.h
// 模块：ds · 基础数据结构
// 职责：手写并查集（Disjoint Set Union），支持合并集合、查询连通性、统计集合数。
// 关系：只依赖 DynamicArray；导航模块用它在“线路相邻停靠 + 同站换乘”上
//       计算客运连通分量，判断两站是否属于同一服务片区。
// 关键概念：
//   - parent_[x] 指向 x 的父节点；根节点的 parent_ 指向自己；
//   - rank_ 记录树高上界，合并时把矮树挂到高树下；
//   - find 用路径压缩，把路径上的节点直接挂到根；
//   - 两个优化合起来，均摊复杂度接近 O(1)（反阿克曼函数）。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] DynamicArray 保存 parent_/rank_ 两个数组。
#include "ds/dynamic_array.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {

// ---------------------------------------------------------------------------
// [L2] UnionFind：并查集。
// 对象状态（成员变量）：
//   parent_ 每个元素的父节点下标；根节点指向自己；
//   rank_   每个根节点的秩（树高上界），用于按秩合并；
//   count_  当前集合个数。
// 不变量：parent_ 与 rank_ 长度相同；count_ 等于当前根节点数量。
// 复杂度：find/unite 均摊接近 O(1)；空间 O(n)。
// 生命周期：数组由 DynamicArray 管理，无手写析构。
// ---------------------------------------------------------------------------
// 自写并查集：按秩合并 + 路径压缩。
class UnionFind {
public:
    // [L3] 默认构造：空并查集，使用时再 reset。
    UnionFind() = default;

    // [L3] 指定元素个数构造，直接初始化成 count 个独立集合。
    // [L4] explicit 禁止隐式转换，避免把整数误当成 UnionFind。
    explicit UnionFind(int count) { reset(count); }

    // [L3] reset：把并查集重置为 count 个互不相连的集合。
    // [L4] 每个元素一开始都是自己的根，所以 parent_[i] = i；
    //      rank 全部为 0。
    void reset(int count) {
        // [L4] int 转 std::size_t（无符号）作为数组大小；count 为负数会出问题，
        //      调用方应保证传入非负元素个数。
        parent_.resize(static_cast<std::size_t>(count));
        rank_.resize(static_cast<std::size_t>(count));
        count_ = count;
        for (int i = 0; i < count; ++i) {
            parent_[static_cast<std::size_t>(i)] = i;
            rank_[static_cast<std::size_t>(i)] = 0;
        }
    }

    // [L3] find：返回 x 所在集合的根节点下标。
    // [L4] 第一段循环一路向上找到根；第二段循环把路径上的节点直接挂到根，
    //      这就是“路径压缩”，下次查询会更快。
    // [L4] 这里用迭代而不是递归，避免元素很多时递归过深导致栈溢出。
    int find(int x) {
        int root = x;
        while (parent_[static_cast<std::size_t>(root)] != root) {
            root = parent_[static_cast<std::size_t>(root)];
        }
        while (parent_[static_cast<std::size_t>(x)] != root) {
            int next = parent_[static_cast<std::size_t>(x)];
            parent_[static_cast<std::size_t>(x)] = root;
            x = next;
        }
        return root;
    }

    // [L3] unite：合并 a、b 所在的两个集合。
    // 返回：原本不连通、合并成功返回 true；本来就在同一集合返回 false。
    // [L4] 先找两个根；根相同说明已经连通，不需要合并。
    // [L4] 按秩合并：rank 小的树挂到 rank 大的树下，避免树越来越高。
    bool unite(int a, int b) {
        int rootA = find(a);
        int rootB = find(b);
        if (rootA == rootB) {
            return false;
        }
        // [L4] 如果 A 的秩更小，交换两个根，保证 rootA 是“更高”的那棵树。
        if (rank_[static_cast<std::size_t>(rootA)] < rank_[static_cast<std::size_t>(rootB)]) {
            int tmp = rootA;
            rootA = rootB;
            rootB = tmp;
        }
        // [L4] 把较矮的树根 rootB 挂到较高的树根 rootA 下。
        parent_[static_cast<std::size_t>(rootB)] = rootA;
        // [L4] 只有两棵树秩相等时，合并后高度才增加 1。
        if (rank_[static_cast<std::size_t>(rootA)] == rank_[static_cast<std::size_t>(rootB)]) {
            ++rank_[static_cast<std::size_t>(rootA)];
        }
        --count_;
        return true;
    }

    // [L3] connected：判断 a、b 是否在同一集合。
    // [L4] 直接比较根是否相同；find 内部会做路径压缩。
    bool connected(int a, int b) { return find(a) == find(b); }

    // [L3] count：当前集合个数。
    // [L4] 它是 const 成员函数，不修改对象；返回 int 副本。
    int count() const { return count_; }

private:
    // [L5] 本类小结：并查集只关心“谁和谁连通”，不保存图的边；
    // 按秩合并控制树高，路径压缩摊平后续查询。它适合增量合并，
    // 不支持“删除边/拆分集合”，因此导航只在构建阶段使用。
    DynamicArray<int> parent_;
    DynamicArray<int> rank_;
    int count_ = 0;
};

}  // namespace uc
