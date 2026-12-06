#pragma once

#include "engine/ScreenLighting.hpp"

#include <nlohmann/json.hpp>

namespace sokoban {

void to_json(nlohmann::json& object, const NamedLightingMood& mood);
void from_json(const nlohmann::json& object, NamedLightingMood& mood);

} // namespace sokoban
