// ============================================================================
// [L1] 文件：ds/hash_map.h
// 模块：ds · 基础数据结构
// 职责：手写哈希表（链地址法），提供 insert / set / contains / find / clear /
//       forEach 等接口，并附带字符串哈希与整数混合哈希。
// 关系：被 core、edit、nav、plan、scene、v5 使用；依赖 DynamicArray 提供
//       模板基础设施（本文件自身用裸指针数组存桶）。
// 关键概念：
//   - 模板参数 K/V 是键和值类型，Hash 是“哈希函数对象”类型；
//   - 冲突用链地址法：每个桶是一条 Node 单链表；
//   - 装载因子超过 0.75 时桶数翻倍并 rehash；
//   - find 返回指针：找到返回元素地址，找不到返回 nullptr。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <cstddef> 提供 std::size_t（桶下标/大小）。
#include <cstddef>
// [L4] <cstdint> 提供 std::uint64_t（64 位无符号哈希值）。
#include <cstdint>
// [L4] <string> 提供 std::string；Fnv1aHash 的输入类型。
#include <string>
// [L4] <utility> 提供 std::swap 等工具。
#include <utility>

// [L4] DynamicArray 供上层使用；本文件主要用它来保持数据结构的统一风格。
#include "ds/dynamic_array.h"

// [L4] namespace uc：项目统一命名空间，避免符号重名。
namespace uc {

// ---------------------------------------------------------------------------
// [L2] Fnv1aHash：字符串哈希函数对象（functor）。
// 用法：像函数一样调用 hasher(text)，内部调用 operator()。
// 特点：实现简单、分布均匀，适合短字符串（站点 ID、字段名）。
// ---------------------------------------------------------------------------
// FNV-1a 字符串哈希。
struct Fnv1aHash {
    // [L3] operator()：把字符串映射成 size_t 哈希值。
    // [L4] operator() 是运算符重载：让对象可以像函数一样被调用。
    //      noexcept 表示计算哈希不会抛异常。
    // [L4] 64 位 FNV-1a：先异或字节，再乘质数；unsigned 溢出是定义良好的回绕。
    std::size_t operator()(const std::string& text) const noexcept {
        std::uint64_t hash = 1469598103934665603ull;
        // [L4] unsigned char 保证按字节处理，不会把中文字符当成负数。
        for (unsigned char c : text) {
            hash ^= static_cast<std::uint64_t>(c);
            hash *= 1099511628211ull;
        }
        // [L4] 64 位哈希值可能比 size_t 宽；显式截断，只保留低位。
        return static_cast<std::size_t>(hash);
    }
};

// ---------------------------------------------------------------------------
// [L2] IntHash：整数混合哈希函数对象。
// 思路来自 MurmurHash3 finalizer：通过移位与乘法把高位/低位充分混合，
// 避免“相邻整数只落在相邻桶”的聚集问题。
// ---------------------------------------------------------------------------
// 整数混合哈希（MurmurHash3 finalizer 思路）。
struct IntHash {
    // [L3] operator()：把 64 位整数混洗成 size_t。
    // [L4] 连续三次“异或右移 + 乘法”是 avalanche 混合：
    //      输入只差 1 位，输出也会发生大范围变化。
    std::size_t operator()(std::uint64_t value) const noexcept {
        value ^= value >> 33;
        value *= 0xff51afd7ed558ccdull;
        value ^= value >> 33;
        value *= 0xc4ceb9fe1a85ec53ull;
        value ^= value >> 33;
        return static_cast<std::size_t>(value);
    }
};

// ---------------------------------------------------------------------------
// [L2] HashMap<K, V, Hash>：链地址法哈希表。
// 对象状态（成员变量）：
//   buckets_     桶数组，每个元素是 Node* 链表的头指针；
//   bucketCount_ 桶的数量；
//   size_        已存键值对数量；
//   hasher_      哈希函数对象，operator() 把 K 映射成 size_t。
// 不变量：
//   - 每个键最多出现一次；
//   - 所有节点都由 new 创建，由 clear()/析构 delete；
//   - 装载因子 size_ / bucketCount_ <= 0.75，超过就 rehash。
// 设计取舍：链地址法实现简单、删除方便；最坏情况退化为链表 O(n)。
// 生命周期：构造时分配桶；析构 release；拷贝深拷贝节点，移动接管桶数组。
// ---------------------------------------------------------------------------
// 自写哈希表：冲突采用链地址法，装载因子超过 0.75 时扩容。
template <class K, class V, class Hash>
class HashMap {
public:
    // [L3] 默认构造：先建 16 个桶。
    HashMap() { rehash(16); }

    // [L3] 指定初始桶数构造；少于 8 时按 8 处理。
    // [L4] explicit 禁止隐式转换，避免把整数误当成 HashMap。
    explicit HashMap(std::size_t initialBuckets) {
        rehash(initialBuckets < 8 ? 8 : initialBuckets);
    }

    // [L3] 拷贝构造：深拷贝所有节点，两个表互不影响。
    // [L4] 先按对方的桶数建空桶，再逐桶遍历单链表；
    //      调用 insert 而不是直接搬节点，保证新节点独立分配。
    HashMap(const HashMap& other) {
        rehash(other.bucketCount_);
        for (std::size_t b = 0; b < other.bucketCount_; ++b) {
            // [L4] Node* node 是指针遍历；node->next 走到链表下一个节点。
            for (Node* node = other.buckets_[b]; node != nullptr; node = node->next) {
                insert(node->key, node->value);
            }
        }
    }

    // [L3] 移动构造：直接接管对方的桶数组和计数，O(1)。
    // [L4] 接管后必须把 other 的 buckets_ 置空、计数清零，
    //      否则 other 析构时会释放同一块内存。
    HashMap(HashMap&& other) noexcept
        : buckets_(other.buckets_),
          bucketCount_(other.bucketCount_),
          size_(other.size_),
          hasher_(other.hasher_) {
        other.buckets_ = nullptr;
        other.bucketCount_ = 0;
        other.size_ = 0;
    }

    // [L3] 拷贝赋值：拷贝并交换，异常安全。
    HashMap& operator=(const HashMap& other) {
        if (this != &other) {
            HashMap tmp(other);
            swap(tmp);
        }
        return *this;
    }

    // [L3] 移动赋值：释放旧桶，接管新桶，再把对方置空。
    HashMap& operator=(HashMap&& other) noexcept {
        if (this != &other) {
            release();
            buckets_ = other.buckets_;
            bucketCount_ = other.bucketCount_;
            size_ = other.size_;
            hasher_ = other.hasher_;
            other.buckets_ = nullptr;
            other.bucketCount_ = 0;
            other.size_ = 0;
        }
        return *this;
    }

    // [L3] 析构：释放所有节点和桶数组。
    ~HashMap() { release(); }

    // [L3] size：已存键值对数量。
    std::size_t size() const { return size_; }

    // [L3] bucketCount：当前桶数量。
    std::size_t bucketCount() const { return bucketCount_; }

    // [L3] empty：是否为空表。
    bool empty() const { return size_ == 0; }

    // [L3] insert：仅当键不存在时插入；已存在返回 false。
    // [L4] findNode 返回节点指针；!= nullptr 表示键已存在。
    bool insert(const K& key, const V& value) {
        if (findNode(key) != nullptr) {
            return false;
        }
        addNode(key, value);
        // [L4] 插入后检查装载因子，必要时扩容。
        maybeGrow();
        return true;
    }

    // [L3] set：键存在则覆盖值，不存在则插入；返回是否新增。
    // 存在则覆盖，返回是否为新增。
    bool set(const K& key, const V& value) {
        // [L4] node 是指向已有节点的裸指针；node->value 可以直接修改。
        Node* node = findNode(key);
        if (node != nullptr) {
            node->value = value;
            return false;
        }
        addNode(key, value);
        maybeGrow();
        return true;
    }

    // [L3] contains：判断键是否存在。
    bool contains(const K& key) const { return findNode(key) != nullptr; }

    // [L3] find（只读版本）：找到返回元素地址，找不到返回 nullptr。
    // [L4] 返回 const V* 而不是 V：避免拷贝，同时调用方不能通过指针改值。
    //      返回指针也意味着“找到了”和“没找到”可以用 nullptr 区分。
    const V* find(const K& key) const {
        Node* node = findNode(key);
        return node == nullptr ? nullptr : &node->value;
    }

    // [L3] find（可修改版本）：返回 V*，调用方可以通过指针修改值。
    V* find(const K& key) {
        Node* node = findNode(key);
        return node == nullptr ? nullptr : &node->value;
    }

    // [L3] clear：删除所有节点，保留桶数组。
    void clear() {
        if (buckets_ == nullptr) {
            return;
        }
        for (std::size_t b = 0; b < bucketCount_; ++b) {
            Node* node = buckets_[b];
            while (node != nullptr) {
                // [L4] 先保存 next，再 delete node，否则 delete 后无法访问 next。
                Node* next = node->next;
                delete node;
                node = next;
            }
            buckets_[b] = nullptr;
        }
        size_ = 0;
    }

    // [L3] swap：O(1) 交换两个表的内部状态。
    void swap(HashMap& other) noexcept {
        std::swap(buckets_, other.buckets_);
        std::swap(bucketCount_, other.bucketCount_);
        std::swap(size_, other.size_);
        std::swap(hasher_, other.hasher_);
    }

    // [L3] forEach：遍历所有键值对，对每个节点调用 fn(key, value)。
    // [L4] F&& 是“转发引用”（也叫万能引用）：既能接左值函数对象，
    //      也能接右值 lambda；模板会在调用处推导 F 的具体类型。
    // [L4] 遍历顺序取决于桶和链表顺序，不保证有序。
    template <class F>
    void forEach(F&& fn) const {
        if (buckets_ == nullptr) {
            return;
        }
        for (std::size_t b = 0; b < bucketCount_; ++b) {
            for (Node* node = buckets_[b]; node != nullptr; node = node->next) {
                fn(node->key, node->value);
            }
        }
    }

private:
    // [L2] Node：链地址法的一个节点。
    // 成员：key/value 是存储的键值；next 指向同一桶的下一个节点。
    // 节点由 addNode 用 new 创建，由 clear()/析构 delete。
    struct Node {
        K key;
        V value;
        // [L4] 裸指针 next 只“借用”下一个节点，不拥有它；
        //      所有权归 HashMap 的桶数组，统一由 clear() 释放。
        Node* next;
    };

    // [L3] findNode：按键找节点，找不到返回 nullptr。
    // [L4] hasher_(key) 调用哈希函数对象；% bucketCount_ 映射到桶下标。
    // [L4] 链地址法的查找就是遍历这条桶链表，逐个比较键。
    Node* findNode(const K& key) const {
        if (buckets_ == nullptr || bucketCount_ == 0) {
            return nullptr;
        }
        std::size_t bucket = hasher_(key) % bucketCount_;
        for (Node* node = buckets_[bucket]; node != nullptr; node = node->next) {
            if (node->key == key) {
                return node;
            }
        }
        return nullptr;
    }

    // [L3] addNode：把新节点插到对应桶的链表头部。
    // [L4] 头插法只需改两个指针，复杂度 O(1)；
    //      插入后链表顺序与插入顺序相反。
    // [L4] Node{key, value, buckets_[bucket]} 是聚合初始化：
    //      按 key、value、next 的声明顺序赋值。
    void addNode(const K& key, const V& value) {
        std::size_t bucket = hasher_(key) % bucketCount_;
        Node* node = new Node{key, value, buckets_[bucket]};
        buckets_[bucket] = node;
        ++size_;
    }

    // [L3] maybeGrow：装载因子超过 0.75 时把桶数翻倍。
    // [L4] size_ * 4 > bucketCount_ * 3 等价于 size_ / bucketCount_ > 0.75，
    //      用整数乘法避免浮点误差。
    void maybeGrow() {
        if (size_ * 4 > bucketCount_ * 3) {
            rehash(bucketCount_ * 2);
        }
    }

    // [L3] rehash：重新分配桶数组，把所有节点按新桶数重新挂接。
    // [L4] new Node*[newBucketCount]() 末尾的 () 是“值初始化”，
    //      会把指针数组全部置为 nullptr；否则是未初始化指针，不能直接遍历。
    // [L4] 这里不 new/delete 节点，只改 node->next，把旧节点搬到新桶；
    //      因此没有额外的节点分配，复杂度 O(节点数 + 旧桶数)。
    void rehash(std::size_t newBucketCount) {
        if (newBucketCount < 8) {
            newBucketCount = 8;
        }
        Node** newBuckets = new Node*[newBucketCount]();
        if (buckets_ != nullptr) {
            for (std::size_t b = 0; b < bucketCount_; ++b) {
                Node* node = buckets_[b];
                while (node != nullptr) {
                    // [L4] 先保存 next，再把 node 摘下、挂到新桶。
                    Node* next = node->next;
                    std::size_t bucket = hasher_(node->key) % newBucketCount;
                    node->next = newBuckets[bucket];
                    newBuckets[bucket] = node;
                    node = next;
                }
            }
            // [L4] 旧桶数组只释放“桶指针”，节点本身已经搬到新桶，不能 delete。
            delete[] buckets_;
        }
        buckets_ = newBuckets;
        bucketCount_ = newBucketCount;
    }

    // [L3] release：先删除所有节点，再释放桶数组。
    void release() {
        clear();
        delete[] buckets_;
        buckets_ = nullptr;
        bucketCount_ = 0;
    }

    // [L5] 本类小结：哈希表用“桶数组 + 单链表”解决冲突；
    // find 返回指针（找不到为 nullptr），set 覆盖、insert 不覆盖；
    // 扩容时只重挂节点、不重新分配节点。使用时注意 forEach 无序，
    // 以及 find 返回的指针在 rehash/clear 之后会失效。
    Node** buckets_ = nullptr;
    std::size_t bucketCount_ = 0;
    std::size_t size_ = 0;
    // [L4] hasher_{} 是“默认成员初始化”：每个 HashMap 对象都自带一个默认构造的哈希函数。
    Hash hasher_{};
};

}  // namespace uc
