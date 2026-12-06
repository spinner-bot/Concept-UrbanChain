// ============================================================================
// [L1] 文件：ds/dynamic_array.h
// 模块：ds · 基础数据结构
// 职责：手写一个连续存储的动态数组，作为项目内其他容器的底层存储。
// 关系：被 core / edit / nav / plan / scene / v5 广泛使用；不依赖任何上层模块。
// 关键概念：
//   - 模板类：T 是元素类型，编译期确定；
//   - 对象拥有堆上的 data_，析构时释放（RAII）；
//   - 拷贝构造做深拷贝，移动构造转移指针并清空源对象；
//   - size_ 是逻辑元素个数，capacity_ 是已分配容量，size_ <= capacity_；
//   - 容量不足时按 2 倍扩容，push_back 的均摊复杂度为 O(1)。
// 相关文档：docs/答辩/软件架构说明书.html · docs/答辩/注释规范.md
// ============================================================================

// [L4] #pragma once：头文件保护，保证同一编译单元只展开一次。
#pragma once

// [L4] <cstddef> 提供 std::size_t；它表示“大小/下标”，是无符号整数类型。
#include <cstddef>
// [L4] <stdexcept> 提供 std::out_of_range；at() 越界时抛出。
#include <stdexcept>
// [L4] <utility> 提供 std::move 与 std::swap；移动语义和交换实现都要用。
#include <utility>

// [L4] namespace uc：项目统一命名空间，避免与标准库/第三方符号重名。
namespace uc {

// ---------------------------------------------------------------------------
// [L2] DynamicArray<T>：连续存储的动态数组。
// 对象状态（成员变量）：
//   data_     指向堆上元素数组的指针；由本对象拥有，析构时 delete[]；
//   size_     当前逻辑元素个数；
//   capacity_ 已分配的槽位数，size_ <= capacity_。
// 不变量：
//   - data_ 为空时，size_ 与 capacity_ 都为 0；
//   - data_ 非空时，[0, size_) 是有效元素，[size_, capacity_) 是已构造的槽位；
//   - 下标访问不检查越界；需要检查时用 at()。
// 生命周期：构造时分配，析构时释放；拷贝深拷贝，移动转移所有权。
// 设计取舍：连续内存换取随机访问与缓存友好；扩容时旧指针/引用全部失效。
// ---------------------------------------------------------------------------

// [L4] template <class T>：模板声明。T 由使用方在编译期指定，
//      DynamicArray<int> 和 DynamicArray<Line> 是两个不同的类型。
template <class T>
class DynamicArray {
public:
    // [L3] 默认构造：创建一个空数组，不分配内存。
    DynamicArray() = default;

    // [L3] 指定初始容量构造：先分配至少 capacity 个槽位。
    // [L4] explicit 禁止“隐式转换”：不能写 DynamicArray<int> a = 16;
    //      必须写 DynamicArray<int> a(16);，避免把整数误当成数组。
    explicit DynamicArray(std::size_t capacity) { reserve(capacity); }

    // [L3] 拷贝构造：从另一个数组复制出一份完全独立的数据（深拷贝）。
    // [L4] 这里没有用初始化列表，而是先让成员保持默认值，再调用 copyFrom。
    //      拷贝完成后两个数组的 data_ 指向不同内存，修改互不影响。
    DynamicArray(const DynamicArray& other) { copyFrom(other); }

    // [L3] 移动构造：把另一个数组的堆内存“接管”过来，不复制元素。
    // [L4] noexcept 承诺不抛异常；标准库容器在扩容/交换时会优先选择移动构造，
    //      如果移动可能抛异常，它们会退回拷贝，影响性能。
    // [L4] 初始化列表直接接管 other 的指针和计数；随后把 other 置空，
    //      否则 other 析构时会 delete[] 同一块内存，造成重复释放。
    DynamicArray(DynamicArray&& other) noexcept
        : data_(other.data_), size_(other.size_), capacity_(other.capacity_) {
        other.data_ = nullptr;
        other.size_ = 0;
        other.capacity_ = 0;
    }

    // [L3] 拷贝赋值：把 other 的内容复制到当前对象。
    // [L4] 先判断 this != &other，避免 a = a 时把自身释放掉。
    // [L4] 采用“拷贝并交换”惯用法：先构造临时副本 tmp，再和 *this 交换。
    //      如果拷贝过程中抛异常，*this 保持不变；交换本身不抛异常。
    DynamicArray& operator=(const DynamicArray& other) {
        if (this != &other) {
            DynamicArray tmp(other);
            swap(tmp);
        }
        // [L4] 返回 *this 的引用，支持 a = b = c 这样的连续赋值。
        return *this;
    }

    // [L3] 移动赋值：释放当前内容，接管 other 的内存。
    // [L4] 同样要防止自赋值；先 release() 释放旧内存，再接管新指针，
    //      最后清空 other，保证同一块内存只有一个所有者。
    DynamicArray& operator=(DynamicArray&& other) noexcept {
        if (this != &other) {
            release();
            data_ = other.data_;
            size_ = other.size_;
            capacity_ = other.capacity_;
            other.data_ = nullptr;
            other.size_ = 0;
            other.capacity_ = 0;
        }
        return *this;
    }

    // [L3] 析构函数：对象销毁时释放堆内存。
    // [L4] 这是 RAII 的核心：谁申请谁释放；外部不需要手动 delete。
    ~DynamicArray() { release(); }

    // [L3] size：返回当前元素个数；复杂度 O(1)。
    std::size_t size() const { return size_; }

    // [L3] empty：判断数组是否为空；复杂度 O(1)。
    bool empty() const { return size_ == 0; }

    // [L3] capacity：返回当前已分配的槽位数；复杂度 O(1)。
    std::size_t capacity() const { return capacity_; }

    // [L3] operator[]（可修改版本）：按下标访问元素，返回引用。
    // [L4] operator[] 是运算符重载：写法像数组，本质是成员函数。
    //      返回 T& 让调用方可以直接修改元素；这里不做越界检查。
    T& operator[](std::size_t index) { return data_[index]; }

    // [L3] operator[]（只读版本）：const 对象使用，返回 const 引用。
    // [L4] 与上一行构成“常量重载”：按对象是否 const 选择不同版本。
    const T& operator[](std::size_t index) const { return data_[index]; }

    // [L3] at（可修改版本）：带越界检查的下标访问。
    // 异常：index >= size_ 时抛 std::out_of_range。
    // [L4] 与 operator[] 的区别：at 会检查边界，适合外部输入；
    //      operator[] 不检查，适合已经确认下标合法的内部循环。
    T& at(std::size_t index) {
        if (index >= size_) {
            throw std::out_of_range("DynamicArray::at");
        }
        return data_[index];
    }

    // [L3] at（只读版本）：const 对象使用，带越界检查。
    const T& at(std::size_t index) const {
        if (index >= size_) {
            throw std::out_of_range("DynamicArray::at");
        }
        return data_[index];
    }

    // [L3] front：返回第一个元素的引用；空数组调用是未定义行为。
    T& front() { return data_[0]; }
    // [L3] front（只读版本）。
    const T& front() const { return data_[0]; }

    // [L3] back：返回最后一个元素的引用。
    // [L4] size_ - 1 在 size_ == 0 时会下溢成一个很大的无符号数，
    //      因此调用前必须保证数组非空。
    T& back() { return data_[size_ - 1]; }
    // [L3] back（只读版本）。
    const T& back() const { return data_[size_ - 1]; }

    // [L3] data：返回底层数组的裸指针，供需要连续内存的接口使用。
    // [L4] 指针的所有权仍属于 DynamicArray；调用方不能 delete[] 它，
    //      也不能在扩容后继续使用旧指针。
    T* data() { return data_; }
    // [L3] data（只读版本）：返回 const 指针，不能通过它修改元素。
    const T* data() const { return data_; }

    // [L3] push_back（左值版本）：把已有对象复制到末尾。
    // 复杂度：均摊 O(1)；扩容时 O(capacity_)。
    void push_back(const T& value) {
        ensureCapacity(size_ + 1);
        // [L4] 先确保容量，再写入并递增 size_；
        //      如果 T 的赋值抛异常，size_ 还没有变化，数组仍保持一致。
        data_[size_++] = value;
    }

    // [L3] push_back（右值版本）：把临时对象/可移动对象移动到末尾。
    // [L4] std::move(value) 把 value 转成右值引用，触发 T 的移动赋值；
    //      对 std::string 这类类型可以避免深拷贝。
    void push_back(T&& value) {
        ensureCapacity(size_ + 1);
        data_[size_++] = std::move(value);
    }

    // [L3] pop_back：删除最后一个元素（逻辑删除）。
    // [L4] 这里只把 size_ 减一，不显式调用 T 的析构函数；
    //      元素对象仍在数组中，直到被覆盖或数组销毁。
    //      当前项目元素多为简单结构；若 T 持有大量资源，需要留意这一点。
    void pop_back() {
        if (size_ > 0) {
            --size_;
        }
    }

    // [L3] erase：删除指定位置的元素，后面的元素依次前移。
    // 复杂度：O(size_ - index)。
    // [L4] 用 std::move 移动后续元素，避免逐个深拷贝；
    //      越界时直接返回，不做任何修改。
    void erase(std::size_t index) {
        if (index >= size_) {
            return;
        }
        for (std::size_t i = index; i + 1 < size_; ++i) {
            data_[i] = std::move(data_[i + 1]);
        }
        --size_;
    }

    // [L3] clear：清空所有元素（逻辑清空，不释放容量）。
    // [L4] 只把 size_ 设为 0，capacity_ 保留；下次 push_back 可以复用内存。
    void clear() { size_ = 0; }

    // [L3] reserve：确保容量至少为 capacity；只增不减。
    // [L4] 若请求容量小于当前容量，什么也不做；
    //      这样可以避免频繁扩容，也不会让已有元素的指针失效。
    void reserve(std::size_t capacity) {
        if (capacity > capacity_) {
            reallocate(capacity);
        }
    }

    // [L3] resize：把逻辑大小调整为 size。
    // - 变大：必要时扩容，并用 T() 默认构造新增元素；
    // - 变小：只减少 size_，不释放容量。
    // [L4] T() 是“值初始化”：对类类型调用默认构造，对内置类型初始化为 0。
    void resize(std::size_t size) {
        if (size > capacity_) {
            reallocate(size);
        }
        for (std::size_t i = size_; i < size; ++i) {
            data_[i] = T();
        }
        size_ = size;
    }

    // [L3] swap：交换两个数组的内部指针和计数。
    // [L4] noexcept 表示交换不会失败；拷贝赋值中的“拷贝并交换”依赖这一点。
    // [L4] 只交换三个成员，不移动任何元素，复杂度 O(1)。
    void swap(DynamicArray& other) noexcept {
        std::swap(data_, other.data_);
        std::swap(size_, other.size_);
        std::swap(capacity_, other.capacity_);
    }

private:
    // [L3] ensureCapacity：确保至少有 required 个槽位。
    // [L4] 扩容策略：容量为 0 时先给 8；否则不断翻倍直到够用。
    //      翻倍让连续 push_back 的均摊复杂度为 O(1)。
    void ensureCapacity(std::size_t required) {
        if (required <= capacity_) {
            return;
        }
        std::size_t next = capacity_ == 0 ? 8 : capacity_ * 2;
        while (next < required) {
            next *= 2;
        }
        reallocate(next);
    }

    // [L3] reallocate：申请新数组，把已有元素移动过去，释放旧数组。
    // [L4] new T[newCapacity] 会先默认构造 newCapacity 个元素；
    //      然后只把前 size_ 个旧元素移动过来。
    // [L4] 旧数组用 delete[] 释放，必须与 new[] 配对。
    void reallocate(std::size_t newCapacity) {
        T* newData = new T[newCapacity];
        for (std::size_t i = 0; i < size_; ++i) {
            newData[i] = std::move(data_[i]);
        }
        delete[] data_;
        data_ = newData;
        capacity_ = newCapacity;
    }

    // [L3] copyFrom：从 other 深拷贝出一份独立数据。
    // [L4] 只在拷贝构造里调用，此时当前对象的 data_ 还是空指针；
    //      分配新内存后逐个复制元素，容量恰好等于元素个数。
    void copyFrom(const DynamicArray& other) {
        if (other.size_ == 0) {
            return;
        }
        data_ = new T[other.size_];
        for (std::size_t i = 0; i < other.size_; ++i) {
            data_[i] = other.data_[i];
        }
        size_ = other.size_;
        capacity_ = other.size_;
    }

    // [L3] release：释放堆内存并把成员恢复到空状态。
    // [L4] delete[] 负责析构数组中所有已构造的元素；随后把指针置空，
    //      避免悬空指针，也保证重复调用 release 是安全的。
    void release() {
        delete[] data_;
        data_ = nullptr;
        size_ = 0;
        capacity_ = 0;
    }

    // [L5] 本类小结：DynamicArray 用“连续内存 + 容量翻倍”实现动态数组；
    // 拷贝是深拷贝，移动是 O(1) 的指针接管；operator[] 不查边界，at() 查边界。
    // 扩容后所有指向旧数组的指针/引用都会失效，这是使用时最重要的边界。
    T* data_ = nullptr;
    std::size_t size_ = 0;
    std::size_t capacity_ = 0;
};

}  // namespace uc
