#pragma once

#include <compiler/token.hpp>
#include <runtime/language_features.hpp>

#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

namespace lunara::compiler {
/**
 * @brief Tokenizes Lua source code according to a specific Lua version.
 *
 * The lexer uses the selected Lua version to determine which keywords,
 * operators, and lexical constructs are valid.
 *
 * Supports Lua 5.0 and later versions.
 *
 * @note The source is stored as a std::string_view. The original source
 *       must remain alive for the lifetime of the Lexer.
 */
class Lexer final
{
public:
    /**
     * @brief Constructs a lexer for the given source and Lua version.
     *
     * @param source Source code to tokenize.
     * @param version Lua language version used for lexical analysis.
     */
    Lexer(std::string_view source, runtime::LuaVersion version) noexcept;

    /**
     * @brief Retrieves the next token from the source.
     *
     * Advances the lexer until the next token is produced.
     *
     * @return The next token.
     */
    Token next();

    /**
     * @brief Tokenizes the remaining source.
     *
     * Repeatedly retrieves tokens until the entire source has been
     * processed.
     *
     * @return A vector containing the resulting tokens.
     */
    std::vector<Token> tokenize();

private:
    std::string_view    source_;
    runtime::LuaVersion version_;
    std::size_t         current_ = 0;
    std::size_t         line_    = 1;
    std::size_t         column_  = 1;

    /**
     * @brief Checks whether the lexer has reached the end of the source.
     *
     * @return True if no more source characters are available.
     */
    bool atEnd() const noexcept;

    /**
     * @brief Peeks at a character without advancing the lexer.
     *
     * @param lookahead Number of characters to look ahead.
     * @return The character at the requested position.
     */
    char peek(std::size_t lookahead = 0) const noexcept;

    /**
     * @brief Matches and consumes the next character if it equals expected.
     *
     * @param expected Character to match.
     * @return True if the character matched and was consumed.
     */
    bool match(char expected) noexcept;

    /**
     * @brief Consumes the next source character.
     *
     * Updates the current source position, line, and column.
     *
     * @return The consumed character.
     */
    char advance() noexcept;

    /**
     * @brief Checks whether the configured Lua version meets a minimum version.
     *
     * @param version Minimum Lua version to check.
     * @return True if the configured version is greater than or equal
     *         to the specified version.
     */
    bool isAtLeast(runtime::LuaVersion version) const noexcept;

    /**
     * @brief Gets the current source location.
     *
     * @return The current line and column information.
     */
    SourceLocation location() const noexcept;

    /**
     * @brief Constructs a token using the specified kind and source location.
     *
     * @param kind Kind of token to create.
     * @param start Source location where the token begins.
     * @param error Optional lexical error associated with the token.
     * @return The constructed token.
     */
    Token makeToken(TokenKind kind, SourceLocation start,
                    LexError error = LexError::None) const noexcept;

    /**
     * @brief Checks whether a character is an ASCII decimal digit.
     *
     * @param character Character to inspect.
     * @return True if the character is between '0' and '9'.
     */
    static bool isDigit(char character) noexcept;

    /**
     * @brief Checks whether a character is an ASCII hexadecimal digit.
     *
     * @param character Character to inspect.
     * @return True if the character is a hexadecimal digit.
     */
    static bool isHexDigit(char character) noexcept;

    /**
     * @brief Checks whether a character is Lua whitespace.
     *
     * @param character Character to inspect.
     * @return True if the character is considered whitespace.
     */
    static bool isWhitespace(char character) noexcept;

    /**
     * @brief Checks whether a character can begin an identifier.
     *
     * @param character Character to inspect.
     * @return True if the character is valid at the beginning
     *         of an identifier.
     */
    static bool isIdentifierStart(char character) noexcept;

    /**
     * @brief Checks whether a character can continue an identifier.
     *
     * @param character Character to inspect.
     * @return True if the character is valid after the first
     *         character of an identifier.
     */
    static bool isIdentifierContinue(char character) noexcept;

    /**
     * @brief Checks whether the given text is a keyword in the configured Lua version.
     *
     * @param text Identifier text to inspect.
     * @return True if the text is a keyword in the selected version.
     */
    bool isKeyword(std::string_view text) const noexcept;

    /**
     * @brief Checks whether a long-bracket opening sequence is present.
     *
     * @return True if the current source position begins a valid
     *         long-bracket opening sequence.
     */
    bool hasLongBracketOpen() const noexcept;

    /**
     * @brief Consumes a long-bracket opening sequence.
     *
     * @param equalsCount Receives the number of '=' characters
     *        in the opening delimiter.
     * @return True if an opening sequence was successfully consumed.
     */
    bool consumeLongBracketOpen(std::size_t& equalsCount) noexcept;

    /**
     * @brief Consumes the body of a long-bracket construct.
     *
     * Searches for the matching closing delimiter using the
     * specified number of '=' characters.
     *
     * @param equalsCount Number of '=' characters in the delimiter.
     * @return True if the matching closing delimiter was found.
     */
    bool consumeLongBracketBody(std::size_t equalsCount) noexcept;

    /**
     * @brief Skips whitespace and comments before the next token.
     *
     * @return An optional token when trivia processing needs to return
     *         one, or std::nullopt when trivia has been consumed.
     */
    std::optional<Token> skipTrivia();

    /**
     * @brief Scans an identifier or keyword.
     *
     * @param start Source location where the identifier begins.
     * @return The resulting identifier or keyword token.
     */
    Token scanIdentifier(SourceLocation start);

    /**
     * @brief Scans a numeric literal.
     *
     * Handles numeric formats supported by the configured Lua version.
     *
     * @param start Source location where the number begins.
     * @return The resulting numeric token.
     */
    Token scanNumber(SourceLocation start);

    /**
     * @brief Scans a short string literal.
     *
     * Handles quoted string literals and their escape sequences
     * according to the configured Lua version.
     *
     * @param start Source location where the string begins.
     * @return The resulting string token.
     */
    Token scanShortString(SourceLocation start);

    /**
     * @brief Scans a long string literal.
     *
     * Handles long-bracket string delimiters according to the
     * configured Lua version.
     *
     * @param start Source location where the string begins.
     * @return The resulting string token.
     */
    Token scanLongString(SourceLocation start);

    /**
     * @brief Scans an operator or punctuation symbol.
     *
     * Recognizes symbols according to the configured Lua version.
     *
     * @param start Source location where the symbol begins.
     * @return The resulting symbol token.
     */
    Token scanSymbol(SourceLocation start);
};
} // namespace lunara::compiler