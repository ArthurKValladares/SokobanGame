#pragma once

#include "engine/render/ImageData.hpp"

#include <memory>
#include <string>

namespace sokoban {

// Copies of a document or an undo record share the immutable RGBA weights.
// The level record carries the compressed image, so it travels with the screen.
class GroundBlendMask {
public:
    [[nodiscard]] static bool supportsBoardDimensions(uint32_t widthTiles, uint32_t heightTiles) noexcept;
    [[nodiscard]] static GroundBlendMask fromImage(ImageData image);
    [[nodiscard]] static GroundBlendMask fromPngHex(std::string_view encoded);
    [[nodiscard]] explicit operator bool() const { return data_ != nullptr; }
    [[nodiscard]] const ImageData& image() const;
    [[nodiscard]] const std::string& pngHex() const;
    [[nodiscard]] bool sharesImage(const GroundBlendMask& other) const { return data_ == other.data_; }
    [[nodiscard]] bool operator==(const GroundBlendMask& other) const;

private:
    struct Data;
    std::shared_ptr<const Data> data_;
};

struct GroundMaskPreview {
    uint32_t screen = 0;
    std::size_t mapIndex = 0;
    GroundBlendMask mask;
};

} // namespace sokoban
