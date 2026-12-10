#pragma once

#include "engine/Puzzle.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace sokoban {

enum class MakerMeshField : uint8_t {
    PositionX, PositionY, PositionZ, RotationX, RotationY, RotationZ, ScaleX, ScaleY, ScaleZ,
    Intensity, Range, OffsetX, OffsetY, OffsetZ, ShadowBias, ShadowOpacity
};

struct MakerMeshFieldInfo {
    std::string_view label;
    float minimum;
    float maximum;
    Vec3 Puzzle::Decoration::* transform = nullptr;
    float Vec3::* axis = nullptr;
    float Puzzle::Decoration::PointLight::* lightValue = nullptr;
};

inline const MakerMeshFieldInfo& makerMeshFieldInfo(MakerMeshField field)
{
    using Decoration = Puzzle::Decoration;
    using Light = Decoration::PointLight;
    static constexpr MakerMeshFieldInfo fields[] {
        { "Position X", -1000, 1000, &Decoration::position, &Vec3::x },
        { "Position Y", -1000, 1000, &Decoration::position, &Vec3::y },
        { "Position Z", -1000, 1000, &Decoration::position, &Vec3::z },
        { "Rotation X (degrees)", -3600, 3600, &Decoration::rotationDegrees, &Vec3::x },
        { "Rotation Y (degrees)", -3600, 3600, &Decoration::rotationDegrees, &Vec3::y },
        { "Rotation Z (degrees)", -3600, 3600, &Decoration::rotationDegrees, &Vec3::z },
        { "Scale X", 0.001f, 100, &Decoration::scale, &Vec3::x },
        { "Scale Y", 0.001f, 100, &Decoration::scale, &Vec3::y },
        { "Scale Z", 0.001f, 100, &Decoration::scale, &Vec3::z },
        { "Light intensity", 0, 100, nullptr, nullptr, &Light::intensity },
        { "Light range (tiles)", 0.05f, 100, nullptr, nullptr, &Light::range },
        { "Light offset X", -100, 100, nullptr, &Vec3::x },
        { "Light offset Y", -100, 100, nullptr, &Vec3::y },
        { "Light offset Z", -100, 100, nullptr, &Vec3::z },
        { "Shadow bias (world units)", 0, 0.25f, nullptr, nullptr, &Light::shadowBias },
        { "Shadow opacity", 0, 1, nullptr, nullptr, &Light::shadowOpacity },
    };
    return fields[static_cast<std::size_t>(field)];
}

// The light fields are available only while the selected decoration has a light.
template<class Decoration>
auto& makerMeshFieldComponent(Decoration& decoration, const MakerMeshFieldInfo& info)
{
    if (info.transform) return (decoration.*info.transform).*info.axis;
    if (info.lightValue) return (*decoration.pointLight).*info.lightValue;
    return decoration.pointLight->offset.*info.axis;
}

inline float makerMeshFieldValue(const Puzzle::Decoration& decoration, MakerMeshField field)
{
    return makerMeshFieldComponent(decoration, makerMeshFieldInfo(field));
}

inline void setMakerMeshFieldValue(Puzzle::Decoration& decoration, MakerMeshField field,
                                   float value, bool lockScale)
{
    const auto& info = makerMeshFieldInfo(field);
    if (lockScale && info.transform == &Puzzle::Decoration::scale)
        decoration.scale = { value, value, value };
    else
        makerMeshFieldComponent(decoration, info) = value;
}

} // namespace sokoban
