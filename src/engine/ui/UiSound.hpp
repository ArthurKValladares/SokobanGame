#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

namespace sokoban {

enum class UiSound : uint8_t {
    Navigate,
    Confirm,
    Back,
    Adjust,
    Error,
    BindingAccepted,
    PageTurn,
};

[[nodiscard]] constexpr std::string_view uiSoundSetName(UiSound sound)
{
    switch (sound) {
    case UiSound::Navigate:
        return "ui-navigate";
    case UiSound::Confirm:
        return "ui-confirm";
    case UiSound::Back:
        return "ui-back";
    case UiSound::Adjust:
        return "ui-adjust";
    case UiSound::Error:
        return "ui-error";
    case UiSound::BindingAccepted:
        return "ui-binding-accepted";
    case UiSound::PageTurn:
        return "book-page";
    }
    return {};
}

// Semantic feedback survives input/draw boundaries until Application drains it.
// A bounded queue also keeps an absent consumer from accumulating old clicks.
// It holds them in place, because it is drained every frame.
class UiSoundQueue {
public:
    class Sounds {
    public:
        [[nodiscard]] const UiSound* begin() const { return sounds_.data(); }
        [[nodiscard]] const UiSound* end() const { return sounds_.data() + size_; }
        [[nodiscard]] const UiSound* data() const { return sounds_.data(); }
        [[nodiscard]] std::size_t size() const { return size_; }
        [[nodiscard]] bool empty() const { return size_ == 0; }
        [[nodiscard]] bool operator==(const std::vector<UiSound>& other) const
        {
            return std::ranges::equal(*this, other);
        }

    private:
        friend class UiSoundQueue;
        std::array<UiSound, 32> sounds_ {};
        std::size_t size_ = 0;
    };

    void push(UiSound sound)
    {
        if (sounds_.size_ < sounds_.sounds_.size()) sounds_.sounds_[sounds_.size_++] = sound;
    }
    [[nodiscard]] Sounds takeSounds()
    {
        return std::exchange(sounds_, {});
    }

private:
    Sounds sounds_;
};

} // namespace sokoban
