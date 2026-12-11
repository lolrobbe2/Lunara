#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string_view>
#include <utility>

#include <compiler/bytecode_compiler.hpp>
#include <compiler/parser.hpp>
#include <compiler/semantic_analyzer.hpp>

namespace
{
    using namespace lunara::compiler;

    struct PipelineResult final
    {
        ParseResult parsed;
        SemanticResult semantic;
        CompileResult compiled;
    };

    /** @brief Runs the parser, semantic analyzer, and bytecode compiler for a source snippet. */
    PipelineResult compileSource(std::string_view source, lunara::runtime::LuaVersion version)
    {
        Parser parser(source, version);
        ParseResult parsed = parser.parse();

        SemanticResult semantic;
        if (parsed.succeeded())
        {
            SemanticAnalyzer analyzer(version);
            semantic = analyzer.analyze(parsed);
        }

        CompileResult compiled;
        if (semantic.succeeded())
        {
            BytecodeCompiler compiler(version);
            compiled = compiler.compile(semantic);
        }

        return { std::move(parsed), std::move(semantic), std::move(compiled) };
    }
}

TEST_CASE("Bytecode compiler lowers local arithmetic and return", "[compiler][bytecode]")
{
    PipelineResult pipeline = compileSource(
        "local value = 20 + 22; return value",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.parsed.succeeded());
    REQUIRE(pipeline.semantic.succeeded());
    REQUIRE(pipeline.compiled.succeeded());
    REQUIRE(pipeline.compiled.chunk.has_value());
    REQUIRE(BytecodeVerifier::verify(*pipeline.compiled.chunk).empty());
}

TEST_CASE("Bytecode compiler lowers conditional and loop control flow", "[compiler][bytecode]")
{
    PipelineResult pipeline = compileSource(
        "local value = 0; while value < 3 do value = value + 1 end; "
        "if value == 3 then return true else return false end",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.compiled.succeeded());
    const FunctionPrototype& function = pipeline.compiled.chunk->mainFunction;
    REQUIRE(std::any_of(function.instructions.begin(), function.instructions.end(),
        [](const Instruction& instruction)
        {
            return instruction.opcode == Opcode::JumpIfFalse;
        }));
    REQUIRE(BytecodeVerifier::verify(*pipeline.compiled.chunk).empty());
}

TEST_CASE("Bytecode compiler records nested closure captures", "[compiler][bytecode][closures]")
{
    PipelineResult pipeline = compileSource(
        "local value = 10; "
        "local function outer() return function() value = value + 1; return value end end; "
        "return outer",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.compiled.succeeded());
    const FunctionPrototype& main = pipeline.compiled.chunk->mainFunction;
    REQUIRE(main.nestedFunctions.size() == 1);

    const FunctionPrototype& outer = main.nestedFunctions.front();
    REQUIRE(outer.upvalues.size() == 1);
    REQUIRE(outer.upvalues.front().isLocal);
    REQUIRE(outer.nestedFunctions.size() == 1);

    const FunctionPrototype& inner = outer.nestedFunctions.front();
    REQUIRE(inner.upvalues.size() == 1);
    REQUIRE_FALSE(inner.upvalues.front().isLocal);
    REQUIRE(inner.upvalues.front().index == 0);
}

TEST_CASE("Bytecode compiler packs call arguments and fixed multi-results", "[compiler][bytecode]")
{
    PipelineResult pipeline = compileSource(
        "local function values() return 4, 5 end; "
        "local first, second = values(); return first + second",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.compiled.succeeded());
    const FunctionPrototype& main = pipeline.compiled.chunk->mainFunction;
    REQUIRE(std::any_of(main.instructions.begin(), main.instructions.end(),
        [](const Instruction& instruction)
        {
            return instruction.opcode == Opcode::Call
                && std::holds_alternative<ImmediateOperand>(instruction.c.value)
                && std::get<ImmediateOperand>(instruction.c.value).value == 2;
        }));
}

TEST_CASE("A single call in a return statement becomes a tail call", "[compiler][bytecode]")
{
    PipelineResult pipeline = compileSource(
        "local function value() return 7 end; return value()",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.compiled.succeeded());
    const FunctionPrototype& main = pipeline.compiled.chunk->mainFunction;
    REQUIRE(std::any_of(main.instructions.begin(), main.instructions.end(),
        [](const Instruction& instruction)
        {
            return instruction.opcode == Opcode::TailCall;
        }));
}

TEST_CASE("Global access uses the selected Lua environment model", "[compiler][bytecode][versions]")
{
    PipelineResult lua51 = compileSource(
        "return print('legacy')", lunara::runtime::LuaVersion::Lua51);
    REQUIRE(lua51.compiled.succeeded());
    REQUIRE(std::any_of(lua51.compiled.chunk->mainFunction.instructions.begin(),
        lua51.compiled.chunk->mainFunction.instructions.end(),
        [](const Instruction& instruction)
        {
            return instruction.opcode == Opcode::GetGlobal;
        }));

    PipelineResult lua52 = compileSource(
        "return print('environment')", lunara::runtime::LuaVersion::Lua52);
    REQUIRE(lua52.compiled.succeeded());
    REQUIRE(std::any_of(lua52.compiled.chunk->mainFunction.instructions.begin(),
        lua52.compiled.chunk->mainFunction.instructions.end(),
        [](const Instruction& instruction)
        {
            return instruction.opcode == Opcode::GetField;
        }));
}

TEST_CASE("String literals are decoded into owned byte constants", "[compiler][bytecode]")
{
    PipelineResult pipeline = compileSource(
        "local message = 'hello\\nworld'; return message",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.compiled.succeeded());
    const FunctionPrototype& function = pipeline.compiled.chunk->mainFunction;
    REQUIRE(std::any_of(function.constants.begin(), function.constants.end(),
        [](const Constant& constant)
        {
            const StringConstant* string = std::get_if<StringConstant>(&constant);
            return string != nullptr && string->bytes == "hello\nworld";
        }));
}

TEST_CASE("Compiler rejects a goto that exits captured or close-variable scopes", "[compiler][bytecode][diagnostics]")
{
    PipelineResult pipeline = compileSource(
        "do local value = 1; local function capture() return value end; "
        "goto outside end; ::outside:: return 1",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.parsed.succeeded());
    REQUIRE(pipeline.semantic.succeeded());
    REQUIRE_FALSE(pipeline.compiled.succeeded());
    REQUIRE(std::any_of(pipeline.compiled.diagnostics.begin(), pipeline.compiled.diagnostics.end(),
        [](const CompileDiagnostic& diagnostic)
        {
            return diagnostic.error == CompileError::UnsupportedFeature;
        }));
}

TEST_CASE("Numeric and generic for lowering is reported as unsupported", "[compiler][bytecode][diagnostics]")
{
    PipelineResult pipeline = compileSource(
        "for index = 1, 3 do print(index) end",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.parsed.succeeded());
    REQUIRE(pipeline.semantic.succeeded());
    REQUIRE_FALSE(pipeline.compiled.succeeded());
    REQUIRE(std::any_of(pipeline.compiled.diagnostics.begin(), pipeline.compiled.diagnostics.end(),
        [](const CompileDiagnostic& diagnostic)
        {
            return diagnostic.error == CompileError::UnsupportedNode;
        }));
}

TEST_CASE("Bytecode compiler supports a Lua 5.0 chunk without modern syntax", "[compiler][bytecode][versions]")
{
    PipelineResult pipeline = compileSource(
        "local value = 5; return value",
        lunara::runtime::LuaVersion::Lua50);

    REQUIRE(pipeline.parsed.succeeded());
    REQUIRE(pipeline.semantic.succeeded());
    REQUIRE(pipeline.compiled.succeeded());
}

TEST_CASE("Lua 5.5 global declarations store through their lexical _ENV", "[compiler][bytecode][versions]")
{
    PipelineResult pipeline = compileSource(
        "local _ENV = {}; global answer = 42; return answer",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.parsed.succeeded());
    REQUIRE(pipeline.semantic.succeeded());
    REQUIRE(pipeline.compiled.succeeded());

    const FunctionPrototype& function = pipeline.compiled.chunk->mainFunction;
    REQUIRE(std::any_of(function.instructions.begin(), function.instructions.end(),
        [](const Instruction& instruction)
        {
            return instruction.opcode == Opcode::SetField;
        }));
}
