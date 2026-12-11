#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include <compiler/bytecode.hpp>
#include <vm/interpreter.hpp>

using namespace lunara;

namespace
{
    [[nodiscard]] compiler::BytecodeChunk makeBinaryChunk(
        runtime::LuaVersion version,
        compiler::Constant left,
        compiler::Constant right,
        compiler::Opcode operation)
    {
        compiler::BytecodeChunk chunk;
        chunk.languageVersion = version;
        chunk.mainFunction.debugName = "numeric-test";
        chunk.mainFunction.languageVersion = version;
        chunk.mainFunction.maxRegisterCount = 3;
        chunk.mainFunction.constants = { std::move(left), std::move(right) };
        chunk.mainFunction.instructions = {
            { compiler::Opcode::LoadConstant,
                compiler::Operand::reg(0), compiler::Operand::constant(0), {}, {} },
            { compiler::Opcode::LoadConstant,
                compiler::Operand::reg(1), compiler::Operand::constant(1), {}, {} },
            { operation,
                compiler::Operand::reg(2), compiler::Operand::reg(0), compiler::Operand::reg(1), {} },
            { compiler::Opcode::Return,
                compiler::Operand::reg(2), compiler::Operand::immediate(1), {}, {} }
        };
        return chunk;
    }

    [[nodiscard]] compiler::Constant number(std::string spelling)
    {
        return compiler::NumberConstant{ std::move(spelling) };
    }

    [[nodiscard]] compiler::Constant string(std::string bytes)
    {
        return compiler::StringConstant{ std::move(bytes) };
    }
}

TEST_CASE("VM preserves the legacy floating number model", "[vm][numeric][compatibility]")
{
    vm::BytecodeInterpreter interpreter;
    const compiler::BytecodeChunk chunk = makeBinaryChunk(
        runtime::LuaVersion::Lua51, number("2"), number("3"), compiler::Opcode::Add);

    const vm::ExecutionResult result = interpreter.execute(chunk);

    REQUIRE(result.succeeded());
    REQUIRE(result.values.size() == 1);
    REQUIRE(result.values.front().isFloat());
    REQUIRE(std::get<double>(result.values.front().storage()) == 5.0);
}

TEST_CASE("VM preserves integer and float subtypes from Lua 5.3 onward", "[vm][numeric][compatibility]")
{
    vm::BytecodeInterpreter interpreter;
    const compiler::BytecodeChunk chunk = makeBinaryChunk(
        runtime::LuaVersion::Lua53, number("2"), number("3.0"), compiler::Opcode::Add);

    const vm::ExecutionResult result = interpreter.execute(chunk);

    REQUIRE(result.succeeded());
    REQUIRE(result.values.size() == 1);
    REQUIRE(result.values.front().isFloat());
    REQUIRE(std::get<double>(result.values.front().storage()) == 5.0);
}

TEST_CASE("VM wraps integer arithmetic at the Lua integer width", "[vm][numeric][overflow]")
{
    vm::BytecodeInterpreter interpreter;
    const compiler::BytecodeChunk chunk = makeBinaryChunk(
        runtime::LuaVersion::Lua55,
        number("9223372036854775807"), number("1"), compiler::Opcode::Add);

    const vm::ExecutionResult result = interpreter.execute(chunk);

    REQUIRE(result.succeeded());
    REQUIRE(result.values.size() == 1);
    REQUIRE(result.values.front().isInteger());
    REQUIRE(std::get<std::int64_t>(result.values.front().storage())
        == std::numeric_limits<std::int64_t>::min());
}

TEST_CASE("VM applies version-specific numeric string coercion", "[vm][numeric][conversion]")
{
    vm::BytecodeInterpreter legacyInterpreter;
    const compiler::BytecodeChunk legacyChunk = makeBinaryChunk(
        runtime::LuaVersion::Lua53, string("2"), string("3"), compiler::Opcode::Add);
    const vm::ExecutionResult legacyResult = legacyInterpreter.execute(legacyChunk);

    REQUIRE(legacyResult.succeeded());
    REQUIRE(legacyResult.values.size() == 1);
    REQUIRE(legacyResult.values.front().isInteger());
    REQUIRE(std::get<std::int64_t>(legacyResult.values.front().storage()) == 5);

    vm::BytecodeInterpreter modernInterpreter;
    const compiler::BytecodeChunk modernChunk = makeBinaryChunk(
        runtime::LuaVersion::Lua54, string("2"), string("3"), compiler::Opcode::Add);
    const vm::ExecutionResult modernResult = modernInterpreter.execute(modernChunk);

    REQUIRE_FALSE(modernResult.succeeded());
    REQUIRE(modernResult.error.has_value());
}

TEST_CASE("VM rejects floor division in Lua versions before 5.3", "[vm][numeric][version]")
{
    vm::BytecodeInterpreter interpreter;
    const compiler::BytecodeChunk chunk = makeBinaryChunk(
        runtime::LuaVersion::Lua52, number("5"), number("2"), compiler::Opcode::FloorDivide);

    const vm::ExecutionResult result = interpreter.execute(chunk);

    REQUIRE_FALSE(result.succeeded());
    REQUIRE(result.error.has_value());
}

namespace
{
    [[nodiscard]] compiler::BytecodeChunk makeNumericForCounterChunk(
        runtime::LuaVersion version,
        compiler::Constant start,
        compiler::Constant limit,
        compiler::Constant step,
        bool negateStep = false)
    {
        compiler::BytecodeChunk chunk;
        chunk.languageVersion = version;
        chunk.mainFunction.debugName = "numeric-for-test";
        chunk.mainFunction.languageVersion = version;
        chunk.mainFunction.maxRegisterCount = 7;
        chunk.mainFunction.constants = {
            std::move(start), std::move(limit), std::move(step),
            compiler::NumberConstant{ "0" }, compiler::NumberConstant{ "1" }
        };
        chunk.mainFunction.instructions = {
            { compiler::Opcode::LoadConstant,
                compiler::Operand::reg(0), compiler::Operand::constant(0), {}, {} },
            { compiler::Opcode::LoadConstant,
                compiler::Operand::reg(1), compiler::Operand::constant(1), {}, {} },
            { compiler::Opcode::LoadConstant,
                compiler::Operand::reg(2), compiler::Operand::constant(2), {}, {} },
            { compiler::Opcode::LoadConstant,
                compiler::Operand::reg(5), compiler::Operand::constant(3), {}, {} },
            { compiler::Opcode::LoadConstant,
                compiler::Operand::reg(6), compiler::Operand::constant(4), {}, {} },
            { compiler::Opcode::NumericForPrepare,
                compiler::Operand::reg(0), compiler::Operand::reg(4), {}, {} },
            { compiler::Opcode::JumpIfFalse,
                compiler::Operand::reg(4), compiler::Operand::jumpOffset(3), {}, {} },
            { compiler::Opcode::Add,
                compiler::Operand::reg(5), compiler::Operand::reg(5), compiler::Operand::reg(6), {} },
            { compiler::Opcode::NumericForLoop,
                compiler::Operand::reg(0), compiler::Operand::reg(4), {}, {} },
            { compiler::Opcode::JumpIfTrue,
                compiler::Operand::reg(4), compiler::Operand::jumpOffset(-3), {}, {} },
            { compiler::Opcode::Return,
                compiler::Operand::reg(5), compiler::Operand::immediate(1), {}, {} }
        };
        if (negateStep)
        {
            chunk.mainFunction.instructions.insert(
                chunk.mainFunction.instructions.begin() + 3,
                { compiler::Opcode::Negate,
                    compiler::Operand::reg(2), compiler::Operand::reg(2), {}, {} });
        }
        return chunk;
    }
}

TEST_CASE("Lua 5.4 integer numeric-for accepts a floating limit", "[vm][numeric-for][lua-5.4]")
{
    vm::BytecodeInterpreter interpreter;
    const compiler::BytecodeChunk chunk = makeNumericForCounterChunk(
        runtime::LuaVersion::Lua54,
        number("1"), number("2.5"), number("1"));

    const vm::ExecutionResult result = interpreter.execute(chunk);

    REQUIRE(result.succeeded());
    REQUIRE(result.values.size() == 1);
    REQUIRE(std::get<std::int64_t>(result.values.front().storage()) == 2);
}

TEST_CASE("Lua 5.4 descending integer numeric-for rounds its limit upward", "[vm][numeric-for][lua-5.4]")
{
    vm::BytecodeInterpreter interpreter;
    const compiler::BytecodeChunk chunk = makeNumericForCounterChunk(
        runtime::LuaVersion::Lua54,
        number("4"), number("2.5"), number("1"), true);

    const vm::ExecutionResult result = interpreter.execute(chunk);

    REQUIRE(result.succeeded());
    REQUIRE(result.values.size() == 1);
    REQUIRE(std::get<std::int64_t>(result.values.front().storage()) == 2);
}

TEST_CASE("Legacy numeric-for controls use floating-point conversion", "[vm][numeric-for][legacy]")
{
    vm::BytecodeInterpreter interpreter;
    const compiler::BytecodeChunk chunk = makeNumericForCounterChunk(
        runtime::LuaVersion::Lua52,
        number("1"), number("2.5"), number("1"));

    const vm::ExecutionResult result = interpreter.execute(chunk);

    REQUIRE(result.succeeded());
    REQUIRE(result.values.size() == 1);
    REQUIRE(std::get<double>(result.values.front().storage()) == 2.0);
}

TEST_CASE("Numeric-for control expressions accept numeric strings", "[vm][numeric-for][conversion]")
{
    vm::BytecodeInterpreter interpreter;
    const compiler::BytecodeChunk chunk = makeNumericForCounterChunk(
        runtime::LuaVersion::Lua54,
        string("1"), string("3"), string("1"));

    const vm::ExecutionResult result = interpreter.execute(chunk);

    REQUIRE(result.succeeded());
    REQUIRE(result.values.size() == 1);
    REQUIRE(std::get<std::int64_t>(result.values.front().storage()) == 3);
}

TEST_CASE("Lua 5.3 integer numeric-for wraps its hidden control index", "[vm][numeric-for][lua-5.3]")
{
    vm::InterpreterOptions options;
    options.instructionLimit = 40;
    vm::BytecodeInterpreter interpreter(options);
    const compiler::BytecodeChunk chunk = makeNumericForCounterChunk(
        runtime::LuaVersion::Lua53,
        number("9223372036854775807"),
        number("9223372036854775807"), number("1"));

    const vm::ExecutionResult result = interpreter.execute(chunk);

    REQUIRE_FALSE(result.succeeded());
    REQUIRE(result.error.has_value());
    REQUIRE(result.error->message == "Instruction execution limit exceeded.");
}

TEST_CASE("Lua 5.4 integer numeric-for stops instead of wrapping", "[vm][numeric-for][lua-5.4]")
{
    vm::BytecodeInterpreter interpreter;
    const compiler::BytecodeChunk chunk = makeNumericForCounterChunk(
        runtime::LuaVersion::Lua54,
        number("9223372036854775807"),
        number("9223372036854775807"), number("1"));

    const vm::ExecutionResult result = interpreter.execute(chunk);

    REQUIRE(result.succeeded());
    REQUIRE(result.values.size() == 1);
    REQUIRE(std::get<std::int64_t>(result.values.front().storage()) == 1);
}

TEST_CASE("Lua 5.4 rejects a zero numeric-for step", "[vm][numeric-for][lua-5.4]")
{
    vm::BytecodeInterpreter interpreter;
    const compiler::BytecodeChunk chunk = makeNumericForCounterChunk(
        runtime::LuaVersion::Lua54,
        number("1"), number("3"), number("0"));

    const vm::ExecutionResult result = interpreter.execute(chunk);

    REQUIRE_FALSE(result.succeeded());
    REQUIRE(result.error.has_value());
    REQUIRE(result.error->message.find("step is zero") != std::string::npos);
}
