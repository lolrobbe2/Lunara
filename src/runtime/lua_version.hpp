#pragma once

#include <cstdint>
#include <string_view>

namespace lunara::runtime {
enum class LuaVersion : std::uint16_t
{
    Lua50 = 500,
    Lua51 = 501,
    Lua52 = 502,
    Lua53 = 503,
    Lua54 = 504,
    Lua55 = 505
};

constexpr bool isAtLeast(LuaVersion version, LuaVersion minimum) noexcept
{
    return static_cast<std::uint16_t>(version) >= static_cast<std::uint16_t>(minimum);
}

constexpr std::string_view versionName(LuaVersion version) noexcept
{
    switch (version) {
    case LuaVersion::Lua51:
        return "5.1";
    case LuaVersion::Lua52:
        return "5.2";
    case LuaVersion::Lua53:
        return "5.3";
    case LuaVersion::Lua54:
        return "5.4";
    case LuaVersion::Lua55:
        return "5.5";
    }

    return "unknown";
}
} // namespace lunara::runtime