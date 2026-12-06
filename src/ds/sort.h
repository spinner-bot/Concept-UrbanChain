// ============================================================================
// [L1] 文件：ds/sort.h
// 模块：ds · 基础数据结构
// 职责：手写快速排序（三数取中 + 小区间插入排序），并提供统一的 quickSort 入口。
// 关系：只依赖 DynamicArray；规划、导航、编辑等模块需要稳定输出时使用。
// 关键概念：
//   - 模板参数 T 是元素类型，Less 是“比较函数对象”（返回 a < b 的 bool）；
//   - 区间是闭区间 [low, high]，下标都包含；
//   - 小区间（< 16 个元素）改用插入排序，减少递归开销；
//   - 只递归较小的一侧，较大的一侧用循环继续处理，避免递归过深；
//   - 快速排序不稳定；比较器必须满足严格弱序。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <utility> 提供 std::swap。
#include <utility>

// [L4] DynamicArray 是排序的输入/输出容器。
#include "ds/dynamic_array.h"

// [L4] namespace uc：项目统一命名空间。
namespace uc {

// ---------------------------------------------------------------------------
// [L3] insertionSortRange：对闭区间 [low, high] 做插入排序。
// 参数：
//   values 待排序数组（按引用传入，函数会原地修改）；
//   low/high 闭区间下标；
//   less 比较函数对象，less(a, b) 为 true 表示 a 应排在 b 前面。
// 复杂度：最坏 O(n²)，但小区间或接近有序时很快。
// [L4] 模板参数 Less 让调用方传 lambda、函数对象或函数指针，
//      排序逻辑不需要知道元素的具体类型。
// ---------------------------------------------------------------------------
template <class T, class Less>
void insertionSortRange(DynamicArray<T>& values, int low, int high, Less less) {
    for (int i = low + 1; i <= high; ++i) {
        // [L4] 先保存当前元素；随后前面的元素依次后移，给它腾位置。
        //      这里用值拷贝，元素较大时会有一次复制开销。
        T value = values[static_cast<std::size_t>(i)];
        int j = i - 1;
        // [L4] j >= low 防止越过区间左端；less(value, ...) 为真时继续后移。
        while (j >= low && less(value, values[static_cast<std::size_t>(j)])) {
            values[static_cast<std::size_t>(j + 1)] = values[static_cast<std::size_t>(j)];
            --j;
        }
        // [L4] 循环结束时，j+1 就是 value 应该插入的位置。
        values[static_cast<std::size_t>(j + 1)] = value;
    }
}

// ---------------------------------------------------------------------------
// [L3] quickSortRange：对闭区间 [low, high] 做快速排序。
// 算法：
//   1. 小区间（长度 < 16）交给插入排序；
//   2. 三数取中选 pivot，减少最坏情况；
//   3. Hoare 式双指针划分；
//   4. 只递归较短的一侧，较长的一侧用循环继续（尾递归消除）。
// 复杂度：平均 O(n log n)，最坏 O(n²)；额外空间 O(log n)（递归栈）。
// [L4] Less 是函数对象，less(a,b) 表示“a 排在 b 前面”；
//      排序不要求元素可拷贝以外的任何接口。
// ---------------------------------------------------------------------------
template <class T, class Less>
void quickSortRange(DynamicArray<T>& values, int low, int high, Less less) {
    while (low < high) {
        // [L4] 小数组用插入排序：常数更小，也避免深层递归。
        if (high - low < 16) {
            insertionSortRange(values, low, high, less);
            return;
        }
        // [L4] 三数取中：比较 low/mid/high 三个位置，把中间值换到 mid。
        //      这样 pivot 不会总是取到极值，降低退化概率。
        const int mid = low + (high - low) / 2;
        if (less(values[static_cast<std::size_t>(mid)],
                 values[static_cast<std::size_t>(low)])) {
            std::swap(values[static_cast<std::size_t>(mid)],
                      values[static_cast<std::size_t>(low)]);
        }
        if (less(values[static_cast<std::size_t>(high)],
                 values[static_cast<std::size_t>(low)])) {
            std::swap(values[static_cast<std::size_t>(high)],
                      values[static_cast<std::size_t>(low)]);
        }
        if (less(values[static_cast<std::size_t>(high)],
                 values[static_cast<std::size_t>(mid)])) {
            std::swap(values[static_cast<std::size_t>(high)],
                      values[static_cast<std::size_t>(mid)]);
        }
        // [L4] pivot 用值拷贝保存；这样划分过程中即使元素被交换，
        //      比较基准也不会变。
        const T pivot = values[static_cast<std::size_t>(mid)];
        int i = low;
        int j = high;
        // [L4] Hoare 划分：i 从左找第一个 >= pivot 的元素，
        //      j 从右找第一个 <= pivot 的元素，然后交换。
        while (i <= j) {
            while (less(values[static_cast<std::size_t>(i)], pivot)) {
                ++i;
            }
            while (less(pivot, values[static_cast<std::size_t>(j)])) {
                --j;
            }
            if (i <= j) {
                std::swap(values[static_cast<std::size_t>(i)],
                          values[static_cast<std::size_t>(j)]);
                ++i;
                --j;
            }
        }
        // [L4] 划分后：[low, j] 都 <= pivot，[i, high] 都 >= pivot。
        // [L4] 只递归较短的一侧，较长的一侧通过修改 low/high 继续循环，
        //      这样递归深度最多 O(log n)，避免极端情况下栈溢出。
        if (j - low < high - i) {
            quickSortRange(values, low, j, less);
            low = i;
        } else {
            quickSortRange(values, i, high, less);
            high = j;
        }
    }
}

// ---------------------------------------------------------------------------
// [L3] quickSort：对整个数组排序的统一入口。
// [L4] 0 个或 1 个元素不需要排序，直接返回。
// [L4] values.size() 是 std::size_t，转成 int 作为下标；数组规模远小于 INT_MAX。
// [L5] 本文件小结：快排本身不稳定，比较器必须满足严格弱序；
// 小区间插入排序 + 三数取中 + 只递归较小侧，是为了在常见数据上更稳。
// ---------------------------------------------------------------------------
template <class T, class Less>
void quickSort(DynamicArray<T>& values, Less less) {
    if (values.size() < 2) {
        return;
    }
    quickSortRange(values, 0, static_cast<int>(values.size()) - 1, less);
}

}  // namespace uc
