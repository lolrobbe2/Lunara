#include <catch2/catch_test_macros.hpp>

#include <compiler/bytecode.hpp>
#include <runtime/metamethods.hpp>
#include <runtime/value.hpp>
#include <vm/interpreter.hpp>

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

using lunara::compiler::BytecodeChunk;
using lunara::compiler::FunctionPrototype;
using lunara::compiler::Instruction;
using lunara::compiler::Opcode;
using lunara::compiler::Operand;
using lunara::runtime::LuaVersion;
using lunara::runtime::MetamethodDispatcher;
using lunara::runtime::NativeCallback;
using lunara::runtime::NativeFunction;
using lunara::runtime::Table;
using lunara::runtime::TablePtr;
using lunara::runtime::Value;
using lunara::vm::BytecodeInterpreter;

namespace
{
    [[nodiscard]] Value makeNative(std::string name, NativeCallback callback)
    {
        auto native = std::make_shared<NativeFunction>();
        native->name = std::move(name);
        native->callback = std::move(callback);
        return Value(std::move(native));
    }

    [[nodiscard]] MetamethodDispatcher::Invoker directInvoker()
    {
        return [](const Value& callable, const std::vector<Value>& arguments)
        {
            const auto native = callable.asNativeFunction();
            REQUIRE(native != nullptr);
            return native->callback(arguments);
        };
    }

    [[nodiscard]] double numberValue(const Value& value)
    {
        if (const std::int64_t* integer = std::get_if<std::int64_t>(&value.storage()))
        {
            return static_cast<double>(*integer);
        }
        return std::get<double>(value.storage());
    }

    [[nodiscard]] Instruction instruction(
        Opcode opcode,
        Operand a = {},
        Operand b = {},
        Operand c = {})
    {
        Instruction result;
        result.opcode = opcode;
        result.a = std::move(a);
        result.b = std::move(b);
        result.c = std::move(c);
        return result;
    }

    [[nodiscard]] BytecodeChunk chunk(FunctionPrototype function, LuaVersion version)
    {
        function.languageVersion = version;
        BytecodeChunk result;
        result.languageVersion = version;
        result.mainFunction = std::move(function);
        return result;
    }
}

TEST_CASE("__index follows a table-valued fallback chain", "[runtime][metamethods][index]")
{
    auto object = std::make_shared<Table>();
    auto metatable = std::make_shared<Table>();
    auto prototype = std::make_shared<Table>();
    REQUIRE(prototype->rawSet(Value(std::string("answer")), Value(std::int64_t{ 42 })));
    REQUIRE(metatable->rawSet(Value(std::string("__index")), Value(prototype)));
    object->metatable = metatable;

    const MetamethodDispatcher dispatcher(LuaVersion::Lua55);
    const Value result = dispatcher.get(Value(object), Value(std::string("answer")), directInvoker());

    REQUIRE(std::get<std::int64_t>(result.storage()) == 42);
}

TEST_CASE("__index invokes a function-valued handler", "[runtime][metamethods][index]")
{
    auto object = std::make_shared<Table>();
    auto metatable = std::make_shared<Table>();
    REQUIRE(metatable->rawSet(Value(std::string("__index")), makeNative("index",
        [](std::span<const Value> arguments)
        {
            REQUIRE(arguments.size() == 2);
            REQUIRE(arguments[0].isTable());
            return std::vector<Value>{ Value(std::string("generated")) };
        })));
    object->metatable = metatable;

    const MetamethodDispatcher dispatcher(LuaVersion::Lua55);
    const Value result = dispatcher.get(Value(object), Value(std::string("missing")), directInvoker());

    REQUIRE(std::get<std::string>(result.storage()) == "generated");
}

TEST_CASE("__newindex handles absent fields but existing fields remain raw", "[runtime][metamethods][newindex]")
{
    auto object = std::make_shared<Table>();
    auto metatable = std::make_shared<Table>();
    std::size_t handlerCalls = 0;
    REQUIRE(object->rawSet(Value(std::string("existing")), Value(std::int64_t{ 1 })));
    REQUIRE(metatable->rawSet(Value(std::string("__newindex")), makeNative("newindex",
        [&handlerCalls](std::span<const Value> arguments)
        {
            ++handlerCalls;
            REQUIRE(arguments.size() == 3);
            return std::vector<Value>{};
        })));
    object->metatable = metatable;

    const MetamethodDispatcher dispatcher(LuaVersion::Lua55);
    const auto invoker = directInvoker();
    dispatcher.set(Value(object), Value(std::string("existing")), Value(std::int64_t{ 2 }), invoker);
    dispatcher.set(Value(object), Value(std::string("missing")), Value(std::int64_t{ 3 }), invoker);

    REQUIRE(handlerCalls == 1);
    REQUIRE(std::get<std::int64_t>(object->rawGet(Value(std::string("existing"))).storage()) == 2);
    REQUIRE(object->rawGet(Value(std::string("missing"))).isNil());
}

TEST_CASE("Binary metamethod lookup checks the left operand first", "[runtime][metamethods][arithmetic]")
{
    auto left = std::make_shared<Table>();
    auto right = std::make_shared<Table>();
    auto leftMetatable = std::make_shared<Table>();
    auto rightMetatable = std::make_shared<Table>();
    REQUIRE(leftMetatable->rawSet(Value(std::string("__add")), makeNative("left-add",
        [](std::span<const Value>) { return std::vector<Value>{ Value(std::int64_t{ 11 }) }; })));
    REQUIRE(rightMetatable->rawSet(Value(std::string("__add")), makeNative("right-add",
        [](std::span<const Value>) { return std::vector<Value>{ Value(std::int64_t{ 22 }) }; })));
    left->metatable = leftMetatable;
    right->metatable = rightMetatable;

    const MetamethodDispatcher dispatcher(LuaVersion::Lua55);
    const std::optional<Value> result = dispatcher.tryBinary("add", Value(left), Value(right), directInvoker());

    REQUIRE(result.has_value());
    REQUIRE(std::get<std::int64_t>(result->storage()) == 11);
}

TEST_CASE("Equality metamethod requires the same handler for both tables", "[runtime][metamethods][comparison]")
{
    auto left = std::make_shared<Table>();
    auto right = std::make_shared<Table>();
    auto leftMetatable = std::make_shared<Table>();
    auto rightMetatable = std::make_shared<Table>();
    const Value equality = makeNative("equal",
        [](std::span<const Value>) { return std::vector<Value>{ Value(true) }; });
    REQUIRE(leftMetatable->rawSet(Value(std::string("__eq")), equality));
    REQUIRE(rightMetatable->rawSet(Value(std::string("__eq")), equality));
    left->metatable = leftMetatable;
    right->metatable = rightMetatable;

    const MetamethodDispatcher dispatcher(LuaVersion::Lua55);
    const std::optional<bool> result = dispatcher.tryEqual(Value(left), Value(right), directInvoker());

    REQUIRE(result.has_value());
    REQUIRE(*result);
}

TEST_CASE("Less-or-equal falls back to reversed less-than", "[runtime][metamethods][comparison]")
{
    auto left = std::make_shared<Table>();
    auto right = std::make_shared<Table>();
    auto metatable = std::make_shared<Table>();
    REQUIRE(metatable->rawSet(Value(std::string("__lt")), makeNative("less-than",
        [](std::span<const Value> arguments)
        {
            REQUIRE(arguments.size() == 2);
            return std::vector<Value>{ Value(false) };
        })));
    left->metatable = metatable;
    right->metatable = metatable;

    const MetamethodDispatcher dispatcher(LuaVersion::Lua55);
    const std::optional<bool> result = dispatcher.tryLessEqual(Value(left), Value(right), directInvoker());

    REQUIRE(result.has_value());
    REQUIRE(*result);
}

TEST_CASE("Table __len is enabled from Lua 5.2", "[runtime][metamethods][length]")
{
    auto table = std::make_shared<Table>();
    auto metatable = std::make_shared<Table>();
    REQUIRE(metatable->rawSet(Value(std::string("__len")), makeNative("length",
        [](std::span<const Value> arguments)
        {
            REQUIRE(arguments.size() == 2);
            return std::vector<Value>{ Value(std::int64_t{ 99 }) };
        })));
    table->metatable = metatable;

    const MetamethodDispatcher lua51(LuaVersion::Lua51);
    const MetamethodDispatcher lua52(LuaVersion::Lua52);
    REQUIRE_FALSE(lua51.tryLength(Value(table), directInvoker()).has_value());

    const std::optional<Value> result = lua52.tryLength(Value(table), directInvoker());
    REQUIRE(result.has_value());
    REQUIRE(std::get<std::int64_t>(result->storage()) == 99);
}

TEST_CASE("Interpreter uses __index during bytecode table lookup", "[vm][metamethods][integration]")
{
    auto object = std::make_shared<Table>();
    auto metatable = std::make_shared<Table>();
    REQUIRE(metatable->rawSet(Value(std::string("__index")), makeNative("index",
        [](std::span<const Value> arguments)
        {
            REQUIRE(arguments.size() == 2);
            return std::vector<Value>{ Value(std::int64_t{ 123 }) };
        })));
    object->metatable = metatable;

    FunctionPrototype function;
    function.maxRegisterCount = 3;
    function.constants = {
        lunara::compiler::StringConstant{ "object" },
        lunara::compiler::StringConstant{ "missing" }
    };
    function.instructions = {
        instruction(Opcode::GetGlobal, Operand::reg(0), Operand::constant(0)),
        instruction(Opcode::LoadConstant, Operand::reg(1), Operand::constant(1)),
        instruction(Opcode::GetTable, Operand::reg(2), Operand::reg(0), Operand::reg(1)),
        instruction(Opcode::Return, Operand::reg(2), Operand::immediate(1))
    };

    BytecodeInterpreter interpreter;
    REQUIRE(interpreter.setGlobal("object", Value(object)));
    const auto execution = interpreter.execute(chunk(std::move(function), LuaVersion::Lua51));

    REQUIRE(execution.succeeded());
    REQUIRE(execution.values.size() == 1);
    REQUIRE(std::get<std::int64_t>(execution.values[0].storage()) == 123);
}

TEST_CASE("Interpreter resolves callable tables through __call", "[vm][metamethods][call]")
{
    auto callable = std::make_shared<Table>();
    auto metatable = std::make_shared<Table>();
    REQUIRE(metatable->rawSet(Value(std::string("__call")), makeNative("call",
        [](std::span<const Value> arguments)
        {
            REQUIRE(arguments.size() == 2);
            REQUIRE(arguments[0].isTable());
            const double argument = numberValue(arguments[1]);
            return std::vector<Value>{ Value(argument + 10.0) };
        })));
    callable->metatable = metatable;

    FunctionPrototype function;
    function.maxRegisterCount = 3;
    function.constants = {
        lunara::compiler::StringConstant{ "callable" },
        lunara::compiler::NumberConstant{ "5" }
    };
    function.instructions = {
        instruction(Opcode::GetGlobal, Operand::reg(0), Operand::constant(0)),
        instruction(Opcode::LoadConstant, Operand::reg(1), Operand::constant(1)),
        instruction(Opcode::Move, Operand::reg(2), Operand::reg(1)),
        instruction(Opcode::Call, Operand::reg(0), Operand::immediate(1), Operand::immediate(1)),
        instruction(Opcode::Return, Operand::reg(0), Operand::immediate(1))
    };

    BytecodeInterpreter interpreter;
    REQUIRE(interpreter.setGlobal("callable", Value(callable)));
    const auto execution = interpreter.execute(chunk(std::move(function), LuaVersion::Lua51));

    REQUIRE(execution.succeeded());
    REQUIRE(numberValue(execution.values.at(0)) == 15.0);
}


TEST_CASE("C-string Value construction produces a string", "[runtime][value]")
{
    const Value value("literal string");

    REQUIRE(value.isString());
    REQUIRE(std::get<std::string>(value.storage()) == "literal string");
}

TEST_CASE("Equality metamethod requires the same handler in Lua 5.5", "[runtime][metamethods][comparison]")
{
    auto left = std::make_shared<Table>();
    auto right = std::make_shared<Table>();
    auto leftMetatable = std::make_shared<Table>();
    auto rightMetatable = std::make_shared<Table>();
    REQUIRE(leftMetatable->rawSet(Value("__eq"), makeNative("left-equal",
        [](std::span<const Value>) { return std::vector<Value>{ Value(true) }; })));
    REQUIRE(rightMetatable->rawSet(Value("__eq"), makeNative("right-equal",
        [](std::span<const Value>) { return std::vector<Value>{ Value(true) }; })));
    left->metatable = leftMetatable;
    right->metatable = rightMetatable;

    const MetamethodDispatcher dispatcher(LuaVersion::Lua55);
    const std::optional<bool> result = dispatcher.tryEqual(Value(left), Value(right), directInvoker());

    REQUIRE_FALSE(result.has_value());
}

TEST_CASE("Interpreter uses __newindex for bytecode table assignment", "[vm][metamethods][integration]")
{
    auto object = std::make_shared<Table>();
    auto metatable = std::make_shared<Table>();
    REQUIRE(metatable->rawSet(Value("__newindex"), makeNative("newindex",
        [](std::span<const Value> arguments)
        {
            REQUIRE(arguments.size() == 3);
            const TablePtr target = arguments[0].asTable();
            REQUIRE(target != nullptr);
            REQUIRE(target->rawSet(arguments[1], arguments[2]));
            return std::vector<Value>{};
        })));
    object->metatable = metatable;

    FunctionPrototype function;
    function.maxRegisterCount = 4;
    function.constants = {
        lunara::compiler::StringConstant{ "object" },
        lunara::compiler::StringConstant{ "answer" },
        lunara::compiler::NumberConstant{ "42" }
    };
    function.instructions = {
        instruction(Opcode::GetField, Operand::reg(1), Operand::reg(0), Operand::constant(0)),
        instruction(Opcode::LoadConstant, Operand::reg(2), Operand::constant(1)),
        instruction(Opcode::LoadConstant, Operand::reg(3), Operand::constant(2)),
        instruction(Opcode::SetTable, Operand::reg(1), Operand::reg(2), Operand::reg(3)),
        instruction(Opcode::GetTable, Operand::reg(2), Operand::reg(1), Operand::reg(2)),
        instruction(Opcode::Return, Operand::reg(2), Operand::immediate(1))
    };

    BytecodeInterpreter interpreter;
    REQUIRE(interpreter.setGlobal("object", Value(object)));
    const auto execution = interpreter.execute(chunk(std::move(function), LuaVersion::Lua55));

    if (!execution.succeeded())
    {
        throw std::runtime_error(execution.error->message);
    }
    REQUIRE(execution.values.size() == 1);
    REQUIRE(numberValue(execution.values.front()) == 42.0);
}

TEST_CASE("Interpreter uses __add for non-numeric operands", "[vm][metamethods][integration]")
{
    auto object = std::make_shared<Table>();
    auto metatable = std::make_shared<Table>();
    REQUIRE(metatable->rawSet(Value("__add"), makeNative("add",
        [](std::span<const Value> arguments)
        {
            REQUIRE(arguments.size() == 2);
            REQUIRE(arguments[0].isTable());
            REQUIRE(numberValue(arguments[1]) == 5.0);
            return std::vector<Value>{ Value(std::int64_t{ 47 }) };
        })));
    object->metatable = metatable;

    FunctionPrototype function;
    function.maxRegisterCount = 4;
    function.constants = {
        lunara::compiler::StringConstant{ "object" },
        lunara::compiler::NumberConstant{ "5" }
    };
    function.instructions = {
        instruction(Opcode::GetField, Operand::reg(1), Operand::reg(0), Operand::constant(0)),
        instruction(Opcode::LoadConstant, Operand::reg(2), Operand::constant(1)),
        instruction(Opcode::Add, Operand::reg(3), Operand::reg(1), Operand::reg(2)),
        instruction(Opcode::Return, Operand::reg(3), Operand::immediate(1))
    };

    BytecodeInterpreter interpreter;
    REQUIRE(interpreter.setGlobal("object", Value(object)));
    const auto execution = interpreter.execute(chunk(std::move(function), LuaVersion::Lua55));

    if (!execution.succeeded())
    {
        throw std::runtime_error(execution.error->message);
    }
    REQUIRE(std::get<std::int64_t>(execution.values.front().storage()) == 47);
}

TEST_CASE("To-be-closed values accept callable-table __close handlers", "[vm][metamethods][close]")
{
    std::size_t closeCalls = 0;
    auto closeCallable = std::make_shared<Table>();
    auto callableMetatable = std::make_shared<Table>();
    REQUIRE(callableMetatable->rawSet(Value("__call"), makeNative("callable-close",
        [&closeCalls](std::span<const Value> arguments)
        {
            ++closeCalls;
            REQUIRE(arguments.size() == 3);
            REQUIRE(arguments[0].isTable());
            REQUIRE(arguments[1].isTable());
            REQUIRE(arguments[2].isNil());
            return std::vector<Value>{};
        })));
    closeCallable->metatable = callableMetatable;

    auto object = std::make_shared<Table>();
    auto objectMetatable = std::make_shared<Table>();
    REQUIRE(objectMetatable->rawSet(Value("__close"), Value(closeCallable)));
    object->metatable = objectMetatable;

    FunctionPrototype function;
    function.maxRegisterCount = 2;
    function.constants = { lunara::compiler::StringConstant{ "object" } };
    function.instructions = {
        instruction(Opcode::GetField, Operand::reg(1), Operand::reg(0), Operand::constant(0)),
        instruction(Opcode::ToBeClosed, Operand::reg(1)),
        instruction(Opcode::Return, Operand::reg(1), Operand::immediate(0))
    };

    BytecodeInterpreter interpreter;
    REQUIRE(interpreter.setGlobal("object", Value(object)));
    const auto execution = interpreter.execute(chunk(std::move(function), LuaVersion::Lua55));

    if (!execution.succeeded())
    {
        throw std::runtime_error(execution.error->message);
    }
    REQUIRE(closeCalls == 1);
}


TEST_CASE("Ordered comparison handler selection changes in Lua 5.2", "[runtime][metamethods][comparison]")
{
    auto left = std::make_shared<Table>();
    auto right = std::make_shared<Table>();
    auto rightMetatable = std::make_shared<Table>();
    REQUIRE(rightMetatable->rawSet(Value("__lt"), makeNative("right-less-than",
        [](std::span<const Value>) { return std::vector<Value>{ Value(true) }; })));
    right->metatable = rightMetatable;

    const auto invoker = directInvoker();
    const MetamethodDispatcher lua51(LuaVersion::Lua51);
    const MetamethodDispatcher lua52(LuaVersion::Lua52);

    REQUIRE_FALSE(lua51.tryLess(Value(left), Value(right), invoker).has_value());
    const std::optional<bool> lua52Result = lua52.tryLess(Value(left), Value(right), invoker);
    REQUIRE(lua52Result.has_value());
    REQUIRE(*lua52Result);
}
