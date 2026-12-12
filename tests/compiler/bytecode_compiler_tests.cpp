#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string_view>
#include <utility>
#include <variant>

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
            semantic = analyzer.analyze(std::move(parsed));
        }

        CompileResult compiled;
        if (semantic.succeeded())
        {
            BytecodeCompiler compiler(version);
            compiled = compiler.compile(semantic);
        }

        return { std::move(parsed), std::move(semantic), std::move(compiled) };
    }

    [[nodiscard]] bool hasOpcode(const FunctionPrototype& function, Opcode opcode)
    {
        return std::any_of(function.instructions.begin(), function.instructions.end(),
            [opcode](const Instruction& instruction)
            {
                return instruction.opcode == opcode;
            });
    }

    [[nodiscard]] bool hasImmediate(const Operand& operand, std::int64_t value)
    {
        const ImmediateOperand* immediate = std::get_if<ImmediateOperand>(&operand.value);
        return immediate != nullptr && immediate->value == value;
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

TEST_CASE("Bytecode compiler lowers conditional and while-loop control flow", "[compiler][bytecode]")
{
    PipelineResult pipeline = compileSource(
        "local value = 0; while value < 3 do value = value + 1 end; "
        "if value == 3 then return true else return false end",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.compiled.succeeded());
    const FunctionPrototype& function = pipeline.compiled.chunk->mainFunction;
    REQUIRE(hasOpcode(function, Opcode::JumpIfFalse));
    REQUIRE(BytecodeVerifier::verify(*pipeline.compiled.chunk).empty());
}

TEST_CASE("Bytecode compiler lowers numeric for loops", "[compiler][bytecode][loops]")
{
    PipelineResult pipeline = compileSource(
        "local sum = 0; for index = 1, 4 do sum = sum + index end; return sum",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.parsed.succeeded());
    REQUIRE(pipeline.semantic.succeeded());
    REQUIRE(pipeline.compiled.succeeded());

    const FunctionPrototype& function = pipeline.compiled.chunk->mainFunction;
    REQUIRE(hasOpcode(function, Opcode::NumericForPrepare));
    REQUIRE(hasOpcode(function, Opcode::NumericForLoop));
    REQUIRE(BytecodeVerifier::verify(*pipeline.compiled.chunk).empty());
}

TEST_CASE("Bytecode compiler lowers generic for loops for Lua 5.1", "[compiler][bytecode][loops]")
{
    PipelineResult pipeline = compileSource(
        "for key, value in iterator, state, initial do print(key, value) end",
        lunara::runtime::LuaVersion::Lua51);

    REQUIRE(pipeline.parsed.succeeded());
    REQUIRE(pipeline.semantic.succeeded());
    REQUIRE(pipeline.compiled.succeeded());

    const FunctionPrototype& function = pipeline.compiled.chunk->mainFunction;
    REQUIRE(hasOpcode(function, Opcode::GenericForCall));
    REQUIRE(hasOpcode(function, Opcode::GenericForLoop));
    REQUIRE(BytecodeVerifier::verify(*pipeline.compiled.chunk).empty());
}

TEST_CASE("Lua 5.4 generic for loop marks its fourth control value to be closed", "[compiler][bytecode][loops]")
{
    PipelineResult pipeline = compileSource(
        "for value in iterator, state, initial, closing do print(value) end",
        lunara::runtime::LuaVersion::Lua54);

    REQUIRE(pipeline.parsed.succeeded());
    REQUIRE(pipeline.semantic.succeeded());
    REQUIRE(pipeline.compiled.succeeded());
    REQUIRE(hasOpcode(pipeline.compiled.chunk->mainFunction, Opcode::ToBeClosed));
    REQUIRE(hasOpcode(pipeline.compiled.chunk->mainFunction, Opcode::Close));
}

TEST_CASE("Bytecode compiler preserves nested closure captures", "[compiler][bytecode][closures]")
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

TEST_CASE("Bytecode compiler expands final multi-result call arguments", "[compiler][bytecode][multireturn]")
{
    PipelineResult pipeline = compileSource(
        "local function values() return 4, 5 end; "
        "local function consume(...) return ... end; "
        "local result = consume(9, values()); return result",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.compiled.succeeded());
    const FunctionPrototype& function = pipeline.compiled.chunk->mainFunction;
    REQUIRE(hasOpcode(function, Opcode::MoveRange));
    const bool hasOpenArgumentCall = std::any_of(
        function.instructions.begin(), function.instructions.end(),
        [](const Instruction& instruction) {
            return (instruction.opcode == Opcode::Call || instruction.opcode == Opcode::TailCall) &&
                   hasImmediate(instruction.b, -1);
        });
    REQUIRE(hasOpenArgumentCall);
}

TEST_CASE("Bytecode compiler expands the final array field of a table constructor", "[compiler][bytecode][multireturn]")
{
    PipelineResult pipeline = compileSource(
        "local function values() return 2, 3 end; return { 1, values() }",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.compiled.succeeded());
    REQUIRE(hasOpcode(pipeline.compiled.chunk->mainFunction, Opcode::SetList));
    REQUIRE_FALSE(hasOpcode(pipeline.compiled.chunk->mainFunction, Opcode::MoveRange));
}

TEST_CASE("Bytecode compiler expands open results after fixed return values", "[compiler][bytecode][multireturn]")
{
    PipelineResult pipeline = compileSource(
        "local function values() return 2, 3 end; return 1, values()",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.compiled.succeeded());
    const FunctionPrototype& function = pipeline.compiled.chunk->mainFunction;
    REQUIRE(hasOpcode(function, Opcode::MoveRange));
    REQUIRE(std::any_of(function.instructions.begin(), function.instructions.end(),
        [](const Instruction& instruction)
        {
            return instruction.opcode == Opcode::Return && hasImmediate(
                instruction.b, -1);
        }));
}

TEST_CASE("Lua 5.0 implicit arg vararg table is materialized", "[compiler][bytecode][versions]")
{
    PipelineResult pipeline = compileSource(
        "local function collect(...) return arg.n, arg[1] end; return collect",
        lunara::runtime::LuaVersion::Lua50);

    REQUIRE(pipeline.parsed.succeeded());
    REQUIRE(pipeline.semantic.succeeded());
    REQUIRE(pipeline.compiled.succeeded());
    REQUIRE(pipeline.compiled.chunk->mainFunction.nestedFunctions.size() == 1);

    const FunctionPrototype& function = pipeline.compiled.chunk->mainFunction.nestedFunctions.front();
    REQUIRE(hasOpcode(function, Opcode::Vararg));
    REQUIRE(hasOpcode(function, Opcode::VarargCount));
    REQUIRE(hasOpcode(function, Opcode::SetList));
}

TEST_CASE("Lua 5.5 named vararg table is materialized", "[compiler][bytecode][versions]")
{
    PipelineResult pipeline = compileSource(
        "local function collect(...rest) return rest.n, rest[1] end; return collect",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.parsed.succeeded());
    REQUIRE(pipeline.semantic.succeeded());
    REQUIRE(pipeline.compiled.succeeded());
    REQUIRE(pipeline.compiled.chunk->mainFunction.nestedFunctions.size() == 1);

    const FunctionPrototype& function = pipeline.compiled.chunk->mainFunction.nestedFunctions.front();
    REQUIRE(hasOpcode(function, Opcode::Vararg));
    REQUIRE(hasOpcode(function, Opcode::VarargCount));
    REQUIRE(hasOpcode(function, Opcode::SetList));
}

TEST_CASE("A single call in a return statement becomes a tail call", "[compiler][bytecode]")
{
    PipelineResult pipeline = compileSource(
        "local function value() return 7 end; return value()",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.compiled.succeeded());
    REQUIRE(hasOpcode(pipeline.compiled.chunk->mainFunction, Opcode::TailCall));
}

TEST_CASE("Calls in a scope with to-be-closed locals are not tail calls", "[compiler][bytecode][close]")
{
    PipelineResult pipeline = compileSource(
        "local function target() return 7 end; "
        "local function caller(resource) local guard <close> = resource; return target() end; "
        "return caller",
        lunara::runtime::LuaVersion::Lua54);

    REQUIRE(pipeline.parsed.succeeded());
    REQUIRE(pipeline.semantic.succeeded());
    REQUIRE(pipeline.compiled.succeeded());
    REQUIRE(pipeline.compiled.chunk->mainFunction.nestedFunctions.size() == 2);

    const FunctionPrototype& caller = pipeline.compiled.chunk->mainFunction.nestedFunctions[1];
    REQUIRE(hasOpcode(caller, Opcode::Call));
    REQUIRE(hasOpcode(caller, Opcode::Close));
    REQUIRE_FALSE(hasOpcode(caller, Opcode::TailCall));
}

TEST_CASE("Goto leaving a captured local scope is routed through cleanup", "[compiler][bytecode][goto]")
{
    PipelineResult pipeline = compileSource(
        "do local value = 1; local function capture() return value end; "
        "goto outside end; ::outside:: return 1",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.parsed.succeeded());
    REQUIRE(pipeline.semantic.succeeded());
    REQUIRE(pipeline.compiled.succeeded());
    REQUIRE(hasOpcode(pipeline.compiled.chunk->mainFunction, Opcode::Close));
}

TEST_CASE("Backward goto leaving a captured local in the same block closes it", "[compiler][bytecode][goto]")
{
    PipelineResult pipeline = compileSource(
        "local function run() ::again:: local value = 1; "
        "local function capture() return value end; goto again end; return run",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.parsed.succeeded());
    REQUIRE(pipeline.semantic.succeeded());
    REQUIRE(pipeline.compiled.succeeded());
    REQUIRE(pipeline.compiled.chunk->mainFunction.nestedFunctions.size() == 1);
    REQUIRE(hasOpcode(pipeline.compiled.chunk->mainFunction.nestedFunctions.front(), Opcode::Close));
}

TEST_CASE("Backward goto leaving a to-be-closed local emits cleanup", "[compiler][bytecode][goto][close]")
{
    PipelineResult pipeline = compileSource(
        "local function run(resource) ::again:: local guard <close> = resource; "
        "goto again end; return run",
        lunara::runtime::LuaVersion::Lua54);

    REQUIRE(pipeline.parsed.succeeded());
    REQUIRE(pipeline.semantic.succeeded());
    REQUIRE(pipeline.compiled.succeeded());
    REQUIRE(pipeline.compiled.chunk->mainFunction.nestedFunctions.size() == 1);
    REQUIRE(hasOpcode(pipeline.compiled.chunk->mainFunction.nestedFunctions.front(), Opcode::Close));
}

TEST_CASE("Global access uses the selected Lua environment model", "[compiler][bytecode][versions]")
{
    PipelineResult lua51 = compileSource(
        "return print('legacy')", lunara::runtime::LuaVersion::Lua51);
    REQUIRE(lua51.compiled.succeeded());
    REQUIRE(hasOpcode(lua51.compiled.chunk->mainFunction, Opcode::GetGlobal));

    PipelineResult lua52 = compileSource(
        "return print('environment')", lunara::runtime::LuaVersion::Lua52);
    REQUIRE(lua52.compiled.succeeded());
    REQUIRE(hasOpcode(lua52.compiled.chunk->mainFunction, Opcode::GetField));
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
    REQUIRE(hasOpcode(pipeline.compiled.chunk->mainFunction, Opcode::SetField));
}


TEST_CASE("Multi-result calls fill fixed local and assignment targets", "[compiler][bytecode][multireturn]")
{
    PipelineResult pipeline = compileSource(
        "local function pair() return 7, 8 end; "
        "local first, second = pair(); first, second = pair(); "
        "return first, second",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.parsed.succeeded());
    REQUIRE(pipeline.semantic.succeeded());
    REQUIRE(pipeline.compiled.succeeded());

    const FunctionPrototype& function = pipeline.compiled.chunk->mainFunction;
    REQUIRE(std::count_if(function.instructions.begin(), function.instructions.end(),
        [](const Instruction& instruction)
        {
            return instruction.opcode == Opcode::Call
                && hasImmediate(instruction.c, 2);
        }) >= 2);
}

TEST_CASE("Generic for initializer expands a final multi-result call", "[compiler][bytecode][loops][multireturn]")
{
    PipelineResult pipeline = compileSource(
        "for key, value in iteratorValues() do print(key, value) end",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.parsed.succeeded());
    REQUIRE(pipeline.semantic.succeeded());
    REQUIRE(pipeline.compiled.succeeded());

    const FunctionPrototype& function = pipeline.compiled.chunk->mainFunction;
    REQUIRE(std::any_of(function.instructions.begin(), function.instructions.end(),
        [](const Instruction& instruction)
        {
            return instruction.opcode == Opcode::Call
                && hasImmediate(instruction.c, 4);
        }));
}

TEST_CASE("Breaking from a Lua 5.4 generic for closes its closing value", "[compiler][bytecode][loops][close]")
{
    PipelineResult pipeline = compileSource(
        "for value in iterator, state, initial, closing do break end",
        lunara::runtime::LuaVersion::Lua54);

    REQUIRE(pipeline.parsed.succeeded());
    REQUIRE(pipeline.semantic.succeeded());
    REQUIRE(pipeline.compiled.succeeded());

    const FunctionPrototype& function = pipeline.compiled.chunk->mainFunction;
    REQUIRE(hasOpcode(function, Opcode::ToBeClosed));
    REQUIRE(hasOpcode(function, Opcode::Close));
}

TEST_CASE("Numeric loop captures are represented by per-iteration loop operations", "[compiler][bytecode][closures]")
{
    PipelineResult pipeline = compileSource(
        "local function collect() local functions = {}; "
        "for index = 1, 3 do functions[index] = function() return index end end; "
        "return functions end; return collect",
        lunara::runtime::LuaVersion::Lua55);

    REQUIRE(pipeline.parsed.succeeded());
    REQUIRE(pipeline.semantic.succeeded());
    REQUIRE(pipeline.compiled.succeeded());
    REQUIRE(pipeline.compiled.chunk->mainFunction.nestedFunctions.size() == 1);

    const FunctionPrototype& collect = pipeline.compiled.chunk->mainFunction.nestedFunctions.front();
    REQUIRE(hasOpcode(collect, Opcode::NumericForLoop));
    REQUIRE(hasOpcode(collect, Opcode::Closure));
    REQUIRE(hasOpcode(collect, Opcode::Close));
}

TEST_CASE("Returning from a scope closes its to-be-closed local", "[compiler][bytecode][close]")
{
    PipelineResult pipeline = compileSource(
        "local function run(resource) local guard <close> = resource; return 42 end; return run",
        lunara::runtime::LuaVersion::Lua54);

    REQUIRE(pipeline.parsed.succeeded());
    REQUIRE(pipeline.semantic.succeeded());
    REQUIRE(pipeline.compiled.succeeded());
    REQUIRE(pipeline.compiled.chunk->mainFunction.nestedFunctions.size() == 1);

    const FunctionPrototype& run = pipeline.compiled.chunk->mainFunction.nestedFunctions.front();
    const auto close = std::find_if(run.instructions.begin(), run.instructions.end(),
        [](const Instruction& instruction)
        {
            return instruction.opcode == Opcode::Close;
        });
    const auto ret = std::find_if(run.instructions.begin(), run.instructions.end(),
        [](const Instruction& instruction)
        {
            return instruction.opcode == Opcode::Return;
        });
    REQUIRE(close != run.instructions.end());
    REQUIRE(ret != run.instructions.end());
    REQUIRE(close < ret);
}

TEST_CASE("Bytecode verifier rejects close operations before Lua 5.4", "[compiler][bytecode][verifier][versions]")
{
    BytecodeChunk chunk;
    chunk.languageVersion = lunara::runtime::LuaVersion::Lua53;
    chunk.mainFunction.languageVersion = chunk.languageVersion;
    chunk.mainFunction.maxRegisterCount = 1;

    Instruction close;
    close.opcode = Opcode::ToBeClosed;
    close.a = Operand::reg(0);
    chunk.mainFunction.instructions.push_back(close);

    const std::vector<BytecodeDiagnostic> diagnostics = BytecodeVerifier::verify(chunk);
    REQUIRE(std::any_of(diagnostics.begin(), diagnostics.end(),
        [](const BytecodeDiagnostic& diagnostic)
        {
            return diagnostic.error == BytecodeError::InvalidOperandValue;
        }));
}

TEST_CASE("Bytecode verifier checks numeric loop control windows", "[compiler][bytecode][verifier][loops]")
{
    BytecodeChunk chunk;
    chunk.mainFunction.languageVersion = lunara::runtime::LuaVersion::Lua55;
    chunk.mainFunction.maxRegisterCount = 3;

    Instruction prepare;
    prepare.opcode = Opcode::NumericForPrepare;
    prepare.a = Operand::reg(0);
    prepare.b = Operand::reg(1);
    chunk.mainFunction.instructions.push_back(prepare);

    const std::vector<BytecodeDiagnostic> diagnostics = BytecodeVerifier::verify(chunk);
    REQUIRE(std::any_of(diagnostics.begin(), diagnostics.end(),
        [](const BytecodeDiagnostic& diagnostic)
        {
            return diagnostic.error == BytecodeError::InvalidRegister;
        }));
}

TEST_CASE("Bytecode verifier rejects invalid open-range counts", "[compiler][bytecode][verifier]")
{
    BytecodeChunk chunk;
    chunk.mainFunction.maxRegisterCount = 2;
    Instruction invalid;
    invalid.opcode = Opcode::MoveRange;
    invalid.a = Operand::reg(0);
    invalid.b = Operand::reg(1);
    invalid.c = Operand::immediate(-2);
    chunk.mainFunction.instructions.push_back(invalid);

    const std::vector<BytecodeDiagnostic> diagnostics = BytecodeVerifier::verify(chunk);
    REQUIRE_FALSE(diagnostics.empty());
    REQUIRE(std::any_of(diagnostics.begin(), diagnostics.end(),
        [](const BytecodeDiagnostic& diagnostic)
        {
            return diagnostic.error == BytecodeError::InvalidOperandValue;
        }));
}
