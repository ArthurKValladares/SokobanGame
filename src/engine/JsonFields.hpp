#pragma once

#include "engine/JsonValues.hpp"
#include "engine/Lookup.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

// Structures kept as JSON, from one description of each for both directions.
//
// The description is a function in the structure's namespace that names its
// properties, in the order they are written in:
//
//     template <class Archive>
//     void fields(Archive& json, Field<Archive, Lamp>& lamp)
//     {
//         json("cell", lamp.cell);
//         json.optional("flicker", lamp.flicker);
//         json.check(lamp.flicker >= 0.0f, "a lamp cannot flicker backwards");
//     }
//
// readJson() fills a structure with it and writeJson() writes one. Reading
// refuses what fails a check and properties without a name here.
//
// A style tells formats apart that write the same structure differently.
// `Style::omitsEmpty` says what happens to `sparse` properties,
// `Style::checksWriting` whether writing refuses what reading would, and
// `Style::sortsNames` whether to write in the order of the names instead.
namespace sokoban {

// Where a value is in its document. Only an error writes it out.
struct JsonPlace {
    const JsonPlace* parent = nullptr;
    std::string_view name;
    std::size_t index = std::string_view::npos;

    [[nodiscard]] std::string text() const
    {
        std::string result = parent ? parent->text() : std::string {};
        if (index != std::string_view::npos) return result + '[' + std::to_string(index) + ']';
        if (!result.empty()) result += '.';
        return result.append(name);
    }
};

[[noreturn]] inline void failAt(const JsonPlace& place, std::string_view problem)
{
    throw std::runtime_error(place.text() + ": " + std::string(problem));
}

template <class Archive, class T>
using Field = std::conditional_t<Archive::reading, T, const T>;

// How a value is kept that is another type in JSON, such as a name or number:
// `to(value)`, and `from(kept)` with nothing for what it cannot be.
template <class Style, class T>
struct JsonForm;

namespace jsonFields {

// `emplace()` that a nested struct with member initializers can use as well:
// Clang may take one for not constructible.
template <class T>
T& engage(std::optional<T>& value)
{
    value = T {};
    return *value;
}
template <class T>
inline constexpr bool isOptional = false;
template <class T>
inline constexpr bool isOptional<std::optional<T>> = true;
template <class T>
inline constexpr bool isList = false;
template <class T>
inline constexpr bool isList<std::vector<T>> = true;
template <class T, std::size_t size>
inline constexpr bool isList<std::array<T, size>> = true;

} // namespace jsonFields

template <class Style, class Json, class T>
void readJson(const Json& json, T& value, const JsonPlace& place);
template <class Style, class T>
void writeJson(std::string& text, const T& value, const JsonPlace& place);
template <class Style, class Json>
void readJsonObject(const Json& json, const JsonPlace& place, const auto& describe);
template <class Style>
void writeJsonObject(std::string& text, const JsonPlace& place, const auto& describe);

template <class Style, class Json>
class JsonReader {
public:
    static constexpr bool reading = true;

    JsonReader(const Json& object, const JsonPlace& place) : object_(object), place_(place)
    {
        if (!object.is_object()) failAt(place, "has to be an object");
    }

    // A property that is always there.
    template <class T>
    void operator()(std::string_view key, T& value)
    {
        readJson<Style>(required(key), value, { &place_, key });
    }
    // The same, with its description given here.
    void object(std::string_view key, const auto& describe)
    {
        readJsonObject<Style>(required(key), { &place_, key }, describe);
    }
    // One that is left out while it has its default value.
    template <class T>
    void optional(std::string_view key, T& value)
    {
        const Json* json = find(key);
        if (!json) return;
        if constexpr (jsonFields::isOptional<T>) readJson<Style>(*json, jsonFields::engage(value), { &place_, key });
        else readJson<Style>(*json, value, { &place_, key });
    }
    // One that only some styles leave out then.
    void sparse(std::string_view key, auto& value)
    {
        if constexpr (Style::omitsEmpty) optional(key, value);
        else (*this)(key, value);
    }
    void check(bool fits, std::string_view problem) const
    {
        if (!fits) failAt(place_, problem);
    }
    // For what older files do not have. A writer always answers yes.
    [[nodiscard]] bool has(std::string_view key) const { return object_.contains(key); }

    // To be called when everything has been read.
    void refuseOthers() const
    {
        if (found_ == object_.size()) return;
        const auto known = std::span(names_).first(count_);
        for (const auto& [key, value] : object_.items()) {
            if (!contains(known, key)) {
                failAt(place_, "has an unknown property '" + key + "'");
            }
        }
    }

private:
    const Json* find(std::string_view key)
    {
        names_.at(count_++) = key;
        const auto found = object_.find(key);
        if (found == object_.end()) return nullptr;
        ++found_;
        return &*found;
    }
    const Json& required(std::string_view key)
    {
        const Json* json = find(key);
        if (!json) failAt(place_, "needs the property '" + std::string(key) + "'");
        return *json;
    }

    const Json& object_;
    const JsonPlace& place_;
    std::array<std::string_view, 64> names_;
    std::size_t count_ = 0;
    std::size_t found_ = 0;
};

// Has the same functions, for writing. It writes text directly: a save can
// hold a long undo history, whose document would take far more memory.
template <class Style>
class JsonWriter {
public:
    static constexpr bool reading = false;

    JsonWriter(std::string& text, const JsonPlace& place) : text_(text), place_(place) {}

    template <class T>
    void operator()(std::string_view key, const T& value)
    {
        name(key);
        writeJson<Style>(text_, value, { &place_, key });
    }
    void object(std::string_view key, const auto& describe)
    {
        name(key);
        writeJsonObject<Style>(text_, { &place_, key }, describe);
    }
    template <class T>
    void optional(std::string_view key, const T& value)
    {
        if (value != T {}) (*this)(key, value);
    }
    void sparse(std::string_view key, const auto& value)
    {
        if constexpr (Style::omitsEmpty) optional(key, value);
        else (*this)(key, value);
    }
    void check(bool fits, std::string_view problem) const
    {
        if (Style::checksWriting && !fits) failAt(place_, problem);
    }
    [[nodiscard]] static constexpr bool has(std::string_view) { return true; }

    // To be called when everything has been written.
    void sortNames()
    {
        if (std::ranges::is_sorted(properties_, {}, &Property::name)) return;
        for (std::size_t i = 0; i < properties_.size(); ++i) {
            const bool last = i + 1 == properties_.size();
            properties_[i].size = (last ? text_.size() : properties_[i + 1].begin - 1) - properties_[i].begin;
        }
        const std::size_t start = properties_.front().begin;
        const std::string written = text_.substr(start);
        std::ranges::sort(properties_, {}, &Property::name);
        text_.resize(start);
        for (const Property& property : properties_) {
            if (text_.size() != start) text_ += ',';
            text_.append(written, property.begin - start, property.size);
        }
    }

private:
    struct Property {
        std::string_view name;
        std::size_t begin = 0;
        std::size_t size = 0;
    };

    void name(std::string_view key)
    {
        if (!first_) text_ += ',';
        first_ = false;
        if constexpr (Style::sortsNames) properties_.push_back({ key, text_.size() });
        text_.append(1, '"').append(key).append("\":");
    }

    std::string& text_;
    const JsonPlace& place_;
    bool first_ = true;
    std::vector<Property> properties_;
};

// The two directions for an object that is described where it is used.
template <class Style, class Json>
void readJsonObject(const Json& json, const JsonPlace& place, const auto& describe)
{
    JsonReader<Style, Json> reader(json, place);
    describe(reader);
    reader.refuseOthers();
}

template <class Style>
void writeJsonObject(std::string& text, const JsonPlace& place, const auto& describe)
{
    text += '{';
    JsonWriter<Style> writer(text, place);
    describe(writer);
    if constexpr (Style::sortsNames) writer.sortNames();
    text += '}';
}

template <class Style, class Json, class T>
void readJson(const Json& json, T& value, const JsonPlace& place)
{
    if constexpr (requires { JsonForm<Style, T>::to(value); }) {
        using Kept = std::decay_t<decltype(JsonForm<Style, T>::to(value))>;
        std::conditional_t<std::same_as<Kept, std::string_view>, std::string, Kept> kept {};
        readJson<Style>(json, kept, place);
        const std::optional<T> found = JsonForm<Style, T>::from(kept);
        if (!found) failAt(place, "cannot be " + json.dump());
        value = *found;
    } else if constexpr (std::same_as<T, bool>) {
        if (!json.is_boolean()) failAt(place, "has to be true or false");
        value = json.template get<bool>();
    } else if constexpr (std::integral<T>) {
        const std::optional<T> number = wholeNumber<T>(json);
        if (!number) failAt(place, json.is_number_integer() ? "is out of range" : "has to be a whole number");
        value = *number;
    } else if constexpr (std::floating_point<T>) {
        if (!json.is_number()) failAt(place, "has to be a number");
        value = json.template get<T>();
        if (!std::isfinite(value)) failAt(place, "is out of range");
    } else if constexpr (std::same_as<T, std::string>) {
        if (!json.is_string()) failAt(place, "has to be text");
        value = json.template get<std::string>();
    } else if constexpr (jsonFields::isOptional<T>) {
        if (json.is_null()) value.reset();
        else readJson<Style>(json, jsonFields::engage(value), place);
    } else if constexpr (jsonFields::isList<T>) {
        if (!json.is_array()) failAt(place, "has to be a list");
        if constexpr (requires { value.resize(json.size()); }) value.resize(json.size());
        if (json.size() != value.size()) failAt(place, "has to have " + std::to_string(value.size()) + " items");
        for (std::size_t i = 0; i < value.size(); ++i) readJson<Style>(json[i], value[i], { &place, {}, i });
    } else {
        readJsonObject<Style>(json, place, [&](auto& archive) { fields(archive, value); });
    }
}

template <class Style, class T>
void writeJson(std::string& text, const T& value, const JsonPlace& place)
{
    if constexpr (requires { JsonForm<Style, T>::to(value); }) {
        writeJson<Style>(text, JsonForm<Style, T>::to(value), place);
    } else if constexpr (std::same_as<T, bool>) {
        text += value ? "true" : "false";
    } else if constexpr (std::is_arithmetic_v<T>) {
        if constexpr (std::floating_point<T>) {
            if (!std::isfinite(value)) failAt(place, "has to be finite");
        }
        // The shortest text that is read as the same number.
        std::array<char, 32> digits;
        const auto end = std::to_chars(digits.data(), digits.data() + digits.size(), value).ptr;
        text.append(digits.data(), end);
    } else if constexpr (std::convertible_to<T, std::string_view>) {
        jsonText(value, [&](std::string_view piece) { text += piece; });
    } else if constexpr (jsonFields::isOptional<T> || std::is_pointer_v<T>) {
        if (value) writeJson<Style>(text, *value, place);
        else text += "null";
    } else if constexpr (jsonFields::isList<T>) {
        text += '[';
        for (std::size_t i = 0; i < value.size(); ++i) {
            if (i != 0) text += ',';
            writeJson<Style>(text, value[i], { &place, {}, i });
        }
        text += ']';
    } else {
        writeJsonObject<Style>(text, place, [&](auto& archive) { fields(archive, value); });
    }
}

} // namespace sokoban
