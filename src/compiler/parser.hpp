#pragma once

#include <compiler/ast.hpp>
#include <runtime/language_features.hpp>

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include <limits>
#include <memory_resource>
#include <new>

namespace lunara::compiler {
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
    BlockPtr                           chunk;
    std::vector<ParseDiagnostic>       diagnostics;
    std::shared_ptr<const std::string> source;

    // Keeps AST allocations alive until the AST is destroyed.
    std::shared_ptr<std::pmr::monotonic_buffer_resource> astStorage;

    ParseResult() = default;

    ParseResult(BlockPtr parsedChunk, std::vector<ParseDiagnostic> parsedDiagnostics,
                std::shared_ptr<const std::string>                   parsedSource,
                std::shared_ptr<std::pmr::monotonic_buffer_resource> storage)
        : chunk(std::move(parsedChunk))
        , diagnostics(std::move(parsedDiagnostics))
        , source(std::move(parsedSource))
        , astStorage(std::move(storage))
    {
    }

    ParseResult(const ParseResult&)            = delete;
    ParseResult& operator=(const ParseResult&) = delete;

    ParseResult(ParseResult&& other) noexcept
        : chunk(std::move(other.chunk))
        , diagnostics(std::move(other.diagnostics))
        , source(std::move(other.source))
        , astStorage(std::move(other.astStorage))
    {
    }

    ParseResult& operator=(ParseResult&& other) noexcept
    {
        if (this != &other) {
            // Destroy the previous AST before replacing its arena.
            chunk       = std::move(other.chunk);
            diagnostics = std::move(other.diagnostics);
            source      = std::move(other.source);
            astStorage  = std::move(other.astStorage);
        }

        return *this;
    }

    ~ParseResult()
    {
        // Child nodes must be destroyed before the arena.
        chunk.reset();
    }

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

    std::shared_ptr<std::pmr::monotonic_buffer_resource> astResource_;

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
    std::vector<ExpressionPtr>       parseArguments();
    std::vector<ExpressionPtr>       parseExpressionList();
    std::vector<VariableDeclaration> parseVariableDeclarations(bool allowPrefixAttribute,
                                                               bool globalDeclaration,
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
