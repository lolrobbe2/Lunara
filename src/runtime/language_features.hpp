#pragma once

#include <runtime/lua_version.hpp>

#include <array>
#include <cstdint>
#include <string_view>

namespace lunara::runtime {
enum class LanguageFeature : std::uint8_t
{
    // Lua 5.2
    GotoAndLabels,
    LexicalEnvironmentUpvalue,

    // Lua 5.3
    IntegerSubtype,
    FloorDivisionOperator,
    BitwiseOperators,

    // Lua 5.4
    LocalConstAttribute,
    LocalCloseAttribute,
    GenericForClosingValue,

    // Lua 5.5
    GlobalDeclarations,
    NamedVarargTable,
    ReadOnlyForLoopVariables
};

struct LanguageFeatureInfo
{
    LanguageFeature  feature;
    LuaVersion       introducedIn;
    std::string_view name;
};

inline constexpr std::array<LanguageFeatureInfo, 11> LanguageFeatures = {
    {// Lua 5.2
     {LanguageFeature::GotoAndLabels, LuaVersion::Lua52, "goto statements and labels"},
     {LanguageFeature::LexicalEnvironmentUpvalue, LuaVersion::Lua52,
      "lexical environment upvalue (_ENV)"},

     // Lua 5.3
     {LanguageFeature::IntegerSubtype, LuaVersion::Lua53, "integer numeric subtype"},
     {LanguageFeature::FloorDivisionOperator, LuaVersion::Lua53, "floor division operator (//)"},
     {LanguageFeature::BitwiseOperators, LuaVersion::Lua53, "bitwise operators"},

     // Lua 5.4
     {LanguageFeature::LocalConstAttribute, LuaVersion::Lua54, "const local variables"},
     {LanguageFeature::LocalCloseAttribute, LuaVersion::Lua54, "to-be-closed local variables"},
     {LanguageFeature::GenericForClosingValue, LuaVersion::Lua54, "generic for closing value"},

     // Lua 5.5
     {LanguageFeature::GlobalDeclarations, LuaVersion::Lua55, "global declarations"},
     {LanguageFeature::NamedVarargTable, LuaVersion::Lua55, "named vararg tables"},
     {LanguageFeature::ReadOnlyForLoopVariables, LuaVersion::Lua55,
      "read-only for-loop variables"}}};

inline constexpr std::array<std::string_view, 21> Lua51Keywords = {
    "and",   "break", "do",  "else", "elseif", "end",    "false", "for",  "function", "if",   "in",
    "local", "nil",   "not", "or",   "repeat", "return", "then",  "true", "until",    "while"};


constexpr const LanguageFeatureInfo* featureInfo(LanguageFeature feature) noexcept
{
    for (const LanguageFeatureInfo& info : LanguageFeatures) {
        if (info.feature == feature) {
            return &info;
        }
    }

    return nullptr;
}

constexpr bool supports(LuaVersion version, LanguageFeature feature) noexcept
{
    const LanguageFeatureInfo* info = featureInfo(feature);

    return info != nullptr && isAtLeast(version, info->introducedIn);
}
constexpr bool isKeyword(std::string_view word, LuaVersion version) noexcept
{
    for (const std::string_view keyword : Lua51Keywords) {
        if (word == keyword) {
            return true;
        }
    }

    if (word == "goto" && supports(version, LanguageFeature::GotoAndLabels)) {
        return true;
    }

    if (word == "global" && supports(version, LanguageFeature::GlobalDeclarations)) {
        return true;
    }

    return false;
}
} // namespace lunara::runtime