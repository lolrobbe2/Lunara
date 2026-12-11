#pragma once

#include <cstdint>
#include <string_view>

namespace lunara::runtime
{
    /** @brief Lua language version selected for parsing and execution. */
    enum class LuaVersion : std::uint16_t
    {
        Lua50 = 500,
        Lua51 = 501,
        Lua52 = 502,
        Lua53 = 503,
        Lua54 = 504,
        Lua55 = 505
    };

    /** @brief Compares a language version with an inclusive minimum. */
    [[nodiscard]] constexpr bool isAtLeast(
        LuaVersion version, LuaVersion minimum) noexcept
    {
        return static_cast<std::uint16_t>(version)
            >= static_cast<std::uint16_t>(minimum);
    }

    /** @brief Language-level features whose availability changes by Lua version. */
    enum class LanguageFeature : std::uint8_t
    {
        GotoAndLabels,
        LexicalEnvironmentUpvalue,
        IntegerSubtype,
        FloorDivisionOperator,
        BitwiseOperators,
        LocalConstAttribute,
        LocalCloseAttribute,
        GenericForClosingValue,
        GlobalDeclarations,
        NamedVarargTable,
        ReadOnlyForLoopVariables
    };

    /** @brief Descriptive information about one language feature. */
    struct LanguageFeatureInfo final
    {
        LanguageFeature feature;
        LuaVersion introducedIn;
        std::string_view name;
    };

    /** @brief Returns whether a language feature exists in the selected version. */
    [[nodiscard]] constexpr bool supports(
        LuaVersion version, LanguageFeature feature) noexcept
    {
        switch (feature)
        {
            case LanguageFeature::GotoAndLabels:
                return isAtLeast(version, LuaVersion::Lua52);
            case LanguageFeature::LexicalEnvironmentUpvalue:
                return isAtLeast(version, LuaVersion::Lua52);
            case LanguageFeature::IntegerSubtype:
            case LanguageFeature::FloorDivisionOperator:
            case LanguageFeature::BitwiseOperators:
                return isAtLeast(version, LuaVersion::Lua53);
            case LanguageFeature::LocalConstAttribute:
            case LanguageFeature::LocalCloseAttribute:
            case LanguageFeature::GenericForClosingValue:
                return isAtLeast(version, LuaVersion::Lua54);
            case LanguageFeature::GlobalDeclarations:
            case LanguageFeature::NamedVarargTable:
            case LanguageFeature::ReadOnlyForLoopVariables:
                return isAtLeast(version, LuaVersion::Lua55);
        }
        return false;
    }

    /** @brief Returns metadata for a known feature, or nullptr for an invalid value. */
    [[nodiscard]] constexpr const LanguageFeatureInfo* featureInfo(
        LanguageFeature feature) noexcept
    {
        constexpr LanguageFeatureInfo features[] = {
            { LanguageFeature::GotoAndLabels, LuaVersion::Lua52, "goto and labels" },
            { LanguageFeature::LexicalEnvironmentUpvalue, LuaVersion::Lua52, "lexical environment upvalue" },
            { LanguageFeature::IntegerSubtype, LuaVersion::Lua53, "integer subtype" },
            { LanguageFeature::FloorDivisionOperator, LuaVersion::Lua53, "floor division operator" },
            { LanguageFeature::BitwiseOperators, LuaVersion::Lua53, "bitwise operators" },
            { LanguageFeature::LocalConstAttribute, LuaVersion::Lua54, "local const attribute" },
            { LanguageFeature::LocalCloseAttribute, LuaVersion::Lua54, "local close attribute" },
            { LanguageFeature::GenericForClosingValue, LuaVersion::Lua54, "generic for closing value" },
            { LanguageFeature::GlobalDeclarations, LuaVersion::Lua55, "global declarations" },
            { LanguageFeature::NamedVarargTable, LuaVersion::Lua55, "named vararg table" },
            { LanguageFeature::ReadOnlyForLoopVariables, LuaVersion::Lua55, "read-only for-loop variables" }
        };
        for (const LanguageFeatureInfo& info : features)
        {
            if (info.feature == feature)
            {
                return &info;
            }
        }
        return nullptr;
    }
    /** @brief Returns whether text is a reserved keyword in the selected Lua version. */
    [[nodiscard]] constexpr bool isKeyword(std::string_view text, LuaVersion version) noexcept
    {
        // Keywords present in every supported Lua version (5.0–5.5).
        constexpr std::string_view commonKeywords[] = {
            "and", "break",    "do",     "else", "elseif", "end",   "false",
            "for", "function", "if",     "in",   "local",  "nil",   "not",
            "or",  "repeat",   "return", "then", "true",   "until", "while"};

        for (const std::string_view keyword : commonKeywords) {
            if (text == keyword) {
                return true;
            }
        }

        // Version-specific reserved keywords.
        if (text == "goto") {
            return isAtLeast(version, LuaVersion::Lua52);
        }

        if (text == "global") {
            return isAtLeast(version, LuaVersion::Lua55);
        }

        return false;
    }
    }
