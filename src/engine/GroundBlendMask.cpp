#include "engine/GroundBlendMask.hpp"

#include "engine/SplatCanvas.hpp"
#include "engine/render/PngWriter.hpp"

#include <array>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace sokoban {
namespace {
// Accommodate older narrow, long boards within the same pixel budget as the
// largest new Maker board. 4096 is the guaranteed Vulkan 2D texture dimension.
constexpr uint32_t maximumDimension = 4096;
constexpr uint64_t maximumSide = uint64_t { 64 } * SplatCanvas::texelsPerTile;
constexpr uint64_t maximumBytes = maximumSide * maximumSide * 4;
constexpr std::string_view hexadecimal = "0123456789abcdef";
} // namespace

struct GroundBlendMask::Data {
    explicit Data(ImageData image) : pixels(std::move(image)) {}
    ImageData pixels;
    mutable std::once_flag encoded;
    mutable std::string png;
};

bool GroundBlendMask::supportsBoardDimensions(uint32_t widthTiles, uint32_t heightTiles) noexcept
{
    return widthTiles && heightTiles &&
        widthTiles <= maximumDimension / SplatCanvas::texelsPerTile &&
        heightTiles <= maximumDimension / SplatCanvas::texelsPerTile &&
        uint64_t{widthTiles} * heightTiles * SplatCanvas::texelsPerTile * SplatCanvas::texelsPerTile * 4 <= maximumBytes;
}

GroundBlendMask GroundBlendMask::fromImage(ImageData image)
{
    if (!image.width || !image.height || image.width > maximumDimension || image.height > maximumDimension ||
        image.rgba.size() > maximumBytes || image.rgba.size() != uint64_t{image.width} * image.height * 4 ||
        image.sourceChannels != 4)
        throw std::runtime_error("Invalid RGBA ground blend mask dimensions or channels.");
    GroundBlendMask mask;
    mask.data_ = std::make_shared<Data>(std::move(image));
    return mask;
}

const ImageData& GroundBlendMask::image() const { return data_->pixels; }

bool GroundBlendMask::operator==(const GroundBlendMask& other) const
{
    return sharesImage(other) || (data_ && other.data_ && image().width == other.image().width &&
        image().height == other.image().height && image().rgba == other.image().rgba);
}

const std::string& GroundBlendMask::pngHex() const
{
    std::call_once(data_->encoded, [&] {
        const auto& image = data_->pixels;
        std::vector<uint8_t> pixels(image.rgba.size());
        std::memcpy(pixels.data(), image.rgba.data(), pixels.size());
        const auto bytes = encodeRgbaPng(image.width, image.height, pixels);
        std::string text(bytes.size() * 2, '0');
        for (size_t i = 0; i < bytes.size(); ++i) {
            const auto value = std::to_integer<unsigned>(bytes[i]);
            text[2 * i] = hexadecimal[value >> 4];
            text[2 * i + 1] = hexadecimal[value & 15];
        }
        data_->png = std::move(text);
    });
    return data_->png;
}

GroundBlendMask GroundBlendMask::fromPngHex(std::string_view encoded)
{
    if (encoded.size() < 52 || encoded.size() % 2 || encoded.size() > 4 * maximumBytes)
        throw std::runtime_error("Invalid ground blend mask encoding length.");
    std::vector<std::byte> bytes(encoded.size() / 2);
    for (size_t i = 0; i < bytes.size(); ++i) {
        const auto hi = hexadecimal.find(encoded[2 * i]);
        const auto lo = hexadecimal.find(encoded[2 * i + 1]);
        if (hi == std::string_view::npos || lo == std::string_view::npos)
            throw std::runtime_error("Invalid ground blend mask hex digit.");
        bytes[i] = static_cast<std::byte>((hi << 4) | lo);
    }
    constexpr std::array<uint8_t, 8> signature { 137, 80, 78, 71, 13, 10, 26, 10 };
    if (std::memcmp(bytes.data(), signature.data(), signature.size()) != 0 ||
        bytes[24] != std::byte{8} || bytes[25] != std::byte{6} ||
        inspectRgbaImagePayloadBytes(bytes, "ground blend mask") > maximumBytes)
        throw std::runtime_error("Expected a board-sized 8-bit RGBA PNG for the ground blend mask.");
    return fromImage(loadRgbaImage(bytes, "ground blend mask"));
}

} // namespace sokoban
