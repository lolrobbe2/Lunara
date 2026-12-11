#include <compiler/lexer.hpp>

#include <array>
#include <cstdint>

namespace lunara::compiler
{
    namespace
    {
        constexpr std::array<std::string_view, 21> BaseKeywords = {
            "and", "break", "do", "else", "elseif", "end", "false",
            "for", "function", "if", "in", "local", "nil", "not",
            "or", "repeat", "return", "then", "true", "until", "while"
        };
    }

    Lexer::Lexer(std::string_view source, runtime::LuaVersion version) noexcept
        : source_(source), version_(version)
    {
    }

    bool Lexer::atEnd() const noexcept
    {
        return current_ >= source_.size();
    }

    char Lexer::peek(std::size_t lookahead) const noexcept
    {
        const std::size_t index = current_ + lookahead;
        return index < source_.size() ? source_[index] : '\0';
    }

    bool Lexer::match(char expected) noexcept
    {
        if (atEnd() || peek() != expected)
        {
            return false;
        }

        advance();
        return true;
    }

    char Lexer::advance() noexcept
    {
        if (atEnd())
        {
            return '\0';
        }

        const char character = source_[current_++];

        if (character == '\r')
        {
            if (!atEnd() && source_[current_] == '\n')
            {
                ++current_;
            }

            ++line_;
            column_ = 1;
        }
        else if (character == '\n')
        {
            ++line_;
            column_ = 1;
        }
        else
        {
            ++column_;
        }

        return character;
    }

    bool Lexer::isAtLeast(runtime::LuaVersion version) const noexcept
    {
        return runtime::isAtLeast(version_, version);
    }

    SourceLocation Lexer::location() const noexcept
    {
        return { current_, line_, column_ };
    }

    Token Lexer::makeToken(TokenKind kind, SourceLocation start, LexError error) const noexcept
    {
        return {
            kind,
            source_.substr(start.offset, current_ - start.offset),
            start,
            error
        };
    }

    bool Lexer::isDigit(char character) noexcept
    {
        return character >= '0' && character <= '9';
    }

    bool Lexer::isHexDigit(char character) noexcept
    {
        return isDigit(character)
            || (character >= 'a' && character <= 'f')
            || (character >= 'A' && character <= 'F');
    }

    bool Lexer::isWhitespace(char character) noexcept
    {
        return character == ' ' || character == '\f' || character == '\n'
            || character == '\r' || character == '\t' || character == '\v';
    }

    bool Lexer::isIdentifierStart(char character) noexcept
    {
        const unsigned char value = static_cast<unsigned char>(character);
        return character == '_' || (character >= 'a' && character <= 'z')
            || (character >= 'A' && character <= 'Z') || value >= 0x80;
    }

    bool Lexer::isIdentifierContinue(char character) noexcept
    {
        return isIdentifierStart(character) || isDigit(character);
    }

    bool Lexer::isKeyword(std::string_view text) const noexcept
    {
        for (const std::string_view keyword : BaseKeywords)
        {
            if (text == keyword)
            {
                return true;
            }
        }

        if (text == "goto" && isAtLeast(runtime::LuaVersion::Lua52))
        {
            return true;
        }

        return text == "global" && isAtLeast(runtime::LuaVersion::Lua55);
    }

    bool Lexer::hasLongBracketOpen() const noexcept
    {
        if (peek() != '[')
        {
            return false;
        }

        std::size_t index = current_ + 1;
        while (index < source_.size() && source_[index] == '=')
        {
            ++index;
        }

        if (index >= source_.size() || source_[index] != '[')
        {
            return false;
        }

        return isAtLeast(runtime::LuaVersion::Lua51) || index == current_ + 1;
    }

    bool Lexer::consumeLongBracketOpen(std::size_t& equalsCount) noexcept
    {
        if (!hasLongBracketOpen())
        {
            return false;
        }

        advance();
        equalsCount = 0;
        while (peek() == '=')
        {
            advance();
            ++equalsCount;
        }
        advance();
        return true;
    }

    bool Lexer::consumeLongBracketBody(std::size_t equalsCount) noexcept
    {
        if (!isAtLeast(runtime::LuaVersion::Lua51))
        {
            std::size_t nesting = 1;

            while (!atEnd())
            {
                if (peek() == '[' && peek(1) == '[')
                {
                    advance();
                    advance();
                    ++nesting;
                }
                else if (peek() == ']' && peek(1) == ']')
                {
                    advance();
                    advance();
                    --nesting;
                    if (nesting == 0)
                    {
                        return true;
                    }
                }
                else
                {
                    advance();
                }
            }

            return false;
        }

        while (!atEnd())
        {
            if (peek() == ']')
            {
                std::size_t index = current_ + 1;
                std::size_t foundEquals = 0;

                while (index < source_.size() && source_[index] == '=')
                {
                    ++foundEquals;
                    ++index;
                }

                if (foundEquals == equalsCount
                    && index < source_.size()
                    && source_[index] == ']')
                {
                    advance();
                    for (std::size_t count = 0; count < equalsCount; ++count)
                    {
                        advance();
                    }
                    advance();
                    return true;
                }
            }

            advance();
        }

        return false;
    }

    std::optional<Token> Lexer::skipTrivia()
    {
        // Lua accepts a shebang line at the beginning of a source chunk.
        if (current_ == 0 && peek() == '#')
        {
            while (!atEnd() && peek() != '\n' && peek() != '\r')
            {
                advance();
            }
        }

        while (!atEnd())
        {
            if (isWhitespace(peek()))
            {
                advance();
                continue;
            }

            if (peek() == '-' && peek(1) == '-')
            {
                const SourceLocation commentStart = location();
                advance();
                advance();

                std::size_t equalsCount = 0;
                if (consumeLongBracketOpen(equalsCount))
                {
                    if (!consumeLongBracketBody(equalsCount))
                    {
                        return makeToken(TokenKind::Invalid, commentStart, LexError::UnterminatedLongString);
                    }
                }
                else
                {
                    while (!atEnd() && peek() != '\n' && peek() != '\r')
                    {
                        advance();
                    }
                }

                continue;
            }

            break;
        }

        return std::nullopt;
    }

    Token Lexer::scanIdentifier(SourceLocation start)
    {
        while (isIdentifierContinue(peek()))
        {
            advance();
        }

        const std::string_view text = source_.substr(start.offset, current_ - start.offset);
        return makeToken(isKeyword(text) ? TokenKind::Keyword : TokenKind::Identifier, start);
    }

    Token Lexer::scanNumber(SourceLocation start)
    {
        bool malformed = false;

        const bool hexadecimal = peek() == '0' && (peek(1) == 'x' || peek(1) == 'X');
        if (hexadecimal)
        {
            if (!isAtLeast(runtime::LuaVersion::Lua51))
            {
                advance();
                advance();
                while (isIdentifierContinue(peek()))
                {
                    advance();
                }
                return makeToken(TokenKind::Invalid, start, LexError::UnsupportedFeature);
            }

            advance();
            advance();

            std::size_t digitCount = 0;
            while (isHexDigit(peek()))
            {
                advance();
                ++digitCount;
            }

            if (isAtLeast(runtime::LuaVersion::Lua52)
                && peek() == '.' && peek(1) != '.')
            {
                advance();
                while (isHexDigit(peek()))
                {
                    advance();
                    ++digitCount;
                }
            }

            if (digitCount == 0)
            {
                malformed = true;
            }

            if (isAtLeast(runtime::LuaVersion::Lua52) && (peek() == 'p' || peek() == 'P'))
            {
                advance();
                if (peek() == '+' || peek() == '-')
                {
                    advance();
                }

                std::size_t exponentDigits = 0;
                while (isDigit(peek()))
                {
                    advance();
                    ++exponentDigits;
                }

                if (exponentDigits == 0)
                {
                    malformed = true;
                }
            }
        }
        else
        {
            if (peek() == '.')
            {
                advance();
                while (isDigit(peek()))
                {
                    advance();
                }
            }
            else
            {
                while (isDigit(peek()))
                {
                    advance();
                }

                if (peek() == '.' && peek(1) != '.')
                {
                    advance();
                    while (isDigit(peek()))
                    {
                        advance();
                    }
                }
            }

            if (peek() == 'e' || peek() == 'E')
            {
                advance();
                if (peek() == '+' || peek() == '-')
                {
                    advance();
                }

                std::size_t exponentDigits = 0;
                while (isDigit(peek()))
                {
                    advance();
                    ++exponentDigits;
                }

                if (exponentDigits == 0)
                {
                    malformed = true;
                }
            }
        }

        if (isIdentifierContinue(peek()))
        {
            malformed = true;
            while (isIdentifierContinue(peek()))
            {
                advance();
            }
        }

        return makeToken(malformed ? TokenKind::Invalid : TokenKind::Number,
            start, malformed ? LexError::MalformedNumber : LexError::None);
    }

    Token Lexer::scanShortString(SourceLocation start)
    {
        const char quote = advance();
        LexError error = LexError::None;

        while (!atEnd())
        {
            const char character = advance();

            if (character == quote)
            {
                return makeToken(error == LexError::None ? TokenKind::String : TokenKind::Invalid,
                    start, error);
            }

            if (character == '\n' || character == '\r')
            {
                return makeToken(TokenKind::Invalid, start,
                    error == LexError::None ? LexError::UnterminatedString : error);
            }

            if (character != '\\')
            {
                continue;
            }

            if (atEnd())
            {
                error = LexError::UnterminatedString;
                break;
            }

            const char escaped = advance();
            if (escaped == '\n' || escaped == '\r')
            {
                continue;
            }

            const bool simpleEscape = escaped == 'a' || escaped == 'b' || escaped == 'f'
                || escaped == 'n' || escaped == 'r' || escaped == 't' || escaped == 'v'
                || escaped == '\\' || escaped == '"' || escaped == '\'';
            if (simpleEscape)
            {
                continue;
            }

            if ((escaped == '[' || escaped == ']')
                && version_ == runtime::LuaVersion::Lua50)
            {
                continue;
            }

            if (isDigit(escaped))
            {
                unsigned int value = static_cast<unsigned int>(escaped - '0');
                std::size_t digitCount = 1;
                while (digitCount < 3 && isDigit(peek()))
                {
                    value = value * 10U + static_cast<unsigned int>(advance() - '0');
                    ++digitCount;
                }
                if (value > 255U && error == LexError::None)
                {
                    error = LexError::InvalidEscapeSequence;
                }
                continue;
            }

            if (escaped == 'z' && isAtLeast(runtime::LuaVersion::Lua52))
            {
                while (!atEnd() && isWhitespace(peek()))
                {
                    advance();
                }
                continue;
            }

            if (escaped == 'x' && isAtLeast(runtime::LuaVersion::Lua52))
            {
                if (isHexDigit(peek()) && isHexDigit(peek(1)))
                {
                    advance();
                    advance();
                }
                else if (error == LexError::None)
                {
                    error = LexError::InvalidEscapeSequence;
                }
                continue;
            }

            if (escaped == 'u' && isAtLeast(runtime::LuaVersion::Lua53) && match('{'))
            {
                std::size_t digitCount = 0;
                while (isHexDigit(peek()))
                {
                    advance();
                    ++digitCount;
                }

                if (digitCount == 0 || !match('}'))
                {
                    if (error == LexError::None)
                    {
                        error = LexError::InvalidEscapeSequence;
                    }
                }
                continue;
            }

            if (error == LexError::None)
            {
                error = LexError::InvalidEscapeSequence;
            }
        }

        return makeToken(TokenKind::Invalid, start,
            error == LexError::None ? LexError::UnterminatedString : error);
    }

    Token Lexer::scanLongString(SourceLocation start)
    {
        std::size_t equalsCount = 0;
        if (!consumeLongBracketOpen(equalsCount))
        {
            advance();
            return makeToken(TokenKind::LeftBracket, start);
        }

        if (!consumeLongBracketBody(equalsCount))
        {
            return makeToken(TokenKind::Invalid, start, LexError::UnterminatedLongString);
        }

        return makeToken(TokenKind::String, start);
    }

    Token Lexer::scanSymbol(SourceLocation start)
    {
        const char character = advance();

        switch (character)
        {
        case '+': return makeToken(TokenKind::Plus, start);
        case '-': return makeToken(TokenKind::Minus, start);
        case '*': return makeToken(TokenKind::Multiply, start);
        case '/':
            if (isAtLeast(runtime::LuaVersion::Lua53) && match('/')) return makeToken(TokenKind::FloorDivide, start);
            return makeToken(TokenKind::Divide, start);
        case '%':
            if (isAtLeast(runtime::LuaVersion::Lua51)) return makeToken(TokenKind::Modulo, start);
            return makeToken(TokenKind::Invalid, start, LexError::UnsupportedFeature);
        case '^': return makeToken(TokenKind::Power, start);
        case '#':
            if (isAtLeast(runtime::LuaVersion::Lua51)) return makeToken(TokenKind::Length, start);
            return makeToken(TokenKind::Invalid, start, LexError::UnsupportedFeature);
        case '&':
            if (isAtLeast(runtime::LuaVersion::Lua53)) return makeToken(TokenKind::BitwiseAnd, start);
            return makeToken(TokenKind::Invalid, start, LexError::UnsupportedFeature);
        case '|':
            if (isAtLeast(runtime::LuaVersion::Lua53)) return makeToken(TokenKind::BitwiseOr, start);
            return makeToken(TokenKind::Invalid, start, LexError::UnsupportedFeature);
        case '~':
            if (match('=')) return makeToken(TokenKind::NotEqual, start);
            if (isAtLeast(runtime::LuaVersion::Lua53)) return makeToken(TokenKind::BitwiseNot, start);
            return makeToken(TokenKind::Invalid, start, LexError::UnsupportedFeature);
        case '=':
            return makeToken(match('=') ? TokenKind::Equal : TokenKind::Assign, start);
        case '<':
            if (match('=')) return makeToken(TokenKind::LessEqual, start);
            if (isAtLeast(runtime::LuaVersion::Lua53) && match('<')) return makeToken(TokenKind::ShiftLeft, start);
            return makeToken(TokenKind::Less, start);
        case '>':
            if (match('=')) return makeToken(TokenKind::GreaterEqual, start);
            if (isAtLeast(runtime::LuaVersion::Lua53) && match('>')) return makeToken(TokenKind::ShiftRight, start);
            return makeToken(TokenKind::Greater, start);
        case '(': return makeToken(TokenKind::LeftParen, start);
        case ')': return makeToken(TokenKind::RightParen, start);
        case '{': return makeToken(TokenKind::LeftBrace, start);
        case '}': return makeToken(TokenKind::RightBrace, start);
        case '[': return makeToken(TokenKind::LeftBracket, start);
        case ']': return makeToken(TokenKind::RightBracket, start);
        case ';': return makeToken(TokenKind::Semicolon, start);
        case ':':
            if (isAtLeast(runtime::LuaVersion::Lua52) && match(':')) return makeToken(TokenKind::DoubleColon, start);
            return makeToken(TokenKind::Colon, start);
        case ',': return makeToken(TokenKind::Comma, start);
        case '.':
            if (match('.'))
            {
                return makeToken(match('.') ? TokenKind::Vararg : TokenKind::Concatenate, start);
            }
            return makeToken(TokenKind::Dot, start);
        default:
            return makeToken(TokenKind::Invalid, start, LexError::UnexpectedCharacter);
        }
    }

    Token Lexer::next()
    {
        if (const std::optional<Token> triviaError = skipTrivia())
        {
            return *triviaError;
        }

        if (atEnd())
        {
            return makeToken(TokenKind::EndOfFile, location());
        }

        const SourceLocation start = location();
        const char character = peek();

        if (isIdentifierStart(character)) return scanIdentifier(start);
        if (isDigit(character) || (character == '.' && isDigit(peek(1)))) return scanNumber(start);
        if (character == '\'' || character == '"') return scanShortString(start);
        if (character == '[' && hasLongBracketOpen()) return scanLongString(start);

        return scanSymbol(start);
    }

    std::vector<Token> Lexer::tokenize()
    {
        std::vector<Token> tokens;
        while (true)
        {
            Token token = next();
            tokens.push_back(token);
            if (token.kind == TokenKind::EndOfFile)
            {
                break;
            }
        }
        return tokens;
    }
}
