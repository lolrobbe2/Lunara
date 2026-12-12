#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <compiler/parser.hpp>
#include <runtime/language_features.hpp>

namespace lunara::compiler
{
    /**
     * @brief Identifies a semantic error found after parsing.
     *
     * These diagnostics cover checks that require scope, control-flow, or
     * declaration information and therefore do not belong in the parser.
     */
    enum class SemanticError
    {
        BreakOutsideLoop,
        VarargOutsideFunction,
        UnsupportedFeature,
        UndeclaredGlobal,
        ReadOnlyAssignment,
        InvalidAttribute,
        MultipleCloseVariables,
        UnknownLabel,
        DuplicateLabel,
        JumpIntoLocalScope
    };

    /** @brief Describes the kind of symbol introduced into the name environment. */
    enum class SymbolKind
    {
        Local,
        Parameter,
        LoopVariable,
        VarargTable,
        Environment,
        Global
    };

    /** @brief Describes how a resolved variable name is used. */
    enum class NameAccess
    {
        Read,
        Write
    };

    /**
     * @brief Describes a declared or implicitly referenced variable.
     *
     * The declaration token retains a view into the source owned by
     * SemanticResult::source.
     */
    struct SemanticSymbol final
    {
        std::size_t id = 0;
        SymbolKind kind = SymbolKind::Local;
        Token declaration;
        bool isReadOnly = false;
        bool isToBeClosed = false;
        bool isImplicit = false;
        /** @brief Lexical _ENV symbol used by an explicitly declared global, when applicable. */
        std::optional<std::size_t> environmentSymbolId;
    };

    /**
     * @brief Associates a variable-name occurrence with its resolved symbol.
     *
     * Member names and table keys are not variable references and are not
     * included. A direct name used as an assignment target has Write access.
     * For global references in Lua 5.2 and later, environmentSymbolId identifies
     * the lexical `_ENV` binding used to access that global.
     */
    struct NameResolution final
    {
        Token token;
        std::size_t symbolId = 0;
        NameAccess access = NameAccess::Read;
        std::optional<std::size_t> environmentSymbolId;
    };

    /** @brief Describes one semantic diagnostic and its source location. */
    struct SemanticDiagnostic final
    {
        SemanticError error = SemanticError::UnsupportedFeature;
        SourceLocation location;
        std::string message;
    };

    /**
     * @brief Contains the analyzed AST, symbol table, name bindings, and diagnostics.
     *
     * The retained source storage keeps token lexeme views in the AST, symbols,
     * and name resolutions valid after the Parser and SemanticAnalyzer are gone.
     * Parsing diagnostics are preserved separately from semantic diagnostics.
     */
    struct SemanticResult final
    {
        std::vector<SemanticDiagnostic> diagnostics;
        std::vector<SemanticSymbol>     symbols;
        std::vector<NameResolution>     nameResolutions;
        std::vector<ParseDiagnostic>    parseDiagnostics;

        // Lifetime dependencies: AST -> arena and source.
        std::shared_ptr<const std::string>                   source;
        std::shared_ptr<std::pmr::monotonic_buffer_resource> astStorage;
        BlockPtr                                             chunk;

        SemanticResult() = default;

        SemanticResult(const SemanticResult&)            = delete;
        SemanticResult& operator=(const SemanticResult&) = delete;

        SemanticResult(SemanticResult&&) noexcept            = default;
        SemanticResult& operator=(SemanticResult&&) noexcept = default;
        [[nodiscard]] bool succeeded() const noexcept
        {
            return diagnostics.empty() && parseDiagnostics.empty();
        }
    };

    /**
     * @brief Performs name resolution and semantic validation on a parsed Lua chunk.
     *
     * The analyzer validates lexical variable scopes, read-only locals, loop
     * control, vararg use, Lua 5.2+ labels and gotos, and Lua 5.5 global
     * declarations. It does not execute code or perform type inference.
     *
     * Each call to analyze starts with a fresh symbol and scope environment.
     */
    class SemanticAnalyzer final
    {
    public:
        explicit SemanticAnalyzer(runtime::LuaVersion version);
        ~SemanticAnalyzer();

        [[nodiscard]] SemanticResult analyze(ParseResult&& parsed);

    private:
        struct Implementation;

        runtime::LuaVersion             version_;
        std::unique_ptr<Implementation> implementation_;
    };
}
