#pragma once

#include "engine/TileType.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>

namespace sokoban {

// Keep the existing numeric identities when renaming characters.
enum class CharacterType : uint8_t {
    Lorekeeper,
    Rogue,
    Knight,
    Thief,
    Witch,
    Bard,
    Cleric,
    Ranger,
    Druid,
    Engineer,
    Count,
};

struct CharacterDefinition {
    CharacterType type;
    std::string_view name;
    std::string_view displayName;
    TileType startTile;
    TileType wardrobeTile;
    std::string_view wardrobeName;
};

inline constexpr std::array characterRoster {
    CharacterDefinition { CharacterType::Lorekeeper, "lorekeeper", "Lorekeeper",
        TileType::Player, TileType::WardrobeLorekeeper, "Wardrobe Lorekeeper" },
    CharacterDefinition { CharacterType::Rogue, "paladin", "Paladin",
        TileType::Rogue, TileType::WardrobeRogue, "Wardrobe Paladin" },
    CharacterDefinition { CharacterType::Knight, "knight", "Knight",
        TileType::Knight, TileType::WardrobeKnight, "Wardrobe Knight" },
    CharacterDefinition { CharacterType::Thief, "thief", "Thief",
        TileType::Thief, TileType::WardrobeThief, "Wardrobe Thief" },
    CharacterDefinition { CharacterType::Witch, "witch", "Witch",
        TileType::Witch, TileType::WardrobeWitch, "Wardrobe Witch" },
    CharacterDefinition { CharacterType::Bard, "bard", "Bard",
        TileType::Bard, TileType::WardrobeBard, "Wardrobe Bard" },
    CharacterDefinition { CharacterType::Cleric, "cleric", "Cleric",
        TileType::Cleric, TileType::WardrobeCleric, "Wardrobe Cleric" },
    CharacterDefinition { CharacterType::Ranger, "ranger", "Ranger",
        TileType::Ranger, TileType::WardrobeRanger, "Wardrobe Ranger" },
    CharacterDefinition { CharacterType::Druid, "druid", "Druid",
        TileType::Druid, TileType::WardrobeDruid, "Wardrobe Druid" },
    CharacterDefinition { CharacterType::Engineer, "engineer", "Engineer",
        TileType::Engineer, TileType::WardrobeEngineer, "Wardrobe Engineer" },
};

// Every character has exactly one row, in enum order, and owns both its tiles.
static_assert([] {
    if (characterRoster.size() != static_cast<std::size_t>(CharacterType::Count)) return false;
    std::array<bool, static_cast<std::size_t>(TileType::Count)> usedTiles {};
    for (std::size_t i = 0; i < characterRoster.size(); ++i) {
        const auto& hero = characterRoster[i];
        if (static_cast<std::size_t>(hero.type) != i) return false;
        for (const auto tile : { hero.startTile, hero.wardrobeTile }) {
            const auto index = static_cast<std::size_t>(tile);
            if (index >= usedTiles.size() || usedTiles[index]) return false;
            usedTiles[index] = true;
        }
    }
    return true;
}());

[[nodiscard]] constexpr const CharacterDefinition& characterDefinition(CharacterType type)
{
    const auto index = static_cast<std::size_t>(type);
    return characterRoster[index < characterRoster.size()
        ? index : static_cast<std::size_t>(CharacterType::Rogue)];
}

// The hero's name in the active language; `displayName` in the roster is
// its English. Defined in Localization.cpp, beside the registry it reads.
[[nodiscard]] std::string_view characterLocalizedName(CharacterType type);

[[nodiscard]] constexpr std::string_view characterTypeName(CharacterType type)
{
    return characterDefinition(type).name;
}

[[nodiscard]] constexpr std::optional<CharacterType> characterTypeFromName(std::string_view name)
{
    for (const auto& hero : characterRoster) {
        if (hero.name == name) return hero.type;
    }
    return std::nullopt;
}

// Puzzle files and asset manifests can also refer to these heroes by their old names.
[[nodiscard]] constexpr std::optional<CharacterType> authoredCharacterTypeFromName(std::string_view name)
{
    if (name == "rogue") return CharacterType::Rogue;
    if (name == "crystal-druid") return CharacterType::Druid;
    return characterTypeFromName(name);
}

enum class CharacterAbility : uint16_t {
    Pull = 1 << 0,
    Swap = 1 << 1,
    MovementAura = 1 << 2,
    ProtectionAura = 1 << 3,
    AttackImmunity = 1 << 4,
    // No rule reads these two any more: every hero counts as a unit against
    // another hero's push power. Their bits stay reserved for saved grants.
    PushAlly = 1 << 5,
    PushableAlly = 1 << 6,
    PushEnemy = 1 << 7,
    Crystallize = 1 << 8,
    ForcePush = 1 << 9,
    Rotator = 1 << 10,
    Prism = 1 << 11,
};

struct CharacterAbilities {
    static constexpr int unlimitedPush = std::numeric_limits<int>::max();

    int pushPower = 0;
    uint16_t flags = 0;
    // Distance covered by one movement attempt, independently of its rate.
    int stepDistance = 1;
    // Destroy a directly targeted stone when an ordinary push cannot move it.
    bool breaksStones = false;
    // Unlock a closed red gate with a walking attempt while staying in place.
    bool unlocksRedGates = false;

    [[nodiscard]] constexpr bool has(CharacterAbility ability) const
    {
        return (flags & static_cast<uint16_t>(ability)) != 0;
    }

    constexpr void grant(CharacterAbility ability)
    {
        flags |= static_cast<uint16_t>(ability);
    }

    bool operator==(const CharacterAbilities&) const = default;
};

// Saved additive grants use one byte for push power, then the ability flags.
struct CharacterAbilityGrants {
    static constexpr uint8_t unlimitedPush = 255;
    static constexpr uint32_t maxPacked = (1U << 20) - 1;

    uint8_t pushPower = 0;
    uint16_t flags = 0;

    constexpr void grant(CharacterAbility ability)
    {
        flags |= static_cast<uint16_t>(ability);
    }

    [[nodiscard]] constexpr uint32_t packed() const
    {
        return pushPower | (static_cast<uint32_t>(flags) << 8);
    }

    [[nodiscard]] static constexpr CharacterAbilityGrants unpack(uint32_t value)
    {
        return { static_cast<uint8_t>(value), static_cast<uint16_t>(value >> 8) };
    }

    bool operator==(const CharacterAbilityGrants&) const = default;
};

[[nodiscard]] constexpr CharacterAbilities baseCharacterAbilities(
    CharacterType character)
{
    CharacterAbilities abilities;
    switch (character) {
    case CharacterType::Lorekeeper:
    case CharacterType::Rogue:
    case CharacterType::Ranger:
        abilities.pushPower = 1;
        abilities.grant(CharacterAbility::PushEnemy);
        break;
    case CharacterType::Knight:
        abilities.pushPower = CharacterAbilities::unlimitedPush;
        abilities.grant(CharacterAbility::PushEnemy);
        abilities.grant(CharacterAbility::PushAlly);
        break;
    case CharacterType::Thief:
        abilities.grant(CharacterAbility::Pull);
        break;
    case CharacterType::Druid:
        abilities.grant(CharacterAbility::Crystallize);
        break;
    case CharacterType::Engineer:
    case CharacterType::Count:
        break;
    case CharacterType::Witch:
        abilities.pushPower = 1;
        abilities.grant(CharacterAbility::Swap);
        break;
    case CharacterType::Bard:
        abilities.pushPower = 1;
        abilities.grant(CharacterAbility::MovementAura);
        break;
    case CharacterType::Cleric:
        abilities.grant(CharacterAbility::AttackImmunity);
        abilities.grant(CharacterAbility::ProtectionAura);
        abilities.grant(CharacterAbility::PushableAlly);
        break;
    }
    return abilities;
}

} // namespace sokoban
