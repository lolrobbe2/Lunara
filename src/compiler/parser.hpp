#pragma once

#include <compiler/ast.hpp>
#include <runtime/language_features.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include <limits>
#include <memory_resource>
#include <new>

namespace lunara::compiler {

namespace detail {
class AstStorage final
{
public:
    AstStorage() : resource_(initialBuffer_.data(), initialBuffer_.size()) {}

    AstStorage(const AstStorage&)            = delete;
    AstStorage& operator=(const AstStorage&) = delete;

    [[nodiscard]] std::pmr::monotonic_buffer_resource& resource() noexcept
    {
        return resource_;
    }

private:
    // Used first; larger ASTs automatically fall back to heap allocations.
    alignas(std::max_align_t) std::array<std::byte, 4096> initialBuffer_;

    // Declared after the buffer so the resource is destroyed first.
    std::pmr::monotonic_buffer_resource resource_;
};
} // namespace detail

/** @brief Identifies a syntax error reported during parsing. */
enum class ParseError
{
    UnexpectedToken,
    ExpectedToken,
    InvalidStatement,
    InvalidAssignmentTarget,
    InvalidAttribute,
    UnsupportedFeature,
    InvalidVararg,
    ReturnMustBeLast
};

/** @brief Describes one parser diagnostic and its source location. */
struct ParseDiagnostic final
{
    ParseError     error = ParseError::UnexpectedToken;
    SourceLocation location;
    std::string    message;
    LexError       lexicalError = LexError::None;
};

/**
 * @brief Contains the parsed chunk, diagnostics, and storage for token lexemes.
 *
 * The retained source text keeps the string views inside AST tokens valid,
 * even after the Parser instance has been destroyed.
 */
struct ParseResult final
{
    std::shared_ptr<const std::string>  source;
    std::unique_ptr<detail::AstStorage> astStorage;
    BlockPtr                            chunk;
    std::vector<ParseDiagnostic>        diagnostics;

    [[nodiscard]] bool succeeded() const noexcept
    {
        return diagnostics.empty();
    }

    explicit operator bool() const noexcept
    {
        return succeeded();
    }
};

/**
 * @brief Parses Lua source text into a version-aware abstract syntax tree.
 *
 * Parser owns a copy of the input source and retains that storage in the
 * returned ParseResult. Grammar features are selected using LuaVersion.
 */
class Parser final
{
public:
    /**
     * @brief Constructs a parser for a source chunk and target Lua version.
     * @param source Lua source code to parse.
     * @param version Lua language version whose grammar should be applied.
     */
    Parser(std::string_view source, runtime::LuaVersion version);

    /**
     * @brief Parses the complete source chunk.
     * @return AST plus all syntax and lexical diagnostics found.
     */
    [[nodiscard]] ParseResult parse();

private:
    std::shared_ptr<const std::string> source_;
    runtime::LuaVersion                 version_;

    std::unique_ptr<detail::AstStorage> astResource_;

    std::vector<Token>           tokens_;
    std::size_t                  current_ = 0;
    std::vector<ParseDiagnostic> diagnostics_;

    const Token& peek(std::size_t lookahead = 0) const noexcept;
    const Token& previous() const noexcept;
    bool         atEnd() const noexcept;
    Token        advance() noexcept;
    bool         check(TokenKind kind) const noexcept;
    bool         match(TokenKind kind) noexcept;
    bool         checkKeyword(std::string_view keyword) const noexcept;
    bool         matchKeyword(std::string_view keyword) noexcept;
    Token        consume(TokenKind kind, std::string_view expectation);
    Token        consumeIdentifier(std::string_view expectation);
    void         report(ParseError error, const Token& token, std::string message,
                        LexError lexicalError = LexError::None);
    bool         isAtLeast(runtime::LuaVersion version) const noexcept;
    bool         isBlockTerminator() const noexcept;
    void         synchronizeStatement() noexcept;

    BlockPtr     parseBlock();
    StatementPtr parseStatement();
    StatementPtr parseIfStatement(SourceLocation start);
    StatementPtr parseForStatement(SourceLocation start);
    StatementPtr parseLocalStatement(SourceLocation start);
    StatementPtr parseGlobalStatement(SourceLocation start);
    StatementPtr parseFunctionDeclaration(SourceLocation start);
    StatementPtr parsePrefixStatement(SourceLocation start);
    StatementPtr parseReturnStatement(SourceLocation start);
    StatementPtr parseBreakStatement(SourceLocation start);
    StatementPtr parseGotoStatement(SourceLocation start);
    StatementPtr parseLabelStatement(SourceLocation start);

    FunctionDefinition               parseFunctionBody();
    ExpressionPtr                    parseExpression(int minimumPrecedence = 1);
    ExpressionPtr                    parseSimpleExpression();
    ExpressionPtr                    parsePrefixExpression();
    ExpressionPtr                    parseTableConstructor();
    std::pmr::vector<ExpressionPtr>  parseArguments();
    std::pmr::vector<ExpressionPtr>  parseExpressionList();

    std::pmr::vector<VariableDeclaration>
                      parseVariableDeclarations(bool allowPrefixAttribute, bool globalDeclaration,
                                                VariableAttribute& prefixAttribute);
    VariableAttribute                parseAttribute(bool globalDeclaration);

    int  binaryPrecedence(const Token& token) const noexcept;
    bool isRightAssociative(const Token& token) const noexcept;
    bool isUnaryOperator(const Token& token) const noexcept;
    int  unaryPrecedence() const noexcept;
    bool isAssignable(const ExpressionPtr& expression) const noexcept;
    bool isCallExpression(const ExpressionPtr& expression) const noexcept;

    ExpressionPtr makeExpression(SourceLocation location, Expression::Node node);
    StatementPtr  makeStatement(SourceLocation location, Statement::Node node);
};
} // namespace lunara::compiler
