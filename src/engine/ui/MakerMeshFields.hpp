#pragma once

#include "engine/Puzzle.hpp"
#include "engine/text/MakerText.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace sokoban {

enum class MakerMeshField : uint8_t {
    PositionX, PositionY, PositionZ, RotationX, RotationY, RotationZ, ScaleX, ScaleY, ScaleZ,
    Intensity, Range, OffsetX, OffsetY, OffsetZ, ShadowBias, ShadowOpacity
};

struct MakerMeshFieldInfo {
    Text label;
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
        { MakerText::PositionX, -1000, 1000, &Decoration::position, &Vec3::x },
        { MakerText::PositionY, -1000, 1000, &Decoration::position, &Vec3::y },
        { MakerText::PositionZ, -1000, 1000, &Decoration::position, &Vec3::z },
        { MakerText::RotationXDegrees,
          -3600,
          3600,
          &Decoration::rotationDegrees,
          &Vec3::x },
        { MakerText::RotationYDegrees,
          -3600,
          3600,
          &Decoration::rotationDegrees,
          &Vec3::y },
        { MakerText::RotationZDegrees,
          -3600,
          3600,
          &Decoration::rotationDegrees,
          &Vec3::z },
        { MakerText::ScaleX, 0.001f, 100, &Decoration::scale, &Vec3::x },
        { MakerText::ScaleY, 0.001f, 100, &Decoration::scale, &Vec3::y },
        { MakerText::ScaleZ, 0.001f, 100, &Decoration::scale, &Vec3::z },
        { MakerText::LightIntensity,
          0,
          100,
          nullptr,
          nullptr,
          &Light::intensity },
        { MakerText::LightRangeTiles,
          0.05f,
          100,
          nullptr,
          nullptr,
          &Light::range },
        { MakerText::LightOffsetX, -100, 100, nullptr, &Vec3::x },
        { MakerText::LightOffsetY, -100, 100, nullptr, &Vec3::y },
        { MakerText::LightOffsetZ, -100, 100, nullptr, &Vec3::z },
        { MakerText::ShadowBiasWorldUnits,
          0,
          0.25f,
          nullptr,
          nullptr,
          &Light::shadowBias },
        { MakerText::ShadowOpacity,
          0,
          1,
          nullptr,
          nullptr,
          &Light::shadowOpacity },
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
