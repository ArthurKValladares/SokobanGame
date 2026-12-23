#pragma once

#include "engine/FrameArena.hpp"

#include <algorithm>
#include <cstddef>
#include <new>
#include <type_traits>
#include <utility>

namespace sokoban {

// A growing array in a FrameArena, for a frame's list whose length is not
// known when it is started, such as the rows a panel adds one by one.
//
// Prefer ArenaArray where the count, or a bound on it, is known: growing past
// a buffer that something else was allocated after strands that buffer until
// the frame ends. Growing doubles, so the buffers left behind are never more
// than the final one, and a list nothing was allocated after grows in place.
//
// When the arena has no room the value is dropped and counted, as ArenaArray
// does, and what was already added stays valid.
//
// Pointers and spans into it are good until the next push_back.
template <class T>
class ArenaVector {
    static_assert(
        std::is_trivially_destructible_v<T>,
        "Arena storage is released by moving a pointer, so nothing placed in "
        "it may need a destructor to run.");
    static_assert(std::is_nothrow_copy_constructible_v<T>);

public:
    using value_type = T;
    using iterator = T*;
    using const_iterator = const T*;

    explicit ArenaVector(FrameArena& arena, std::size_t expected = 0)
        : arena_(&arena)
    {
        reserve(expected);
    }

    // Two owners would extend the same storage over each other's elements.
    ArenaVector(const ArenaVector&) = delete;
    ArenaVector& operator=(const ArenaVector&) = delete;

    // False when the arena was full and the value was dropped.
    bool push_back(const T& value) noexcept
    {
        // Growing moves the elements, and `value` may be one of them.
        const T copy = value;
        if (size_ == capacity_ && !grow(std::max<std::size_t>(capacity_ * 2, 8))) {
            ++dropped_;
            return false;
        }
        ::new (static_cast<void*>(data_ + size_)) T(copy);
        ++size_;
        return true;
    }

    template <class... Args>
    bool emplace_back(Args&&... args)
    {
        return push_back(T(std::forward<Args>(args)...));
    }

    // Drops everything past the first `size`.
    void truncate(std::size_t size) noexcept
    {
        size_ = std::min(size_, size);
    }

    void reserve(std::size_t capacity) noexcept
    {
        if (capacity > capacity_) (void)grow(capacity);
    }

    void clear() noexcept
    {
        size_ = 0;
        dropped_ = 0;
    }

    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    [[nodiscard]] std::size_t capacity() const noexcept { return capacity_; }
    [[nodiscard]] bool empty() const noexcept { return size_ == 0; }
    [[nodiscard]] std::size_t droppedCount() const noexcept { return dropped_; }

    [[nodiscard]] T* data() noexcept { return data_; }
    [[nodiscard]] const T* data() const noexcept { return data_; }
    [[nodiscard]] T& operator[](std::size_t index) noexcept { return data_[index]; }
    [[nodiscard]] const T& operator[](std::size_t index) const noexcept { return data_[index]; }
    [[nodiscard]] T& front() noexcept { return data_[0]; }
    [[nodiscard]] const T& front() const noexcept { return data_[0]; }
    [[nodiscard]] T& back() noexcept { return data_[size_ - 1]; }
    [[nodiscard]] const T& back() const noexcept { return data_[size_ - 1]; }

    [[nodiscard]] iterator begin() noexcept { return data_; }
    [[nodiscard]] iterator end() noexcept { return data_ + size_; }
    [[nodiscard]] const_iterator begin() const noexcept { return data_; }
    [[nodiscard]] const_iterator end() const noexcept { return data_ + size_; }

private:
    bool grow(std::size_t capacity) noexcept
    {
        if (arena_->extend(data_, capacity_ * sizeof(T), capacity * sizeof(T))) {
            capacity_ = capacity;
            return true;
        }
        T* const storage = arena_->allocateUninitialized<T>(capacity);
        if (storage == nullptr) return false;
        for (std::size_t index = 0; index < size_; ++index) {
            ::new (static_cast<void*>(storage + index)) T(data_[index]);
        }
        data_ = storage;
        capacity_ = capacity;
        return true;
    }

    FrameArena* arena_;
    T* data_ = nullptr;
    std::size_t capacity_ = 0;
    std::size_t size_ = 0;
    std::size_t dropped_ = 0;
};

} // namespace sokoban
