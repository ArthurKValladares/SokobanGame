#pragma once

#include "engine/ArenaArray.hpp"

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
class ArenaVector : public ArenaElements<T> {
    static_assert(std::is_nothrow_copy_constructible_v<T>);
    using Base = ArenaElements<T>;
    using Base::capacity_;
    using Base::data_;
    using Base::size_;

public:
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
        if (size_ == capacity_) (void)grow(std::max<std::size_t>(capacity_ * 2, 8));
        return Base::append(copy);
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
};

} // namespace sokoban
