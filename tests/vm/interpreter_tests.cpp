#include <catch2/catch_test_macros.hpp>

#include <compiler/bytecode.hpp>
#include <runtime/value.hpp>
#include <vm/interpreter.hpp>

#include <cstdint>
#include <memory>
#include <limits>
#include <string>
#include <vector>

using lunara::compiler::BytecodeChunk;
using lunara::compiler::Constant;
using lunara::compiler::FunctionPrototype;
using lunara::compiler::Instruction;
using lunara::compiler::Opcode;
using lunara::compiler::Operand;
using lunara::runtime::LuaVersion;
using lunara::runtime::Value;
using lunara::vm::BytecodeInterpreter;
using lunara::vm::InterpreterOptions;

namespace
{
    Instruction makeInstruction(Opcode opcode, Operand a = {}, Operand b = {}, Operand c = {})
    {
        Instruction instruction;
        instruction.opcode = opcode;
        instruction.a = std::move(a);
        instruction.b = std::move(b);
        instruction.c = std::move(c);
        return instruction;
    }

    BytecodeChunk makeChunk(FunctionPrototype function,
        LuaVersion version = LuaVersion::Lua55)
    {
        function.languageVersion = version;
        BytecodeChunk chunk;
        chunk.languageVersion = version;
        chunk.mainFunction = std::move(function);
        return chunk;
    }

    bool isInteger(const Value& value, std::int64_t expected)
    {
        const std::int64_t* integer = std::get_if<std::int64_t>(&value.storage());
        return integer != nullptr && *integer == expected;
    }

    bool isFloat(const Value& value, double expected)
    {
        const double* number = std::get_if<double>(&value.storage());
        return number != nullptr && *number == expected;
    }
}

TEST_CASE("Interpreter executes integer arithmetic using Lua 5.3 number semantics", "[vm][arithmetic]")
{
    FunctionPrototype function;
    function.debugName = "integer-add";
    function.maxRegisterCount = 3;
    function.constants = { lunara::compiler::NumberConstant{ "40" },
        lunara::compiler::NumberConstant{ "2" } };
    function.instructions = {
        makeInstruction(Opcode::LoadConstant, Operand::reg(0), Operand::constant(0)),
        makeInstruction(Opcode::LoadConstant, Operand::reg(1), Operand::constant(1)),
        makeInstruction(Opcode::Add, Operand::reg(2), Operand::reg(0), Operand::reg(1)),
        makeInstruction(Opcode::Return, Operand::reg(2), Operand::immediate(1))
    };

    BytecodeInterpreter interpreter;
    const auto result = interpreter.execute(makeChunk(std::move(function), LuaVersion::Lua53));

    REQUIRE(result.succeeded());
    REQUIRE(result.values.size() == 1);
    REQUIRE(isInteger(result.values[0], 42));
}

TEST_CASE("Interpreter retains floating point numbers for Lua 5.1", "[vm][arithmetic]")
{
    FunctionPrototype function;
    function.maxRegisterCount = 1;
    function.constants = { lunara::compiler::NumberConstant{ "3" } };
    function.instructions = {
        makeInstruction(Opcode::LoadConstant, Operand::reg(0), Operand::constant(0)),
        makeInstruction(Opcode::Return, Operand::reg(0), Operand::immediate(1))
    };

    BytecodeInterpreter interpreter;
    const auto result = interpreter.execute(makeChunk(std::move(function), LuaVersion::Lua51));

    REQUIRE(result.succeeded());
    REQUIRE(isFloat(result.values.at(0), 3.0));
}

TEST_CASE("Interpreter follows conditional jumps and Lua truthiness", "[vm][control-flow]")
{
    FunctionPrototype function;
    function.maxRegisterCount = 2;
    function.constants = { lunara::compiler::NumberConstant{ "99" },
        lunara::compiler::NumberConstant{ "42" } };
    function.instructions = {
        makeInstruction(Opcode::LoadBoolean, Operand::reg(0), Operand::immediate(0)),
        makeInstruction(Opcode::JumpIfFalse, Operand::reg(0), Operand::jumpOffset(1)),
        makeInstruction(Opcode::LoadConstant, Operand::reg(1), Operand::constant(0)),
        makeInstruction(Opcode::LoadConstant, Operand::reg(1), Operand::constant(1)),
        makeInstruction(Opcode::Return, Operand::reg(1), Operand::immediate(1))
    };

    BytecodeInterpreter interpreter;
    const auto result = interpreter.execute(makeChunk(std::move(function)));

    REQUIRE(result.succeeded());
    REQUIRE(isInteger(result.values.at(0), 42));
}

TEST_CASE("Interpreter supports persistent global variables", "[vm][globals]")
{
    FunctionPrototype function;
    function.maxRegisterCount = 2;
    function.constants = { lunara::compiler::StringConstant{ "answer" },
        lunara::compiler::NumberConstant{ "42" } };
    function.instructions = {
        makeInstruction(Opcode::LoadConstant, Operand::reg(0), Operand::constant(1)),
        makeInstruction(Opcode::SetGlobal, Operand::constant(0), Operand::reg(0)),
        makeInstruction(Opcode::GetGlobal, Operand::reg(1), Operand::constant(0)),
        makeInstruction(Opcode::Return, Operand::reg(1), Operand::immediate(1))
    };

    BytecodeInterpreter interpreter;
    const auto result = interpreter.execute(makeChunk(std::move(function), LuaVersion::Lua51));

    REQUIRE(result.succeeded());
    REQUIRE(isFloat(result.values.at(0), 42.0));
    REQUIRE(isFloat(interpreter.getGlobal("answer"), 42.0));
}

TEST_CASE("Interpreter supports raw table reads and writes", "[vm][tables]")
{
    FunctionPrototype function;
    function.maxRegisterCount = 4;
    function.constants = { lunara::compiler::StringConstant{ "value" },
        lunara::compiler::NumberConstant{ "17" } };
    function.instructions = {
        makeInstruction(Opcode::NewTable, Operand::reg(0), Operand::immediate(0), Operand::immediate(0)),
        makeInstruction(Opcode::LoadConstant, Operand::reg(1), Operand::constant(0)),
        makeInstruction(Opcode::LoadConstant, Operand::reg(2), Operand::constant(1)),
        makeInstruction(Opcode::SetTable, Operand::reg(0), Operand::reg(1), Operand::reg(2)),
        makeInstruction(Opcode::GetTable, Operand::reg(3), Operand::reg(0), Operand::reg(1)),
        makeInstruction(Opcode::Return, Operand::reg(3), Operand::immediate(1))
    };

    BytecodeInterpreter interpreter;
    const auto result = interpreter.execute(makeChunk(std::move(function)));

    REQUIRE(result.succeeded());
    REQUIRE(isInteger(result.values.at(0), 17));
}

TEST_CASE("Interpreter invokes registered native functions through _ENV", "[vm][calls]")
{
    FunctionPrototype function;
    function.maxRegisterCount = 4;
    function.constants = { lunara::compiler::StringConstant{ "sum" },
        lunara::compiler::NumberConstant{ "5" }, lunara::compiler::NumberConstant{ "7" } };
    function.instructions = {
        makeInstruction(Opcode::GetField, Operand::reg(1), Operand::reg(0), Operand::constant(0)),
        makeInstruction(Opcode::LoadConstant, Operand::reg(2), Operand::constant(1)),
        makeInstruction(Opcode::LoadConstant, Operand::reg(3), Operand::constant(2)),
        makeInstruction(Opcode::Call, Operand::reg(1), Operand::immediate(2), Operand::immediate(1)),
        makeInstruction(Opcode::Return, Operand::reg(1), Operand::immediate(1))
    };

    BytecodeInterpreter interpreter;
    interpreter.registerNative("sum", [](std::span<const Value> arguments)
    {
        const std::int64_t left = std::get<std::int64_t>(arguments[0].storage());
        const std::int64_t right = std::get<std::int64_t>(arguments[1].storage());
        return std::vector<Value>{ Value(left + right) };
    });

    const auto result = interpreter.execute(makeChunk(std::move(function), LuaVersion::Lua53));

    REQUIRE(result.succeeded());
    REQUIRE(isInteger(result.values.at(0), 12));
}

TEST_CASE("Interpreter closes captured local registers when a function returns", "[vm][closures]")
{
    FunctionPrototype child;
    child.debugName = "read-captured";
    child.maxRegisterCount = 1;
    child.upvalues.push_back({ true, 1, "captured" });
    child.instructions = {
        makeInstruction(Opcode::GetUpvalue, Operand::reg(0), Operand::upvalue(0)),
        makeInstruction(Opcode::Return, Operand::reg(0), Operand::immediate(1))
    };

    FunctionPrototype parent;
    parent.debugName = "capture-parent";
    parent.maxRegisterCount = 3;
    parent.constants = { lunara::compiler::NumberConstant{ "73" },
        lunara::compiler::StringConstant{ "saved" } };
    parent.nestedFunctions.push_back(std::move(child));
    parent.instructions = {
        makeInstruction(Opcode::LoadConstant, Operand::reg(1), Operand::constant(0)),
        makeInstruction(Opcode::Closure, Operand::reg(2), Operand::function(0)),
        makeInstruction(Opcode::SetField, Operand::reg(0), Operand::constant(1), Operand::reg(2)),
        makeInstruction(Opcode::Return, Operand::reg(0), Operand::immediate(0))
    };

    BytecodeInterpreter interpreter;
    const auto parentResult = interpreter.execute(makeChunk(std::move(parent), LuaVersion::Lua53));
    REQUIRE(parentResult.succeeded());

    FunctionPrototype caller;
    caller.maxRegisterCount = 2;
    caller.constants = { lunara::compiler::StringConstant{ "saved" } };
    caller.instructions = {
        makeInstruction(Opcode::GetField, Operand::reg(1), Operand::reg(0), Operand::constant(0)),
        makeInstruction(Opcode::Call, Operand::reg(1), Operand::immediate(0), Operand::immediate(1)),
        makeInstruction(Opcode::Return, Operand::reg(1), Operand::immediate(1))
    };

    const auto callResult = interpreter.execute(makeChunk(std::move(caller), LuaVersion::Lua53));
    REQUIRE(callResult.succeeded());
    REQUIRE(isInteger(callResult.values.at(0), 73));
}

TEST_CASE("Interpreter exposes all variadic arguments as an open result range", "[vm][varargs]")
{
    FunctionPrototype function;
    function.parameterCount = 1;
    function.isVararg = true;
    function.maxRegisterCount = 3;
    function.instructions = {
        makeInstruction(Opcode::Vararg, Operand::reg(1), Operand::immediate(-1)),
        makeInstruction(Opcode::Return, Operand::reg(1), Operand::immediate(-1))
    };

    BytecodeInterpreter interpreter;
    const std::vector<Value> arguments{ Value(std::int64_t{ 1 }),
        Value(std::int64_t{ 2 }), Value(std::int64_t{ 3 }) };
    const auto result = interpreter.execute(makeChunk(std::move(function), LuaVersion::Lua53), arguments);

    REQUIRE(result.succeeded());
    REQUIRE(result.values.size() == 2);
    REQUIRE(isInteger(result.values[0], 2));
    REQUIRE(isInteger(result.values[1], 3));
}

TEST_CASE("Interpreter executes numeric for loop bytecode", "[vm][loops]")
{
    FunctionPrototype function;
    function.maxRegisterCount = 6;
    function.constants = { lunara::compiler::NumberConstant{ "1" },
        lunara::compiler::NumberConstant{ "3" }, lunara::compiler::NumberConstant{ "0" } };
    function.instructions = {
        makeInstruction(Opcode::LoadConstant, Operand::reg(0), Operand::constant(0)),
        makeInstruction(Opcode::LoadConstant, Operand::reg(1), Operand::constant(1)),
        makeInstruction(Opcode::LoadConstant, Operand::reg(2), Operand::constant(0)),
        makeInstruction(Opcode::LoadConstant, Operand::reg(5), Operand::constant(2)),
        makeInstruction(Opcode::NumericForPrepare, Operand::reg(0), Operand::reg(4)),
        makeInstruction(Opcode::JumpIfFalse, Operand::reg(4), Operand::jumpOffset(3)),
        makeInstruction(Opcode::Add, Operand::reg(5), Operand::reg(5), Operand::reg(3)),
        makeInstruction(Opcode::NumericForLoop, Operand::reg(0), Operand::reg(4)),
        makeInstruction(Opcode::JumpIfTrue, Operand::reg(4), Operand::jumpOffset(-3)),
        makeInstruction(Opcode::Return, Operand::reg(5), Operand::immediate(1))
    };

    BytecodeInterpreter interpreter;
    const auto result = interpreter.execute(makeChunk(std::move(function), LuaVersion::Lua53));

    REQUIRE(result.succeeded());
    REQUIRE(isInteger(result.values.at(0), 6));
}

TEST_CASE("Interpreter reports attempts to index non-tables", "[vm][errors]")
{
    FunctionPrototype function;
    function.maxRegisterCount = 2;
    function.instructions = {
        makeInstruction(Opcode::LoadNil, Operand::reg(0), Operand::immediate(1)),
        makeInstruction(Opcode::LoadBoolean, Operand::reg(1), Operand::immediate(1)),
        makeInstruction(Opcode::GetTable, Operand::reg(1), Operand::reg(0), Operand::reg(1)),
        makeInstruction(Opcode::Return, Operand::reg(1), Operand::immediate(1))
    };

    BytecodeInterpreter interpreter;
    const auto result = interpreter.execute(makeChunk(std::move(function)));

    REQUIRE_FALSE(result.succeeded());
    REQUIRE(result.error.has_value());
    REQUIRE(result.error->message.find("non-table value") != std::string::npos);
}

TEST_CASE("Interpreter enforces the configured instruction budget", "[vm][limits]")
{
    FunctionPrototype function;
    function.debugName = "infinite-loop";
    function.maxRegisterCount = 0;
    function.instructions = {
        makeInstruction(Opcode::Jump, Operand::jumpOffset(-1))
    };

    InterpreterOptions options;
    options.instructionLimit = 5;
    BytecodeInterpreter interpreter(options);
    const auto result = interpreter.execute(makeChunk(std::move(function)));

    REQUIRE_FALSE(result.succeeded());
    REQUIRE(result.error->message.find("Instruction execution limit") != std::string::npos);
}

TEST_CASE("Runtime table keys canonicalize integral floats and reject NaN", "[runtime][tables]")
{
    lunara::runtime::Table table;
    REQUIRE(table.rawSet(Value(std::int64_t{ 1 }), Value(std::string("one"))));
    REQUIRE(table.rawGet(Value(1.0)).isString());
    REQUIRE_FALSE(table.rawSet(Value(std::numeric_limits<double>::quiet_NaN()), Value(true)));
}

TEST_CASE("Interpreter executes generic for iterator calls", "[vm][loops]")
{
    FunctionPrototype function;
    function.maxRegisterCount = 8;
    function.constants = { lunara::compiler::StringConstant{ "iterator" },
        lunara::compiler::NumberConstant{ "0" } };
    function.instructions = {
        makeInstruction(Opcode::GetField, Operand::reg(1), Operand::reg(0), Operand::constant(0)),
        makeInstruction(Opcode::LoadNil, Operand::reg(2), Operand::immediate(1)),
        makeInstruction(Opcode::LoadConstant, Operand::reg(3), Operand::constant(1)),
        makeInstruction(Opcode::LoadNil, Operand::reg(4), Operand::immediate(1)),
        makeInstruction(Opcode::LoadConstant, Operand::reg(7), Operand::constant(1)),
        makeInstruction(Opcode::GenericForCall, Operand::reg(1), Operand::immediate(1)),
        makeInstruction(Opcode::GenericForLoop, Operand::reg(1), Operand::reg(6)),
        makeInstruction(Opcode::JumpIfFalse, Operand::reg(6), Operand::jumpOffset(2)),
        makeInstruction(Opcode::Add, Operand::reg(7), Operand::reg(7), Operand::reg(5)),
        makeInstruction(Opcode::Jump, Operand::jumpOffset(-5)),
        makeInstruction(Opcode::Return, Operand::reg(7), Operand::immediate(1))
    };

    BytecodeInterpreter interpreter;
    interpreter.registerNative("iterator", [](std::span<const Value> arguments)
    {
        const std::int64_t control = std::get<std::int64_t>(arguments[1].storage());
        const std::int64_t next = control + 1;
        if (next > 3)
        {
            return std::vector<Value>{ Value::nil() };
        }
        return std::vector<Value>{ Value(next) };
    });

    const auto result = interpreter.execute(makeChunk(std::move(function), LuaVersion::Lua53));

    REQUIRE(result.succeeded());
    REQUIRE(isInteger(result.values.at(0), 6));
}

TEST_CASE("Interpreter executes variadic calls with open result counts", "[vm][calls]")
{
    FunctionPrototype function;
    function.maxRegisterCount = 3;
    function.constants = { lunara::compiler::StringConstant{ "pair" } };
    function.instructions = {
        makeInstruction(Opcode::GetField, Operand::reg(1), Operand::reg(0), Operand::constant(0)),
        makeInstruction(Opcode::Call, Operand::reg(1), Operand::immediate(0), Operand::immediate(-1)),
        makeInstruction(Opcode::Return, Operand::reg(1), Operand::immediate(-1))
    };

    BytecodeInterpreter interpreter;
    interpreter.registerNative("pair", [](std::span<const Value>)
    {
        return std::vector<Value>{ Value(std::int64_t{ 8 }), Value(std::int64_t{ 9 }) };
    });

    const auto result = interpreter.execute(makeChunk(std::move(function), LuaVersion::Lua53));

    REQUIRE(result.succeeded());
    REQUIRE(result.values.size() == 2);
    REQUIRE(isInteger(result.values[0], 8));
    REQUIRE(isInteger(result.values[1], 9));
}

TEST_CASE("Interpreter performs byte-string concatenation", "[vm][strings]")
{
    FunctionPrototype function;
    function.maxRegisterCount = 3;
    function.constants = { lunara::compiler::StringConstant{ "Lua" },
        lunara::compiler::StringConstant{ "nara" } };
    function.instructions = {
        makeInstruction(Opcode::LoadConstant, Operand::reg(0), Operand::constant(0)),
        makeInstruction(Opcode::LoadConstant, Operand::reg(1), Operand::constant(1)),
        makeInstruction(Opcode::Concatenate, Operand::reg(2), Operand::reg(0), Operand::reg(1)),
        makeInstruction(Opcode::Return, Operand::reg(2), Operand::immediate(1))
    };

    BytecodeInterpreter interpreter;
    const auto result = interpreter.execute(makeChunk(std::move(function)));

    REQUIRE(result.succeeded());
    REQUIRE(std::get<std::string>(result.values.at(0).storage()) == "Luanara");
}

TEST_CASE("Interpreter performs bitwise operations only from Lua 5.3", "[vm][arithmetic]")
{
    FunctionPrototype function;
    function.maxRegisterCount = 3;
    function.constants = { lunara::compiler::NumberConstant{ "6" },
        lunara::compiler::NumberConstant{ "3" } };
    function.instructions = {
        makeInstruction(Opcode::LoadConstant, Operand::reg(0), Operand::constant(0)),
        makeInstruction(Opcode::LoadConstant, Operand::reg(1), Operand::constant(1)),
        makeInstruction(Opcode::BitwiseAnd, Operand::reg(2), Operand::reg(0), Operand::reg(1)),
        makeInstruction(Opcode::Return, Operand::reg(2), Operand::immediate(1))
    };

    BytecodeInterpreter interpreter;
    const auto result = interpreter.execute(makeChunk(std::move(function), LuaVersion::Lua53));

    REQUIRE(result.succeeded());
    REQUIRE(isInteger(result.values.at(0), 2));
}

TEST_CASE("Interpreter rejects bitwise instructions before Lua 5.3", "[vm][versions]")
{
    FunctionPrototype function;
    function.maxRegisterCount = 3;
    function.constants = { lunara::compiler::NumberConstant{ "6" },
        lunara::compiler::NumberConstant{ "3" } };
    function.instructions = {
        makeInstruction(Opcode::LoadConstant, Operand::reg(0), Operand::constant(0)),
        makeInstruction(Opcode::LoadConstant, Operand::reg(1), Operand::constant(1)),
        makeInstruction(Opcode::BitwiseAnd, Operand::reg(2), Operand::reg(0), Operand::reg(1)),
        makeInstruction(Opcode::Return, Operand::reg(2), Operand::immediate(1))
    };

    BytecodeInterpreter interpreter;
    const auto result = interpreter.execute(makeChunk(std::move(function), LuaVersion::Lua52));

    REQUIRE_FALSE(result.succeeded());
    REQUIRE(result.error->message.find("unavailable") != std::string::npos);
}

TEST_CASE("Interpreter invokes to-be-closed values on scope exit", "[vm][closing]")
{
    FunctionPrototype function;
    function.maxRegisterCount = 2;
    function.instructions = {
        makeInstruction(Opcode::GetField, Operand::reg(1), Operand::reg(0), Operand::constant(0)),
        makeInstruction(Opcode::Call, Operand::reg(1), Operand::immediate(0), Operand::immediate(1)),
        makeInstruction(Opcode::ToBeClosed, Operand::reg(1)),
        makeInstruction(Opcode::Close, Operand::reg(1)),
        makeInstruction(Opcode::Return, Operand::reg(1), Operand::immediate(0))
    };
    function.constants = { lunara::compiler::StringConstant{ "makeResource" } };

    bool closed = false;
    BytecodeInterpreter interpreter;
    interpreter.registerNative("makeResource", [&closed](std::span<const Value>)
    {
        auto resource = std::make_shared<lunara::runtime::Table>();
        resource->metatable = std::make_shared<lunara::runtime::Table>();
        auto closeFunction = std::make_shared<lunara::runtime::NativeFunction>();
        closeFunction->name = "resource-close";
        closeFunction->callback = [&closed](std::span<const Value> arguments)
        {
            closed = arguments.size() == 2;
            return std::vector<Value>{};
        };
        (void)resource->metatable->rawSet(Value(std::string("__close")), Value(closeFunction));
        return std::vector<Value>{ Value(resource) };
    });

    const auto result = interpreter.execute(makeChunk(std::move(function), LuaVersion::Lua54));

    REQUIRE(result.succeeded());
    REQUIRE(closed);
}

TEST_CASE("Interpreter handles large integer equality without float rounding", "[runtime][values]")
{
    const Value integer(std::int64_t{ 9007199254740993LL });
    const Value rounded(9007199254740992.0);
    REQUIRE_FALSE(lunara::runtime::valueEquals(integer, rounded));
}

TEST_CASE("Interpreter returns a source-located runtime error", "[vm][errors]")
{
    FunctionPrototype function;
    function.maxRegisterCount = 2;
    function.instructions = {
        makeInstruction(Opcode::LoadNil, Operand::reg(0), Operand::immediate(1)),
        makeInstruction(Opcode::LoadBoolean, Operand::reg(1), Operand::immediate(1)),
        makeInstruction(Opcode::GetTable, Operand::reg(1), Operand::reg(0), Operand::reg(1)),
        makeInstruction(Opcode::Return, Operand::reg(1), Operand::immediate(1))
    };
    function.instructions[2].location.line = 12;
    function.instructions[2].location.column = 4;

    BytecodeInterpreter interpreter;
    const auto result = interpreter.execute(makeChunk(std::move(function)));

    REQUIRE_FALSE(result.succeeded());
    REQUIRE(result.error->location.line == 12);
    REQUIRE(result.error->location.column == 4);
    REQUIRE_FALSE(result.error->callStack.empty());
}

TEST_CASE("Lua 5.2 and later chunks receive the initial environment in register zero", "[vm][environment]")
{
    FunctionPrototype function;
    function.maxRegisterCount = 2;
    function.constants = { lunara::compiler::StringConstant{ "answer" },
        lunara::compiler::NumberConstant{ "64" } };
    function.instructions = {
        makeInstruction(Opcode::LoadConstant, Operand::reg(1), Operand::constant(1)),
        makeInstruction(Opcode::SetField, Operand::reg(0), Operand::constant(0), Operand::reg(1)),
        makeInstruction(Opcode::GetField, Operand::reg(1), Operand::reg(0), Operand::constant(0)),
        makeInstruction(Opcode::Return, Operand::reg(1), Operand::immediate(1))
    };

    BytecodeInterpreter interpreter;
    const auto result = interpreter.execute(makeChunk(std::move(function), LuaVersion::Lua55));

    REQUIRE(result.succeeded());
    REQUIRE(isInteger(result.values.at(0), 64));
    REQUIRE(isInteger(interpreter.getGlobal("answer"), 64));
}

TEST_CASE("Interpreter applies Lua floor division to negative integers", "[vm][arithmetic]")
{
    FunctionPrototype function;
    function.maxRegisterCount = 3;
    function.constants = { lunara::compiler::NumberConstant{ "7" },
        lunara::compiler::NumberConstant{ "3" } };
    function.instructions = {
        makeInstruction(Opcode::LoadConstant, Operand::reg(0), Operand::constant(0)),
        makeInstruction(Opcode::Negate, Operand::reg(0), Operand::reg(0)),
        makeInstruction(Opcode::LoadConstant, Operand::reg(1), Operand::constant(1)),
        makeInstruction(Opcode::FloorDivide, Operand::reg(2), Operand::reg(0), Operand::reg(1)),
        makeInstruction(Opcode::Return, Operand::reg(2), Operand::immediate(1))
    };

    BytecodeInterpreter interpreter;
    const auto result = interpreter.execute(makeChunk(std::move(function), LuaVersion::Lua53));

    REQUIRE(result.succeeded());
    REQUIRE(isInteger(result.values.at(0), -3));
}


TEST_CASE("Runtime tables accept reference values as keys", "[runtime][tables]")
{
    auto keyTable = std::make_shared<lunara::runtime::Table>();
    lunara::runtime::Table values;
    REQUIRE(values.rawSet(Value(keyTable), Value(std::string("reference-key"))));
    const Value found = values.rawGet(Value(keyTable));
    REQUIRE(std::get<std::string>(found.storage()) == "reference-key");
}

TEST_CASE("Interpreter tail-calls native functions", "[vm][calls]")
{
    FunctionPrototype function;
    function.maxRegisterCount = 2;
    function.constants = { lunara::compiler::StringConstant{ "answer" } };
    function.instructions = {
        makeInstruction(Opcode::GetField, Operand::reg(1), Operand::reg(0), Operand::constant(0)),
        makeInstruction(Opcode::TailCall, Operand::reg(1), Operand::immediate(0))
    };

    BytecodeInterpreter interpreter;
    interpreter.registerNative("answer", [](std::span<const Value>)
    {
        return std::vector<Value>{ Value(std::int64_t{ 42 }) };
    });
    const auto result = interpreter.execute(makeChunk(std::move(function)));

    REQUIRE(result.succeeded());
    REQUIRE(isInteger(result.values.at(0), 42));
}

TEST_CASE("Interpreter writes open table constructor values with SETLIST", "[vm][tables]")
{
    FunctionPrototype function;
    function.maxRegisterCount = 4;
    function.constants = { lunara::compiler::NumberConstant{ "11" },
        lunara::compiler::NumberConstant{ "22" } };
    function.instructions = {
        makeInstruction(Opcode::NewTable, Operand::reg(0), Operand::immediate(2), Operand::immediate(0)),
        makeInstruction(Opcode::LoadConstant, Operand::reg(1), Operand::constant(0)),
        makeInstruction(Opcode::LoadConstant, Operand::reg(2), Operand::constant(1)),
        makeInstruction(Opcode::SetList, Operand::reg(0), Operand::immediate(1), Operand::reg(1)),
        makeInstruction(Opcode::Length, Operand::reg(3), Operand::reg(0)),
        makeInstruction(Opcode::Return, Operand::reg(3), Operand::immediate(1))
    };

    BytecodeInterpreter interpreter;
    const auto result = interpreter.execute(makeChunk(std::move(function), LuaVersion::Lua53));

    REQUIRE(result.succeeded());
    REQUIRE(isInteger(result.values.at(0), 2));
}

TEST_CASE("Interpreter continues closing remaining resources after a close error", "[vm][closing]")
{
    FunctionPrototype function;
    function.maxRegisterCount = 3;
    function.constants = { lunara::compiler::StringConstant{ "first" },
        lunara::compiler::StringConstant{ "second" } };
    function.instructions = {
        makeInstruction(Opcode::GetField, Operand::reg(1), Operand::reg(0), Operand::constant(0)),
        makeInstruction(Opcode::Call, Operand::reg(1), Operand::immediate(0), Operand::immediate(1)),
        makeInstruction(Opcode::ToBeClosed, Operand::reg(1)),
        makeInstruction(Opcode::GetField, Operand::reg(2), Operand::reg(0), Operand::constant(1)),
        makeInstruction(Opcode::Call, Operand::reg(2), Operand::immediate(0), Operand::immediate(1)),
        makeInstruction(Opcode::ToBeClosed, Operand::reg(2)),
        makeInstruction(Opcode::Close, Operand::reg(1)),
        makeInstruction(Opcode::Return, Operand::reg(1), Operand::immediate(0))
    };

    bool firstClosed = false;
    bool secondClosed = false;
    bool firstReceivedError = false;
    BytecodeInterpreter interpreter;
    interpreter.registerNative("first", [&firstClosed, &firstReceivedError](std::span<const Value>)
    {
        auto resource = std::make_shared<lunara::runtime::Table>();
        resource->metatable = std::make_shared<lunara::runtime::Table>();
        auto close = std::make_shared<lunara::runtime::NativeFunction>();
        close->callback = [&firstClosed, &firstReceivedError](std::span<const Value> arguments)
        {
            firstClosed = true;
            firstReceivedError = arguments.size() == 2 && !arguments[1].isNil();
            return std::vector<Value>{};
        };
        (void)resource->metatable->rawSet(Value(std::string("__close")), Value(close));
        return std::vector<Value>{ Value(resource) };
    });
    interpreter.registerNative("second", [&secondClosed](std::span<const Value>)
    {
        auto resource = std::make_shared<lunara::runtime::Table>();
        resource->metatable = std::make_shared<lunara::runtime::Table>();
        auto close = std::make_shared<lunara::runtime::NativeFunction>();
        close->callback = [&secondClosed](std::span<const Value>) -> std::vector<Value>
        {
            secondClosed = true;
            throw std::runtime_error("close failure");
        };
        (void)resource->metatable->rawSet(Value(std::string("__close")), Value(close));
        return std::vector<Value>{ Value(resource) };
    });

    const auto result = interpreter.execute(makeChunk(std::move(function), LuaVersion::Lua54));

    REQUIRE_FALSE(result.succeeded());
    REQUIRE(result.error->message == "close failure");
    REQUIRE(firstClosed);
    REQUIRE(secondClosed);
    REQUIRE(firstReceivedError);
}
