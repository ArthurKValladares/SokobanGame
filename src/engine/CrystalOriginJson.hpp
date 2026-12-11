#pragma once

#include "engine/Rules.hpp"
#include "engine/TileTypes.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace sokoban {

template <typename Json>
[[nodiscard]] std::vector<EntityId> carriedGemsFromJson(const Json& value)
{
    if (!value.is_array()) throw std::runtime_error("Invalid carried gems");
    std::vector<EntityId> result;
    for (const auto& item : value) {
        if (!item.is_number_integer() ||
            (!item.is_number_unsigned() && item.template get<int64_t>() <= 0)) {
            throw std::runtime_error("Invalid carried gem identity");
        }
        const auto id = item.template get<EntityId>();
        if (id == invalidEntityId || std::ranges::find(result, id) != result.end()) {
            throw std::runtime_error("Invalid carried gem identity");
        }
        result.push_back(id);
    }
    return result;
}

template <typename Json>
[[nodiscard]] Json crystalOriginToJson(const GameState::CrystalOrigin& origin)
{
    Json result {
        { "character", origin.character
                ? Json(characterTypeName(*origin.character)) : Json(nullptr) },
        { "controller", origin.controller },
        { "abilityGrants", origin.abilityGrants.packed() },
        { "quarterTurns", origin.quarterTurns },
    };
    if (origin.facing) result["facing"] = static_cast<uint8_t>(*origin.facing);
    if (!origin.carriedGems.empty()) result["carriedGems"] = origin.carriedGems;
    return result;
}

template <typename Json>
[[nodiscard]] GameState::CrystalOrigin crystalOriginFromJson(
    const Json& value, TileType type)
{
    if (!tileTypeIsCrystal(type) || !value.is_object() ||
        value.size() != 4 + static_cast<std::size_t>(value.contains("facing")) +
                static_cast<std::size_t>(value.contains("carriedGems")) ||
        !value.contains("character") || !value.contains("controller") ||
        !value.contains("abilityGrants") || !value.contains("quarterTurns")) {
        throw std::runtime_error("Invalid crystal origin");
    }
    const auto number = [&](const char* key, uint64_t maximum) {
        const auto& item = value.at(key);
        if (!item.is_number_integer() ||
            (!item.is_number_unsigned() && item.template get<int64_t>() < 0) ||
            item.template get<uint64_t>() > maximum) {
            throw std::runtime_error("Invalid crystal origin number");
        }
        return item.template get<uint64_t>();
    };
    GameState::CrystalOrigin origin;
    if (!value.at("character").is_null()) {
        origin.character = characterTypeFromName(
            value.at("character").template get<std::string>());
        if (!origin.character) throw std::runtime_error("Invalid crystal origin character");
    }
    origin.controller = number("controller", std::numeric_limits<EntityId>::max());
    origin.abilityGrants = CharacterAbilityGrants::unpack(
        static_cast<uint32_t>(number("abilityGrants", CharacterAbilityGrants::maxPacked)));
    origin.quarterTurns = static_cast<uint8_t>(number("quarterTurns", 3));
    if (value.contains("facing")) {
        origin.facing = static_cast<MoveDirection>(number("facing", static_cast<uint8_t>(MoveDirection::Right)));
    }
    if (value.contains("carriedGems")) {
        origin.carriedGems = carriedGemsFromJson(value.at("carriedGems"));
    }
    if ((!origin.character && (origin.controller != invalidEntityId ||
             origin.abilityGrants.packed() != 0 || origin.facing || !origin.carriedGems.empty())) ||
        (type == TileType::SkippingCrystal) != (origin.character == CharacterType::Ranger)) {
        throw std::runtime_error("Crystal origin does not match its rock");
    }
    return origin;
}

} // namespace sokoban
