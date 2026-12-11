#pragma once

#include <runtime/language_features.hpp>
#include <string_view>

namespace lunara::runtime
{
    [[nodiscard]] constexpr std::string_view versionName(
        LuaVersion version) noexcept
    {
        switch (version)
        {
        case LuaVersion::Lua50:
            return "5.0";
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
