#include "engine/render/RuntimeTextureCatalogCache.hpp"

#include "engine/PathText.hpp"

#include <array>
#include <exception>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>

namespace sokoban {
namespace {

constexpr std::array<std::byte, 8> cacheMagic {
    static_cast<std::byte>('S'), static_cast<std::byte>('O'),
    static_cast<std::byte>('K'), static_cast<std::byte>('O'),
    static_cast<std::byte>('T'), static_cast<std::byte>('X'),
    static_cast<std::byte>('C'), static_cast<std::byte>('T'),
};
// The layout of the file. What its contents mean is the catalog revision's.
constexpr uint32_t cacheFormatVersion = 1;
// A few hundred models come to some tens of kilobytes. The limit only keeps
// a damaged length from being taken at its word.
constexpr std::size_t maximumFileBytes = std::size_t { 16 } * 1024U * 1024U;

enum class SourceKind : uint8_t {
    External,
    BufferView,
    DataUri,
};

uint64_t checksum(std::span<const std::byte> bytes)
{
    uint64_t digest = 14695981039346656037ULL;
    for (const std::byte value : bytes) {
        digest ^= std::to_integer<uint8_t>(value);
        digest *= 1099511628211ULL;
    }
    return digest;
}

class Writer {
public:
    void u8(uint8_t value) { bytes_.push_back(static_cast<std::byte>(value)); }

    void u32(uint32_t value) { integer(value); }

    void u64(uint64_t value) { integer(value); }

    void count(std::size_t value)
    {
        if (value > std::numeric_limits<uint32_t>::max()) {
            throw std::length_error(
                "texture catalog cache field is too large");
        }
        u32(static_cast<uint32_t>(value));
    }

    void flag(bool value) { u8(value ? uint8_t { 1 } : uint8_t { 0 }); }

    void text(std::string_view value)
    {
        count(value.size());
        const auto* data = reinterpret_cast<const std::byte*>(value.data());
        bytes_.insert(bytes_.end(), data, data + value.size());
    }

    // The native spelling, so that a path read back is the path written and
    // not merely one that compares equal to it.
    void path(const std::filesystem::path& value) { text(pathText(value)); }

    void raw(std::span<const std::byte> value)
    {
        bytes_.insert(bytes_.end(), value.begin(), value.end());
    }

    [[nodiscard]] std::span<const std::byte> bytes() const { return bytes_; }
    [[nodiscard]] std::vector<std::byte> take() { return std::move(bytes_); }

private:
    template <typename Integer>
    void integer(Integer value)
    {
        static_assert(std::is_unsigned_v<Integer>);
        for (std::size_t index = 0; index < sizeof(Integer); ++index) {
            bytes_.push_back(static_cast<std::byte>(
                (value >> (index * 8U)) & static_cast<Integer>(0xffU)));
        }
    }

    std::vector<std::byte> bytes_;
};

// Thrown for anything a file this code wrote could not contain. Never leaves
// decodeRuntimeTextureCatalogSnapshot.
struct Malformed {};

class Reader {
public:
    explicit Reader(std::span<const std::byte> bytes)
        : bytes_(bytes)
    {
    }

    [[nodiscard]] std::size_t remaining() const
    {
        return bytes_.size() - offset_;
    }

    [[nodiscard]] std::span<const std::byte> rest() const
    {
        return bytes_.subspan(offset_);
    }

    uint8_t u8()
    {
        need(1);
        return std::to_integer<uint8_t>(bytes_[offset_++]);
    }

    uint32_t u32() { return integer<uint32_t>(); }

    uint64_t u64() { return integer<uint64_t>(); }

    // A count of things that each take at least one byte, so a count beyond
    // what is left is damage and is never used to size an allocation.
    std::size_t count()
    {
        const uint32_t value = u32();
        if (value > remaining()) {
            throw Malformed {};
        }
        return value;
    }

    std::string text()
    {
        const std::size_t size = count();
        std::string value(
            reinterpret_cast<const char*>(bytes_.data() + offset_), size);
        offset_ += size;
        return value;
    }

    std::filesystem::path path()
    {
        const std::string value = text();
        return std::filesystem::path(std::u8string(
            reinterpret_cast<const char8_t*>(value.data()), value.size()));
    }

    bool flag()
    {
        const uint8_t value = u8();
        if (value > 1U) {
            throw Malformed {};
        }
        return value == 1U;
    }

    // `last` is the enumeration's final enumerator; the values are dense.
    template <typename Enumeration>
    Enumeration enumeration(Enumeration last)
    {
        const uint8_t value = u8();
        if (value > static_cast<uint8_t>(last)) {
            throw Malformed {};
        }
        return static_cast<Enumeration>(value);
    }

private:
    void need(std::size_t size) const
    {
        if (remaining() < size) {
            throw Malformed {};
        }
    }

    template <typename Integer>
    Integer integer()
    {
        static_assert(std::is_unsigned_v<Integer>);
        need(sizeof(Integer));
        Integer value = 0;
        for (std::size_t index = 0; index < sizeof(Integer); ++index) {
            value |= static_cast<Integer>(
                         std::to_integer<uint8_t>(bytes_[offset_++]))
                << (index * 8U);
        }
        return value;
    }

    std::span<const std::byte> bytes_;
    std::size_t offset_ = 0;
};

void writeIdentity(Writer& writer, const TextureSourceIdentity& identity)
{
    std::visit(
        [&writer](const auto& source) {
            using Source = std::decay_t<decltype(source)>;
            if constexpr (std::is_same_v<Source, ExternalTextureSource>) {
                writer.u8(static_cast<uint8_t>(SourceKind::External));
                writer.path(source.path);
            } else if constexpr (
                std::is_same_v<Source, GltfBufferViewTextureSource>) {
                writer.u8(static_cast<uint8_t>(SourceKind::BufferView));
                writer.path(source.document);
                writer.u32(source.bufferViewIndex);
                writer.text(source.mimeType);
            } else {
                writer.u8(static_cast<uint8_t>(SourceKind::DataUri));
                writer.text(source.uri);
            }
        },
        identity.source);
    const TextureInterpretation& interpretation = identity.interpretation;
    writer.u8(static_cast<uint8_t>(interpretation.colorSpace));
    writer.u8(static_cast<uint8_t>(interpretation.wrapU));
    writer.u8(static_cast<uint8_t>(interpretation.wrapV));
    writer.u8(static_cast<uint8_t>(interpretation.magFilter));
    writer.u8(static_cast<uint8_t>(interpretation.minFilter));
    writer.flag(interpretation.splatWeights);
}

TextureSourceIdentity readIdentity(Reader& reader)
{
    TextureSourceIdentity identity;
    switch (reader.enumeration(SourceKind::DataUri)) {
    case SourceKind::External:
        identity.source = ExternalTextureSource { reader.path() };
        break;
    case SourceKind::BufferView: {
        GltfBufferViewTextureSource source;
        source.document = reader.path();
        source.bufferViewIndex = reader.u32();
        source.mimeType = reader.text();
        identity.source = std::move(source);
        break;
    }
    case SourceKind::DataUri:
        identity.source = DataUriTextureSource { reader.text() };
        break;
    }
    TextureInterpretation& interpretation = identity.interpretation;
    interpretation.colorSpace =
        reader.enumeration(TextureColorSpace::Linear);
    interpretation.wrapU = reader.enumeration(TextureAddressMode::Repeat);
    interpretation.wrapV = reader.enumeration(TextureAddressMode::Repeat);
    interpretation.magFilter =
        reader.enumeration(TextureMagnificationFilter::Linear);
    interpretation.minFilter =
        reader.enumeration(TextureMinificationFilter::LinearMipmapLinear);
    interpretation.splatWeights = reader.flag();
    return identity;
}

void writeOptionalIndex(Writer& writer, const std::optional<uint32_t>& index)
{
    writer.flag(index.has_value());
    if (index) {
        writer.u32(*index);
    }
}

} // namespace

// The one place outside collection that reads and writes a catalog's members.
struct RuntimeTextureCatalogSnapshotCodec {
    static void write(Writer& writer, const RuntimeTextureCatalog& catalog)
    {
        writer.u32(catalog.manifestTextureCount_);
        writer.count(catalog.textures_.size());
        for (const RuntimeTextureDefinition& texture : catalog.textures_) {
            writeIdentity(writer, texture.identity);
            writer.text(texture.label);
            writer.flag(texture.manifestOwned);
        }
        writer.count(catalog.models_.size());
        for (const RuntimeModelTextures& model : catalog.models_) {
            writer.count(model.requiredTextures.size());
            for (const uint32_t texture : model.requiredTextures) {
                writer.u32(texture);
            }
            writer.count(model.primitiveMaterials.size());
            for (const PrimitiveMaterialBinding& binding :
                 model.primitiveMaterials) {
                writer.u32(binding.textureIndex);
                writer.u32(binding.flags);
                writer.flag(binding.bindBaseColorTexture);
                writeOptionalIndex(writer, binding.normalTextureIndex);
                writeOptionalIndex(
                    writer, binding.metallicRoughnessTextureIndex);
                writeOptionalIndex(writer, binding.emissiveTextureIndex);
                writeOptionalIndex(writer, binding.occlusionTextureIndex);
            }
            writer.u8(static_cast<uint8_t>(model.materialMode));
            writer.u64(model.preparedBytes);
        }
        writer.count(catalog.animationPreparedBytes_.size());
        for (const uint64_t bytes : catalog.animationPreparedBytes_) {
            writer.u64(bytes);
        }
    }

    static RuntimeTextureCatalog read(Reader& reader)
    {
        RuntimeTextureCatalog catalog;
        catalog.manifestTextureCount_ = reader.u32();
        const std::size_t textureCount = reader.count();
        if (catalog.manifestTextureCount_ > textureCount) {
            throw Malformed {};
        }
        catalog.textures_.reserve(textureCount);
        for (std::size_t index = 0; index < textureCount; ++index) {
            RuntimeTextureDefinition texture;
            texture.identity = readIdentity(reader);
            texture.label = reader.text();
            texture.manifestOwned = reader.flag();
            catalog.textures_.push_back(std::move(texture));
        }

        // Every index a catalog holds names one of its own textures. One that
        // does not would be followed off the end of the descriptor mapping.
        const auto textureIndex = [&reader, textureCount] {
            const uint32_t index = reader.u32();
            if (index >= textureCount) {
                throw Malformed {};
            }
            return index;
        };
        const auto optionalIndex =
            [&reader, &textureIndex]() -> std::optional<uint32_t> {
            if (!reader.flag()) {
                return std::nullopt;
            }
            return textureIndex();
        };

        const std::size_t modelCount = reader.count();
        catalog.models_.reserve(modelCount);
        for (std::size_t index = 0; index < modelCount; ++index) {
            RuntimeModelTextures model;
            const std::size_t requiredCount = reader.count();
            model.requiredTextures.reserve(requiredCount);
            for (std::size_t required = 0; required < requiredCount;
                 ++required) {
                model.requiredTextures.push_back(textureIndex());
            }
            const std::size_t materialCount = reader.count();
            model.primitiveMaterials.reserve(materialCount);
            for (std::size_t material = 0; material < materialCount;
                 ++material) {
                PrimitiveMaterialBinding binding;
                // Meaningful, and so checked, only when it is bound.
                binding.textureIndex = reader.u32();
                binding.flags = reader.u32();
                binding.bindBaseColorTexture = reader.flag();
                if (binding.bindBaseColorTexture &&
                    binding.textureIndex >= textureCount) {
                    throw Malformed {};
                }
                binding.normalTextureIndex = optionalIndex();
                binding.metallicRoughnessTextureIndex = optionalIndex();
                binding.emissiveTextureIndex = optionalIndex();
                binding.occlusionTextureIndex = optionalIndex();
                model.primitiveMaterials.push_back(binding);
            }
            model.materialMode = reader.enumeration(ModelMaterialMode::Auto);
            model.preparedBytes = reader.u64();
            catalog.models_.push_back(std::move(model));
        }

        const std::size_t animationCount = reader.count();
        catalog.animationPreparedBytes_.reserve(animationCount);
        for (std::size_t index = 0; index < animationCount; ++index) {
            catalog.animationPreparedBytes_.push_back(reader.u64());
        }
        return catalog;
    }
};

std::vector<std::byte> encodeRuntimeTextureCatalogSnapshot(
    uint64_t manifestDigest,
    std::span<const RuntimeTextureCatalogSnapshot::Document> documents,
    const RuntimeTextureCatalog& catalog,
    std::string_view revision,
    std::span<const uint64_t> elementBytes)
{
    Writer payload;
    payload.text(revision);
    payload.count(elementBytes.size());
    for (const uint64_t bytes : elementBytes) {
        payload.u64(bytes);
    }
    payload.u64(manifestDigest);
    payload.count(documents.size());
    for (const RuntimeTextureCatalogSnapshot::Document& document : documents) {
        payload.path(document.path);
        payload.u64(document.fileBytes);
        payload.u64(static_cast<uint64_t>(document.modifiedTicks));
    }
    RuntimeTextureCatalogSnapshotCodec::write(payload, catalog);

    Writer file;
    file.raw(cacheMagic);
    file.u32(cacheFormatVersion);
    file.u64(static_cast<uint64_t>(payload.bytes().size()));
    file.u64(checksum(payload.bytes()));
    file.raw(payload.bytes());
    return file.take();
}

std::vector<std::byte> encodeRuntimeTextureCatalogSnapshot(
    uint64_t manifestDigest,
    std::span<const RuntimeTextureCatalogSnapshot::Document> documents,
    const RuntimeTextureCatalog& catalog)
{
    return encodeRuntimeTextureCatalogSnapshot(
        manifestDigest,
        documents,
        catalog,
        runtimeTextureCatalogRevision,
        runtimeTextureCatalogElementBytes());
}

std::optional<RuntimeTextureCatalogSnapshot>
decodeRuntimeTextureCatalogSnapshot(
    std::span<const std::byte> file,
    std::string_view revision,
    std::span<const uint64_t> elementBytes)
{
    if (file.size() > maximumFileBytes) {
        return std::nullopt;
    }
    try {
        Reader envelope(file);
        for (const std::byte expected : cacheMagic) {
            if (envelope.u8() != std::to_integer<uint8_t>(expected)) {
                return std::nullopt;
            }
        }
        if (envelope.u32() != cacheFormatVersion) {
            return std::nullopt;
        }
        const uint64_t payloadBytes = envelope.u64();
        const uint64_t payloadChecksum = envelope.u64();
        const std::span<const std::byte> payload = envelope.rest();
        if (payloadBytes != payload.size() ||
            payloadChecksum != checksum(payload)) {
            return std::nullopt;
        }

        Reader reader(payload);
        if (reader.text() != revision ||
            reader.count() != elementBytes.size()) {
            return std::nullopt;
        }
        for (const uint64_t expected : elementBytes) {
            if (reader.u64() != expected) {
                return std::nullopt;
            }
        }

        RuntimeTextureCatalogSnapshot snapshot;
        snapshot.manifestDigest = reader.u64();
        const std::size_t documentCount = reader.count();
        snapshot.documents.reserve(documentCount);
        for (std::size_t index = 0; index < documentCount; ++index) {
            RuntimeTextureCatalogSnapshot::Document document;
            document.path = reader.path();
            document.fileBytes = reader.u64();
            document.modifiedTicks = static_cast<int64_t>(reader.u64());
            snapshot.documents.push_back(std::move(document));
        }
        snapshot.catalog = RuntimeTextureCatalogSnapshotCodec::read(reader);
        if (reader.remaining() != 0) {
            return std::nullopt;
        }
        return snapshot;
    } catch (const Malformed&) {
        return std::nullopt;
    } catch (const std::exception&) {
        // A path whose bytes are not text this platform can convert.
        return std::nullopt;
    }
}

std::optional<RuntimeTextureCatalogSnapshot>
decodeRuntimeTextureCatalogSnapshot(std::span<const std::byte> file)
{
    return decodeRuntimeTextureCatalogSnapshot(
        file,
        runtimeTextureCatalogRevision,
        runtimeTextureCatalogElementBytes());
}

std::optional<std::vector<std::byte>> readRuntimeTextureCatalogCacheFile(
    const std::filesystem::path& path)
{
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(path, error);
    if (error || size > maximumFileBytes) {
        return std::nullopt;
    }
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        return std::nullopt;
    }
    std::vector<std::byte> bytes(static_cast<std::size_t>(size));
    stream.read(
        reinterpret_cast<char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size()));
    if (!stream ||
        stream.gcount() != static_cast<std::streamsize>(bytes.size())) {
        return std::nullopt;
    }
    return bytes;
}

void writeRuntimeTextureCatalogCacheFile(
    const std::filesystem::path& path,
    std::span<const std::byte> file)
{
    if (file.size() > maximumFileBytes) {
        throw std::length_error("texture catalog cache exceeds its size limit");
    }
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    // Not atomicFile::write, which waits for the disk: nothing here is worth
    // a launch waiting for it. A file cut short by a crash fails its checksum
    // and costs one scan. Written beside its destination and renamed over it
    // so that a good file is never replaced by part of one.
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    try {
        {
            std::ofstream stream(
                temporary, std::ios::binary | std::ios::trunc);
            if (!stream) {
                throw std::runtime_error("cannot open " + pathText(temporary));
            }
            stream.write(
                reinterpret_cast<const char*>(file.data()),
                static_cast<std::streamsize>(file.size()));
            stream.close();
            if (!stream) {
                throw std::runtime_error(
                    "cannot write " + pathText(temporary));
            }
        }
        std::filesystem::rename(temporary, path);
    } catch (...) {
        std::error_code cleanupError;
        std::filesystem::remove(temporary, cleanupError);
        throw;
    }
}

} // namespace sokoban
