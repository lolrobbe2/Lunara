#include <compiler/lexer.hpp>

#include <array>
#include <cstdint>

namespace lunara::compiler {
namespace {
constexpr std::array<std::string_view, 21> BaseKeywords = {
    "and",   "break", "do",  "else", "elseif", "end",    "false", "for",  "function", "if",   "in",
    "local", "nil",   "not", "or",   "repeat", "return", "then",  "true", "until",    "while"};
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
    if (atEnd() || peek() != expected) {
        return false;
    }

    advance();
    return true;
}

char Lexer::advance() noexcept
{
    if (atEnd()) {
        return '\0';
    }

    const char character = source_[current_++];

    if (character == '\r') {
        if (!atEnd() && source_[current_] == '\n') {
            ++current_;
        }

        ++line_;
        column_ = 1;
    } else if (character == '\n') {
        ++line_;
        column_ = 1;
    } else {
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
    return {current_, line_, column_};
}

Token Lexer::makeToken(TokenKind kind, SourceLocation start, LexError error) const noexcept
{
    return {kind, source_.substr(start.offset, current_ - start.offset), start, error};
}

bool Lexer::isDigit(char character) noexcept
{
    return character >= '0' && character <= '9';
}

bool Lexer::isHexDigit(char character) noexcept
{
    return isDigit(character) || (character >= 'a' && character <= 'f') ||
           (character >= 'A' && character <= 'F');
}

bool Lexer::isWhitespace(char character) noexcept
{
    return character == ' ' || character == '\f' || character == '\n' || character == '\r' ||
           character == '\t' || character == '\v';
}

bool Lexer::isIdentifierStart(char character) noexcept
{
    const unsigned char value = static_cast<unsigned char>(character);
    return character == '_' || (character >= 'a' && character <= 'z') ||
           (character >= 'A' && character <= 'Z') || value >= 0x80;
}

bool Lexer::isIdentifierContinue(char character) noexcept
{
    return isIdentifierStart(character) || isDigit(character);
}

bool Lexer::isKeyword(std::string_view text) const noexcept
{
    switch (text.size()) {
    case 2:
        return text == "do" || text == "if" || text == "in" || text == "or";

    case 3:
        return text == "and" || text == "end" || text == "for" || text == "nil" || text == "not";

    case 4:
        return text == "else" || text == "then" || text == "true" ||
               (text == "goto" && isAtLeast(runtime::LuaVersion::Lua52));

    case 5:
        return text == "break" || text == "false" || text == "local" || text == "until" ||
               text == "while";

    case 6:
        return text == "elseif" || text == "repeat" || text == "return" ||
               (text == "global" && isAtLeast(runtime::LuaVersion::Lua55));

    case 8:
        return text == "function";

    default:
        return false;
    }
}

bool Lexer::consumeLongBracketOpen(std::size_t& equalsCount) noexcept
{
    if (peek() != '[') {
        return false;
    }

    std::size_t index = current_ + 1;

    while (index < source_.size() && source_[index] == '=') {
        ++index;
    }

    if (index >= source_.size() || source_[index] != '[') {
        return false;
    }

    const std::size_t count = index - current_ - 1;

    if (!isAtLeast(runtime::LuaVersion::Lua51) && count != 0) {
        return false;
    }

    equalsCount = count;

    // The opening delimiter contains only '[', '=' and '['.
    // None of these characters changes the line number.
    const std::size_t consumed = index - current_ + 1;

    current_ += consumed;
    column_ += consumed;

    return true;
}


bool Lexer::consumeLongBracketBody(std::size_t equalsCount) noexcept
{
    const std::size_t sourceSize = source_.size();

    if (!isAtLeast(runtime::LuaVersion::Lua51)) {
        std::size_t nesting  = 1;
        std::size_t position = current_;

        while (position + 1 < sourceSize) {
            const std::size_t opening = source_.find("[[", position);
            const std::size_t closing = source_.find("]]", position);

            if (closing == std::string_view::npos) {
                position = sourceSize;
                break;
            }

            if (opening != std::string_view::npos && opening < closing) {
                ++nesting;
                position = opening + 2;
            } else {
                position = closing + 2;

                if (--nesting == 0) {
                    const std::size_t consumed = position - current_;
                    current_                   = position;
                    column_ += consumed;
                    return true;
                }
            }
        }

        const std::size_t consumed = position - current_;
        current_                   = position;
        column_ += consumed;
        return false;
    }

    const std::size_t delimiterSize = equalsCount + 2;

    std::size_t position = current_;

    while (position < sourceSize) {
        const std::size_t candidate = source_.find(']', position);

        if (candidate == std::string_view::npos) {
            position = sourceSize;
            break;
        }

        const std::size_t equalsStart = candidate + 1;

        std::size_t index = equalsStart;

        while (index < sourceSize && source_[index] == '=') {
            ++index;
        }

        if (index - equalsStart == equalsCount && index < sourceSize && source_[index] == ']') {
            position = index + 1;

            const std::size_t consumed = position - current_;
            current_                   = position;
            column_ += consumed;
            return true;
        }

        position = candidate + 1;
    }

    const std::size_t consumed = position - current_;
    current_                   = position;
    column_ += consumed;
    return false;
}


std::optional<Token> Lexer::skipTrivia()
{
    // Lua accepts a shebang line at the beginning of a source chunk.
    if (current_ == 0 && peek() == '#') {
        while (!atEnd() && peek() != '\n' && peek() != '\r') {
            advance();
        }
    }

    while (!atEnd()) {
        if (isWhitespace(peek())) {
            advance();
            continue;
        }

        if (peek() == '-' && peek(1) == '-') {
            const SourceLocation commentStart = location();
            advance();
            advance();

            std::size_t equalsCount = 0;
            if (consumeLongBracketOpen(equalsCount)) {
                if (!consumeLongBracketBody(equalsCount)) {
                    return makeToken(TokenKind::Invalid, commentStart,
                                     LexError::UnterminatedLongString);
                }
            } else {
                while (!atEnd() && peek() != '\n' && peek() != '\r') {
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
    while (current_ < source_.size() && isIdentifierContinue(source_[current_])) {
        ++current_;
        ++column_;
    }

    const std::string_view text = source_.substr(start.offset, current_ - start.offset);

    const TokenKind kind = isKeyword(text) ? TokenKind::Keyword : TokenKind::Identifier;

    return {kind, text, start, LexError::None};
}


Token Lexer::scanNumber(SourceLocation start)
{
    const std::size_t sourceSize = source_.size();
    std::size_t       position   = current_;

    bool malformed = false;

    const auto consumeDecimalDigits = [&]() noexcept {
        while (position < sourceSize && isDigit(source_[position])) {
            ++position;
        }
    };

    const auto consumeHexDigits = [&]() noexcept {
        while (position < sourceSize && isHexDigit(source_[position])) {
            ++position;
        }
    };

    // Detect hexadecimal notation.
    const bool hexadecimal = position + 1 < sourceSize && source_[position] == '0' &&
                             (source_[position + 1] == 'x' || source_[position + 1] == 'X');

    if (hexadecimal) {
        const bool supportsHex = isAtLeast(runtime::LuaVersion::Lua51);

        if (!supportsHex) {
            position += 2;

            while (position < sourceSize && isIdentifierContinue(source_[position])) {
                ++position;
            }

            const std::size_t consumed = position - current_;
            current_                   = position;
            column_ += consumed;

            return makeToken(TokenKind::Invalid, start, LexError::UnsupportedFeature);
        }

        const bool supportsHexFloat = isAtLeast(runtime::LuaVersion::Lua52);

        // Skip 0x / 0X.
        position += 2;

        const std::size_t integerStart = position;
        consumeHexDigits();

        bool hasMantissaDigits = position != integerStart;

        // Lua 5.2+ supports hexadecimal fractional numbers.
        if (supportsHexFloat && position + 1 < sourceSize && source_[position] == '.' &&
            source_[position + 1] != '.') {
            ++position;

            const std::size_t fractionStart = position;
            consumeHexDigits();

            hasMantissaDigits = hasMantissaDigits || position != fractionStart;
        }

        if (!hasMantissaDigits) {
            malformed = true;
        }

        // Lua 5.2+ hexadecimal exponent.
        if (supportsHexFloat && position < sourceSize &&
            (source_[position] == 'p' || source_[position] == 'P')) {
            ++position;

            if (position < sourceSize && (source_[position] == '+' || source_[position] == '-')) {
                ++position;
            }

            const std::size_t exponentStart = position;
            consumeDecimalDigits();

            if (position == exponentStart) {
                malformed = true;
            }
        }
    } else {
        // Decimal number beginning with a dot.
        if (source_[position] == '.') {
            ++position;
            consumeDecimalDigits();
        } else {
            consumeDecimalDigits();

            // Do not consume the first dot of '..' or '...'.
            if (position + 1 >= sourceSize ||
                source_[position] == '.' && source_[position + 1] != '.') {
                if (position < sourceSize && source_[position] == '.') {
                    ++position;
                    consumeDecimalDigits();
                }
            }
        }

        // Decimal exponent.
        if (position < sourceSize && (source_[position] == 'e' || source_[position] == 'E')) {
            ++position;

            if (position < sourceSize && (source_[position] == '+' || source_[position] == '-')) {
                ++position;
            }

            const std::size_t exponentStart = position;
            consumeDecimalDigits();

            if (position == exponentStart) {
                malformed = true;
            }
        }
    }

    // Reject invalid suffixes such as 123abc or 0x123xyz.
    if (position < sourceSize && isIdentifierContinue(source_[position])) {
        malformed = true;

        while (position < sourceSize && isIdentifierContinue(source_[position])) {
            ++position;
        }
    }

    // Commit the scan position once. Numeric tokens cannot contain newlines.
    const std::size_t consumed = position - current_;
    current_                   = position;
    column_ += consumed;

    return makeToken(malformed ? TokenKind::Invalid : TokenKind::Number, start,
                     malformed ? LexError::MalformedNumber : LexError::None);
}


Token Lexer::scanShortString(SourceLocation start)
{
    const char quote = advance();
    LexError   error = LexError::None;

    while (!atEnd()) {
        const char character = advance();

        if (character == quote) {
            return makeToken(error == LexError::None ? TokenKind::String : TokenKind::Invalid,
                             start, error);
        }

        if (character == '\n' || character == '\r') {
            return makeToken(TokenKind::Invalid, start,
                             error == LexError::None ? LexError::UnterminatedString : error);
        }

        if (character != '\\') {
            continue;
        }

        if (atEnd()) {
            error = LexError::UnterminatedString;
            break;
        }

        const char escaped = advance();
        if (escaped == '\n' || escaped == '\r') {
            continue;
        }

        const bool simpleEscape = escaped == 'a' || escaped == 'b' || escaped == 'f' ||
                                  escaped == 'n' || escaped == 'r' || escaped == 't' ||
                                  escaped == 'v' || escaped == '\\' || escaped == '"' ||
                                  escaped == '\'';
        if (simpleEscape) {
            continue;
        }

        if ((escaped == '[' || escaped == ']') && version_ == runtime::LuaVersion::Lua50) {
            continue;
        }

        if (isDigit(escaped)) {
            unsigned int value      = static_cast<unsigned int>(escaped - '0');
            std::size_t  digitCount = 1;
            while (digitCount < 3 && isDigit(peek())) {
                value = value * 10U + static_cast<unsigned int>(advance() - '0');
                ++digitCount;
            }
            if (value > 255U && error == LexError::None) {
                error = LexError::InvalidEscapeSequence;
            }
            continue;
        }

        if (escaped == 'z' && isAtLeast(runtime::LuaVersion::Lua52)) {
            while (!atEnd() && isWhitespace(peek())) {
                advance();
            }
            continue;
        }

        if (escaped == 'x' && isAtLeast(runtime::LuaVersion::Lua52)) {
            if (isHexDigit(peek()) && isHexDigit(peek(1))) {
                advance();
                advance();
            } else if (error == LexError::None) {
                error = LexError::InvalidEscapeSequence;
            }
            continue;
        }

        if (escaped == 'u' && isAtLeast(runtime::LuaVersion::Lua53) && match('{')) {
            std::size_t digitCount = 0;
            while (isHexDigit(peek())) {
                advance();
                ++digitCount;
            }

            if (digitCount == 0 || !match('}')) {
                if (error == LexError::None) {
                    error = LexError::InvalidEscapeSequence;
                }
            }
            continue;
        }

        if (error == LexError::None) {
            error = LexError::InvalidEscapeSequence;
        }
    }

    return makeToken(TokenKind::Invalid, start,
                     error == LexError::None ? LexError::UnterminatedString : error);
}

Token Lexer::scanBracketOrLongString(SourceLocation start)
{
    std::size_t equalsCount = 0;

    if (!consumeLongBracketOpen(equalsCount)) {
        advance();
        return makeToken(TokenKind::LeftBracket, start);
    }

    if (!consumeLongBracketBody(equalsCount)) {
        return makeToken(TokenKind::Invalid, start, LexError::UnterminatedLongString);
    }

    return makeToken(TokenKind::String, start);
}

Token Lexer::scanSymbol(SourceLocation start)
{
    const char character = advance();

    switch (character) {
    case '+':
        return makeToken(TokenKind::Plus, start);
    case '-':
        return makeToken(TokenKind::Minus, start);
    case '*':
        return makeToken(TokenKind::Multiply, start);
    case '/':
        if (isAtLeast(runtime::LuaVersion::Lua53) && match('/'))
            return makeToken(TokenKind::FloorDivide, start);
        return makeToken(TokenKind::Divide, start);
    case '%':
        if (isAtLeast(runtime::LuaVersion::Lua51))
            return makeToken(TokenKind::Modulo, start);
        return makeToken(TokenKind::Invalid, start, LexError::UnsupportedFeature);
    case '^':
        return makeToken(TokenKind::Power, start);
    case '#':
        if (isAtLeast(runtime::LuaVersion::Lua51))
            return makeToken(TokenKind::Length, start);
        return makeToken(TokenKind::Invalid, start, LexError::UnsupportedFeature);
    case '&':
        if (isAtLeast(runtime::LuaVersion::Lua53))
            return makeToken(TokenKind::BitwiseAnd, start);
        return makeToken(TokenKind::Invalid, start, LexError::UnsupportedFeature);
    case '|':
        if (isAtLeast(runtime::LuaVersion::Lua53))
            return makeToken(TokenKind::BitwiseOr, start);
        return makeToken(TokenKind::Invalid, start, LexError::UnsupportedFeature);
    case '~':
        if (match('='))
            return makeToken(TokenKind::NotEqual, start);
        if (isAtLeast(runtime::LuaVersion::Lua53))
            return makeToken(TokenKind::BitwiseNot, start);
        return makeToken(TokenKind::Invalid, start, LexError::UnsupportedFeature);
    case '=':
        return makeToken(match('=') ? TokenKind::Equal : TokenKind::Assign, start);
    case '<':
        if (match('='))
            return makeToken(TokenKind::LessEqual, start);
        if (isAtLeast(runtime::LuaVersion::Lua53) && match('<'))
            return makeToken(TokenKind::ShiftLeft, start);
        return makeToken(TokenKind::Less, start);
    case '>':
        if (match('='))
            return makeToken(TokenKind::GreaterEqual, start);
        if (isAtLeast(runtime::LuaVersion::Lua53) && match('>'))
            return makeToken(TokenKind::ShiftRight, start);
        return makeToken(TokenKind::Greater, start);
    case '(':
        return makeToken(TokenKind::LeftParen, start);
    case ')':
        return makeToken(TokenKind::RightParen, start);
    case '{':
        return makeToken(TokenKind::LeftBrace, start);
    case '}':
        return makeToken(TokenKind::RightBrace, start);
    case '[':
        return makeToken(TokenKind::LeftBracket, start);
    case ']':
        return makeToken(TokenKind::RightBracket, start);
    case ';':
        return makeToken(TokenKind::Semicolon, start);
    case ':':
        if (isAtLeast(runtime::LuaVersion::Lua52) && match(':'))
            return makeToken(TokenKind::DoubleColon, start);
        return makeToken(TokenKind::Colon, start);
    case ',':
        return makeToken(TokenKind::Comma, start);
    case '.':
        if (match('.')) {
            return makeToken(match('.') ? TokenKind::Vararg : TokenKind::Concatenate, start);
        }
        return makeToken(TokenKind::Dot, start);
    default:
        return makeToken(TokenKind::Invalid, start, LexError::UnexpectedCharacter);
    }
}

Token Lexer::next()
{
    if (const std::optional<Token> triviaError = skipTrivia()) {
        return *triviaError;
    }

    if (atEnd()) {
        return makeToken(TokenKind::EndOfFile, location());
    }

    const SourceLocation start     = location();
    const char           character = peek();

    if (isIdentifierStart(character))
        return scanIdentifier(start);
    if (isDigit(character) || (character == '.' && isDigit(peek(1))))
        return scanNumber(start);
    if (character == '\'' || character == '"')
        return scanShortString(start);
    if (character == '[')
        return scanBracketOrLongString(start);

    return scanSymbol(start);
}

std::vector<Token> Lexer::tokenize()
{
    std::vector<Token> tokens;

    while (true) {
        tokens.push_back(next());

        if (tokens.back().kind == TokenKind::EndOfFile) {
            break;
        }
    }

    return tokens;
}
} // namespace lunara::compiler
