#pragma once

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
class UiSoundQueue {
public:
    void push(UiSound sound)
    {
        if (sounds_.size() < 32) sounds_.push_back(sound);
    }
    [[nodiscard]] std::vector<UiSound> takeSounds()
    {
        return std::exchange(sounds_, {});
    }

private:
    std::vector<UiSound> sounds_;
};

} // namespace sokoban
