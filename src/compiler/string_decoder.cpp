#include <compiler/string_decoder.hpp>

#include <cstdint>
#include <utility>

namespace lunara::compiler
{
    namespace
    {
        bool isDigit(char character) noexcept
        {
            return character >= '0' && character <= '9';
        }

        bool isHexDigit(char character) noexcept
        {
            return isDigit(character)
                || (character >= 'a' && character <= 'f')
                || (character >= 'A' && character <= 'F');
        }

        unsigned int hexValue(char character) noexcept
        {
            if (character >= '0' && character <= '9')
            {
                return static_cast<unsigned int>(character - '0');
            }

            if (character >= 'a' && character <= 'f')
            {
                return static_cast<unsigned int>(character - 'a' + 10);
            }

            return static_cast<unsigned int>(character - 'A' + 10);
        }

        bool isWhitespace(char character) noexcept
        {
            return character == ' ' || character == '\f' || character == '\n'
                || character == '\r' || character == '\t' || character == '\v';
        }

        void appendUtf8(std::string& output, std::uint32_t codePoint)
        {
            // Lua's documented escape accepts the original UTF-8 range (< 2^31),
            // not only modern Unicode scalar values (<= U+10FFFF).
            if (codePoint <= 0x7FU)
            {
                output.push_back(static_cast<char>(codePoint));
            }
            else if (codePoint <= 0x7FFU)
            {
                output.push_back(static_cast<char>(0xC0U | (codePoint >> 6U)));
                output.push_back(static_cast<char>(0x80U | (codePoint & 0x3FU)));
            }
            else if (codePoint <= 0xFFFFU)
            {
                output.push_back(static_cast<char>(0xE0U | (codePoint >> 12U)));
                output.push_back(static_cast<char>(0x80U | ((codePoint >> 6U) & 0x3FU)));
                output.push_back(static_cast<char>(0x80U | (codePoint & 0x3FU)));
            }
            else if (codePoint <= 0x1FFFFFU)
            {
                output.push_back(static_cast<char>(0xF0U | (codePoint >> 18U)));
                output.push_back(static_cast<char>(0x80U | ((codePoint >> 12U) & 0x3FU)));
                output.push_back(static_cast<char>(0x80U | ((codePoint >> 6U) & 0x3FU)));
                output.push_back(static_cast<char>(0x80U | (codePoint & 0x3FU)));
            }
            else if (codePoint <= 0x3FFFFFFU)
            {
                output.push_back(static_cast<char>(0xF8U | (codePoint >> 24U)));
                output.push_back(static_cast<char>(0x80U | ((codePoint >> 18U) & 0x3FU)));
                output.push_back(static_cast<char>(0x80U | ((codePoint >> 12U) & 0x3FU)));
                output.push_back(static_cast<char>(0x80U | ((codePoint >> 6U) & 0x3FU)));
                output.push_back(static_cast<char>(0x80U | (codePoint & 0x3FU)));
            }
            else
            {
                output.push_back(static_cast<char>(0xFCU | (codePoint >> 30U)));
                output.push_back(static_cast<char>(0x80U | ((codePoint >> 24U) & 0x3FU)));
                output.push_back(static_cast<char>(0x80U | ((codePoint >> 18U) & 0x3FU)));
                output.push_back(static_cast<char>(0x80U | ((codePoint >> 12U) & 0x3FU)));
                output.push_back(static_cast<char>(0x80U | ((codePoint >> 6U) & 0x3FU)));
                output.push_back(static_cast<char>(0x80U | (codePoint & 0x3FU)));
            }
        }

        void appendNormalizedLineBreak(std::string& output, std::string_view input, std::size_t& index)
        {
            const char first = input[index];
            ++index;

            if (index < input.size()
                && ((first == '\r' && input[index] == '\n')
                    || (first == '\n' && input[index] == '\r')))
            {
                ++index;
            }

            output.push_back('\n');
        }

        StringDecodeResult failure(
            StringDecodeError error,
            std::size_t offset,
            std::string value = {})
        {
            return { std::move(value), error, offset };
        }

        bool parseLongOpen(
            std::string_view literal,
            runtime::LuaVersion version,
            std::size_t& equalsCount,
            std::size_t& contentStart) noexcept
        {
            if (literal.size() < 4 || literal.front() != '[')
            {
                return false;
            }

            std::size_t index = 1;
            equalsCount = 0;
            while (index < literal.size() && literal[index] == '=')
            {
                ++equalsCount;
                ++index;
            }

            if (index >= literal.size() || literal[index] != '[')
            {
                return false;
            }

            if (version == runtime::LuaVersion::Lua50 && equalsCount != 0)
            {
                return false;
            }

            contentStart = index + 1;
            return true;
        }

        StringDecodeResult decodeLong(
            std::string_view literal,
            runtime::LuaVersion version)
        {
            std::size_t equalsCount = 0;
            std::size_t contentStart = 0;
            if (!parseLongOpen(literal, version, equalsCount, contentStart))
            {
                return failure(StringDecodeError::InvalidLiteral, 0);
            }

            std::size_t closeStart = literal.size();
            std::size_t closeEnd = literal.size();

            if (version == runtime::LuaVersion::Lua50)
            {
                std::size_t nesting = 1;
                std::size_t index = contentStart;

                while (index + 1 < literal.size())
                {
                    if (literal[index] == '[' && literal[index + 1] == '[')
                    {
                        ++nesting;
                        index += 2;
                    }
                    else if (literal[index] == ']' && literal[index + 1] == ']')
                    {
                        --nesting;
                        if (nesting == 0)
                        {
                            closeStart = index;
                            closeEnd = index + 2;
                            break;
                        }
                        index += 2;
                    }
                    else
                    {
                        ++index;
                    }
                }
            }
            else
            {
                std::size_t index = contentStart;
                while (index < literal.size())
                {
                    if (literal[index] != ']')
                    {
                        ++index;
                        continue;
                    }

                    std::size_t candidate = index + 1;
                    std::size_t foundEquals = 0;
                    while (candidate < literal.size() && literal[candidate] == '=')
                    {
                        ++foundEquals;
                        ++candidate;
                    }

                    if (foundEquals == equalsCount
                        && candidate < literal.size()
                        && literal[candidate] == ']')
                    {
                        closeStart = index;
                        closeEnd = candidate + 1;
                        break;
                    }

                    ++index;
                }
            }

            if (closeStart == literal.size())
            {
                return failure(StringDecodeError::UnterminatedLongString, literal.size());
            }

            if (closeEnd != literal.size())
            {
                return failure(StringDecodeError::InvalidLiteral, closeEnd);
            }

            std::size_t contentEnd = closeStart;
            std::size_t contentIndex = contentStart;

            // Lua excludes one immediately following line break from a long string.
            if (contentIndex < contentEnd
                && (literal[contentIndex] == '\n' || literal[contentIndex] == '\r'))
            {
                const char first = literal[contentIndex++];
                if (contentIndex < contentEnd
                    && ((first == '\r' && literal[contentIndex] == '\n')
                        || (first == '\n' && literal[contentIndex] == '\r')))
                {
                    ++contentIndex;
                }
            }

            std::string value;
            value.reserve(contentEnd - contentIndex);
            while (contentIndex < contentEnd)
            {
                if (literal[contentIndex] == '\r' || literal[contentIndex] == '\n')
                {
                    appendNormalizedLineBreak(value, literal, contentIndex);
                }
                else
                {
                    value.push_back(literal[contentIndex]);
                    ++contentIndex;
                }
            }

            return { std::move(value), StringDecodeError::None, 0 };
        }

        StringDecodeResult decodeShort(
            std::string_view literal,
            runtime::LuaVersion version)
        {
            if (literal.size() < 2 || (literal.front() != '\'' && literal.front() != '"'))
            {
                return failure(StringDecodeError::InvalidLiteral, 0);
            }

            if (literal.back() != literal.front())
            {
                return failure(StringDecodeError::UnterminatedString, literal.size());
            }

            const std::size_t end = literal.size() - 1;
            std::string value;
            value.reserve(literal.size() - 2);

            std::size_t index = 1;
            while (index < end)
            {
                const char character = literal[index];
                if (character == '\n' || character == '\r')
                {
                    return failure(StringDecodeError::UnterminatedString, index, std::move(value));
                }

                if (character != '\\')
                {
                    value.push_back(character);
                    ++index;
                    continue;
                }

                const std::size_t escapeOffset = index;
                ++index;
                if (index >= end)
                {
                    return failure(StringDecodeError::UnterminatedString, escapeOffset, std::move(value));
                }

                const char escaped = literal[index++];
                switch (escaped)
                {
                case 'a': value.push_back('\a'); continue;
                case 'b': value.push_back('\b'); continue;
                case 'f': value.push_back('\f'); continue;
                case 'n': value.push_back('\n'); continue;
                case 'r': value.push_back('\r'); continue;
                case 't': value.push_back('\t'); continue;
                case 'v': value.push_back('\v'); continue;
                case '\\': value.push_back('\\'); continue;
                case '"': value.push_back('"'); continue;
                case '\'': value.push_back('\''); continue;
                default: break;
                }

                if ((escaped == '[' || escaped == ']') && version == runtime::LuaVersion::Lua50)
                {
                    value.push_back(escaped);
                    continue;
                }

                if (escaped == '\n' || escaped == '\r')
                {
                    if (escaped == '\r' && index < end && literal[index] == '\n')
                    {
                        ++index;
                    }
                    else if (escaped == '\n' && index < end && literal[index] == '\r')
                    {
                        ++index;
                    }
                    value.push_back('\n');
                    continue;
                }

                if (isDigit(escaped))
                {
                    unsigned int decimalValue = static_cast<unsigned int>(escaped - '0');
                    std::size_t digitCount = 1;
                    while (digitCount < 3 && index < end && isDigit(literal[index]))
                    {
                        decimalValue = decimalValue * 10U
                            + static_cast<unsigned int>(literal[index] - '0');
                        ++index;
                        ++digitCount;
                    }

                    if (decimalValue > 255U)
                    {
                        return failure(
                            StringDecodeError::DecimalEscapeOutOfRange,
                            escapeOffset,
                            std::move(value));
                    }

                    value.push_back(static_cast<char>(decimalValue));
                    continue;
                }

                if (escaped == 'z')
                {
                    if (!runtime::isAtLeast(version, runtime::LuaVersion::Lua52))
                    {
                        return failure(
                            StringDecodeError::UnsupportedEscapeSequence,
                            escapeOffset,
                            std::move(value));
                    }

                    while (index < end && isWhitespace(literal[index]))
                    {
                        ++index;
                    }
                    continue;
                }

                if (escaped == 'x')
                {
                    if (!runtime::isAtLeast(version, runtime::LuaVersion::Lua52))
                    {
                        return failure(
                            StringDecodeError::UnsupportedEscapeSequence,
                            escapeOffset,
                            std::move(value));
                    }

                    if (index + 1 >= end || !isHexDigit(literal[index]) || !isHexDigit(literal[index + 1]))
                    {
                        return failure(
                            StringDecodeError::InvalidEscapeSequence,
                            escapeOffset,
                            std::move(value));
                    }

                    const unsigned int byteValue = (hexValue(literal[index]) << 4U)
                        | hexValue(literal[index + 1]);
                    value.push_back(static_cast<char>(byteValue));
                    index += 2;
                    continue;
                }

                if (escaped == 'u')
                {
                    if (!runtime::isAtLeast(version, runtime::LuaVersion::Lua53))
                    {
                        return failure(
                            StringDecodeError::UnsupportedEscapeSequence,
                            escapeOffset,
                            std::move(value));
                    }

                    if (index >= end || literal[index] != '{')
                    {
                        return failure(
                            StringDecodeError::InvalidUnicodeEscape,
                            escapeOffset,
                            std::move(value));
                    }

                    ++index;
                    std::uint32_t codePoint = 0;
                    std::size_t digitCount = 0;
                    while (index < end && isHexDigit(literal[index]))
                    {
                        const unsigned int digit = hexValue(literal[index]);
                        if (codePoint > (0x7FFFFFFFU - digit) / 16U)
                        {
                            return failure(
                                StringDecodeError::InvalidUnicodeEscape,
                                escapeOffset,
                                std::move(value));
                        }

                        codePoint = codePoint * 16U + digit;
                        ++digitCount;
                        ++index;
                    }

                    if (digitCount == 0 || index >= end || literal[index] != '}')
                    {
                        return failure(
                            StringDecodeError::InvalidUnicodeEscape,
                            escapeOffset,
                            std::move(value));
                    }

                    ++index;
                    appendUtf8(value, codePoint);
                    continue;
                }

                return failure(
                    StringDecodeError::InvalidEscapeSequence,
                    escapeOffset,
                    std::move(value));
            }

            return { std::move(value), StringDecodeError::None, 0 };
        }
    }

    StringDecodeResult StringDecoder::decode(
        const Token& token,
        runtime::LuaVersion version)
    {
        if (token.kind != TokenKind::String)
        {
            return failure(StringDecodeError::ExpectedStringToken, 0);
        }

        return decode(token.lexeme, version);
    }

    StringDecodeResult StringDecoder::decode(
        std::string_view literal,
        runtime::LuaVersion version)
    {
        if (literal.empty())
        {
            return failure(StringDecodeError::InvalidLiteral, 0);
        }

        if (literal.front() == '[')
        {
            return decodeLong(literal, version);
        }

        return decodeShort(literal, version);
    }
}
