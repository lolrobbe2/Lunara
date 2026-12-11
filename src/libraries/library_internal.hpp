#pragma once

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <libraries/library_api.hpp>
#include <runtime/numeric.hpp>

namespace lunara::libraries::detail
{
    [[nodiscard]] inline const runtime::Value& argument(
        std::span<const runtime::Value> args, std::size_t index, std::string_view function)
    {
        if (index >= args.size())
        {
            throw std::runtime_error(std::string(function) + ": missing argument #"
                + std::to_string(index + 1U));
        }
        return args[index];
    }

    [[nodiscard]] inline runtime::TablePtr requireTable(
        std::span<const runtime::Value> args, std::size_t index, std::string_view function)
    {
        runtime::TablePtr table = argument(args, index, function).asTable();
        if (!table)
        {
            throw std::runtime_error(std::string(function) + ": table expected");
        }
        return table;
    }

    [[nodiscard]] inline const std::string& requireString(
        std::span<const runtime::Value> args, std::size_t index, std::string_view function)
    {
        const std::string* text = std::get_if<std::string>(&argument(args, index, function).storage());
        if (text == nullptr)
        {
            throw std::runtime_error(std::string(function) + ": string expected");
        }
        return *text;
    }

    [[nodiscard]] inline std::optional<std::int64_t> integerValue(
        const runtime::Value& value, runtime::LuaVersion version)
    {
        return runtime::NumericSemantics(version).toInteger(value);
    }

    [[nodiscard]] inline std::int64_t requireInteger(
        std::span<const runtime::Value> args, std::size_t index,
        runtime::LuaVersion version, std::string_view function)
    {
        const std::optional<std::int64_t> value = integerValue(
            argument(args, index, function), version);
        if (!value.has_value())
        {
            throw std::runtime_error(std::string(function) + ": integer expected");
        }
        return *value;
    }

    [[nodiscard]] inline double requireNumber(
        std::span<const runtime::Value> args, std::size_t index,
        runtime::LuaVersion version, std::string_view function)
    {
        const std::optional<double> value = runtime::NumericSemantics(version).toFloat(
            argument(args, index, function));
        if (!value.has_value())
        {
            throw std::runtime_error(std::string(function) + ": number expected");
        }
        return *value;
    }

    [[nodiscard]] inline std::size_t normalizeIndex(std::int64_t index, std::size_t length,
        bool allowEnd = false) noexcept
    {
        const std::int64_t signedLength = static_cast<std::int64_t>(length);
        std::int64_t normalized = index;
        if (normalized < 0)
        {
            normalized = signedLength + normalized + 1;
        }
        const std::int64_t maximum = signedLength + (allowEnd ? 1 : 0);
        if (normalized < 1)
        {
            return 0;
        }
        if (normalized > maximum)
        {
            return length + (allowEnd ? 1U : 0U);
        }
        return static_cast<std::size_t>(normalized);
    }

    [[nodiscard]] inline std::string valueString(const runtime::Value& value,
        runtime::LuaVersion version)
    {
        if (const std::string* text = std::get_if<std::string>(&value.storage()))
        {
            return *text;
        }
        if (value.isNumber())
        {
            return runtime::NumericSemantics(version).format(value);
        }
        return runtime::valueToString(value);
    }

    [[nodiscard]] inline runtime::Value numberValue(double number,
        runtime::LuaVersion version)
    {
        return runtime::NumericSemantics(version).normalize(runtime::Value(number));
    }

    [[nodiscard]] inline runtime::Value integerValue(std::int64_t number,
        runtime::LuaVersion version)
    {
        return runtime::NumericSemantics(version).normalize(runtime::Value(number));
    }

    inline void checkResultSize(std::size_t size, const StandardLibraryOptions& options,
        std::string_view function)
    {
        if (size > options.maximumStringBytes)
        {
            throw std::runtime_error(std::string(function) + ": result exceeds configured string limit");
        }
    }
}
