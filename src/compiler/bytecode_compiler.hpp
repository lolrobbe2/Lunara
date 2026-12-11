#pragma once

#include <optional>
#include <string>
#include <vector>

#include <compiler/bytecode.hpp>
#include <compiler/semantic_analyzer.hpp>
#include <runtime/language_features.hpp>

namespace lunara::compiler
{
    /** @brief Identifies a failure encountered while lowering an AST to bytecode. */
    enum class CompileError
    {
        InvalidSemanticResult,
        InvalidAst,
        UnresolvedName,
        UnsupportedNode,
        UnsupportedFeature,
        InvalidStringLiteral,
        RegisterLimitExceeded,
        ConstantPoolExhausted,
        NestedFunctionLimitExceeded,
        InvalidControlFlow,
        BytecodeVerificationFailed
    };

    /** @brief Describes one bytecode compilation diagnostic. */
    struct CompileDiagnostic final
    {
        CompileError error = CompileError::InvalidAst;
        SourceLocation location;
        std::string message;
    };

    /**
     * @brief Contains a compiled bytecode chunk and any lowering diagnostics.
     *
     * A chunk may be present even when diagnostics were produced, allowing
     * development tools to inspect partially lowered output. Execution should
     * only use a result for which succeeded() returns true.
     */
    struct CompileResult final
    {
        std::optional<BytecodeChunk> chunk;
        std::vector<CompileDiagnostic> diagnostics;

        /** @brief Checks whether lowering and bytecode verification succeeded. */
        [[nodiscard]] bool succeeded() const noexcept
        {
            return chunk.has_value() && diagnostics.empty();
        }

        /** @brief Allows a CompileResult to be used directly in a boolean condition. */
        explicit operator bool() const noexcept
        {
            return succeeded();
        }
    };

    /**
     * @brief Lowers a semantically analyzed Lua AST into Lunara bytecode.
     *
     * The compiler consumes SemanticResult::nameResolutions rather than
     * performing name lookup again. Locals are assigned virtual registers,
     * captured locals become upvalues, and global accesses use the resolved
     * environment binding for Lua 5.2 and later.
     *
     * This is an initial lowering implementation. Unsupported AST forms are
     * reported explicitly instead of silently generating incorrect code.
     */
    class BytecodeCompiler final
    {
    public:
        /**
         * @brief Creates a compiler for one Lua language version.
         * @param version Lua language version whose semantics are being compiled.
         */
        explicit BytecodeCompiler(runtime::LuaVersion version);

        /**
         * @brief Compiles a semantic-analysis result into a bytecode chunk.
         * @param semantic Result returned by SemanticAnalyzer::analyze().
         * @return Bytecode chunk and all lowering or verification diagnostics.
         */
        [[nodiscard]] CompileResult compile(const SemanticResult& semantic) const;

    private:
        runtime::LuaVersion version_;
    };
}
