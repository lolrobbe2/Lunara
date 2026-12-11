#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include <compiler/token.hpp>
#include <runtime/language_features.hpp>

namespace lunara::compiler
{
    /**
     * @brief Describes a failure encountered while decoding a Lua string literal.
     */
    enum class StringDecodeError
    {
        None,
        ExpectedStringToken,
        InvalidLiteral,
        UnterminatedString,
        UnterminatedLongString,
        InvalidEscapeSequence,
        UnsupportedEscapeSequence,
        DecimalEscapeOutOfRange,
        InvalidUnicodeEscape
    };

    /**
     * @brief Contains the decoded bytes and any error reported by StringDecoder.
     *
     * The value may contain embedded null bytes. It can also contain a partial
     * result when decoding fails; callers must check succeeded() before using it.
     */
    struct StringDecodeResult
    {
        std::string value;
        StringDecodeError error = StringDecodeError::None;
        std::size_t errorOffset = 0;

        /** @brief Checks whether decoding completed without an error. */
        [[nodiscard]] bool succeeded() const noexcept
        {
            return error == StringDecodeError::None;
        }

        /** @brief Allows the result to be used in a boolean condition. */
        explicit operator bool() const noexcept
        {
            return succeeded();
        }
    };

    /**
     * @brief Decodes the contents of Lua short and long string literals.
     *
     * Escape processing is selected by LuaVersion. The decoder accepts both a
     * raw literal lexeme and a String token produced by Lexer. It does not
     * interpret or validate the encoding of ordinary string bytes.
     */
    class StringDecoder final
    {
    public:
        /**
         * @brief Decodes a string token.
         *
         * @param token Token returned by Lexer.
         * @param version Lua language version used to interpret escapes.
         * @return Decoded bytes, or a decoding error and its source-relative offset.
         */
        [[nodiscard]] static StringDecodeResult decode(
            const Token& token,
            runtime::LuaVersion version);

        /**
         * @brief Decodes a raw quoted or long-bracket string literal.
         *
         * @param literal Complete source spelling, including delimiters.
         * @param version Lua language version used to interpret escapes.
         * @return Decoded bytes, or a decoding error and its source-relative offset.
         */
        [[nodiscard]] static StringDecodeResult decode(
            std::string_view literal,
            runtime::LuaVersion version);
    };
}
