#include <catch2/catch_test_macros.hpp>

#include <runtime/value.hpp>
#include <vm/interpreter.hpp>

#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

using lunara::runtime::LuaVersion;
using lunara::runtime::Table;
using lunara::runtime::Value;
using lunara::vm::BytecodeInterpreter;

TEST_CASE("interpreter invokes table finalizers through the VM call path",
    "[vm][gc][finalizers][integration]")
{
    BytecodeInterpreter interpreter;
    std::size_t calls = 0;
    interpreter.registerNative("test-finalizer",
        [&interpreter, &calls](std::span<const Value> arguments)
        {
            ++calls;
            REQUIRE(arguments.size() == 1);
            REQUIRE(arguments.front().isTable());
            REQUIRE(interpreter.setGlobal("resurrected", arguments.front()));
            return std::vector<Value>{};
        });

    std::shared_ptr<Table> metatable = interpreter.createTable();
    REQUIRE(metatable->rawSet(Value("__gc"), interpreter.getGlobal("test-finalizer")));

    std::shared_ptr<Table> object = interpreter.createTable();
    std::weak_ptr<Table> weakObject = object;
    object->setMetatable(metatable, LuaVersion::Lua55);
    object.reset();
    metatable.reset();

    const auto stats = interpreter.collectGarbage();
    REQUIRE(stats.finalizersRun == 1);
    REQUIRE(stats.finalizerErrors == 0);
    REQUIRE(calls == 1);
    REQUIRE_FALSE(weakObject.expired());
    REQUIRE(interpreter.getGlobal("resurrected").isTable());

    REQUIRE(interpreter.setGlobal("resurrected", Value::nil()));
    (void)interpreter.collectGarbage();
    REQUIRE(weakObject.expired());
}

TEST_CASE("interpreter records finalizer errors as GC warnings",
    "[vm][gc][finalizers][errors]")
{
    BytecodeInterpreter interpreter;
    interpreter.registerNative("broken-finalizer",
        [](std::span<const Value>) -> std::vector<Value>
        {
            throw std::runtime_error("VM finalizer failed");
        });

    std::shared_ptr<Table> metatable = interpreter.createTable();
    REQUIRE(metatable->rawSet(Value("__gc"), interpreter.getGlobal("broken-finalizer")));
    std::shared_ptr<Table> object = interpreter.createTable();
    std::weak_ptr<Table> weakObject = object;
    object->setMetatable(metatable, LuaVersion::Lua55);
    object.reset();
    metatable.reset();

    const auto stats = interpreter.collectGarbage();
    REQUIRE(stats.finalizersRun == 1);
    REQUIRE(stats.finalizerErrors == 1);
    REQUIRE(stats.finalizerWarnings.size() == 1);
    REQUIRE(stats.finalizerWarnings.front().find("VM finalizer failed") != std::string::npos);
    REQUIRE_FALSE(weakObject.expired());

    (void)interpreter.collectGarbage();
    REQUIRE(weakObject.expired());
}

TEST_CASE("a finalizer cannot recursively collect the same interpreter",
    "[vm][gc][finalizers][safepoints]")
{
    BytecodeInterpreter interpreter;
    interpreter.registerNative("recursive-collector",
        [&interpreter](std::span<const Value>) -> std::vector<Value>
        {
            (void)interpreter.collectGarbage();
            return {};
        });

    std::shared_ptr<Table> metatable = interpreter.createTable();
    REQUIRE(metatable->rawSet(Value("__gc"), interpreter.getGlobal("recursive-collector")));
    std::shared_ptr<Table> object = interpreter.createTable();
    object->setMetatable(metatable, LuaVersion::Lua55);
    object.reset();
    metatable.reset();

    const auto stats = interpreter.collectGarbage();
    REQUIRE(stats.finalizerErrors == 1);
    REQUIRE(stats.finalizerWarnings.front().find("finalizer") != std::string::npos);
}

TEST_CASE("explicit interpreter close finalizes reachable objects in reverse order",
    "[vm][gc][finalizers][shutdown]")
{
    BytecodeInterpreter interpreter;
    std::vector<std::string> calls;
    interpreter.registerNative("shutdown-finalizer",
        [&calls](std::span<const Value> arguments)
        {
            REQUIRE(arguments.size() == 1);
            const std::shared_ptr<Table> table = arguments.front().asTable();
            REQUIRE(table != nullptr);
            const Value id = table->rawGet(Value("id"));
            const std::string* text = std::get_if<std::string>(&id.storage());
            REQUIRE(text != nullptr);
            calls.push_back(*text);
            return std::vector<Value>{};
        });

    const Value finalizer = interpreter.getGlobal("shutdown-finalizer");
    std::shared_ptr<Table> firstMetatable = interpreter.createTable();
    std::shared_ptr<Table> secondMetatable = interpreter.createTable();
    REQUIRE(firstMetatable->rawSet(Value("__gc"), finalizer));
    REQUIRE(secondMetatable->rawSet(Value("__gc"), finalizer));

    std::shared_ptr<Table> first = interpreter.createTable();
    std::shared_ptr<Table> second = interpreter.createTable();
    REQUIRE(first->rawSet(Value("id"), Value("first")));
    REQUIRE(second->rawSet(Value("id"), Value("second")));
    first->setMetatable(firstMetatable, LuaVersion::Lua55);
    second->setMetatable(secondMetatable, LuaVersion::Lua55);
    REQUIRE(interpreter.setGlobal("first", Value(first)));
    REQUIRE(interpreter.setGlobal("second", Value(second)));

    const auto stats = interpreter.close();
    REQUIRE(stats.finalizersRun == 2);
    REQUIRE(stats.finalizerErrors == 0);
    REQUIRE(calls.size() == 2);
    REQUIRE(calls[0] == "second");
    REQUIRE(calls[1] == "first");
    REQUIRE(interpreter.isClosed());
    REQUIRE(interpreter.managedObjectCount() == 0);
    REQUIRE(interpreter.getGlobal("first").isNil());

    const auto repeatedClose = interpreter.close();
    REQUIRE(repeatedClose.finalizersRun == 0);
}

TEST_CASE("interpreter destructor runs registered table finalizers",
    "[vm][gc][finalizers][shutdown]")
{
    std::size_t calls = 0;
    {
        BytecodeInterpreter interpreter;
        interpreter.registerNative("destructor-finalizer",
            [&calls](std::span<const Value>)
            {
                ++calls;
                return std::vector<Value>{};
            });

        std::shared_ptr<Table> metatable = interpreter.createTable();
        REQUIRE(metatable->rawSet(Value("__gc"), interpreter.getGlobal("destructor-finalizer")));
        std::shared_ptr<Table> object = interpreter.createTable();
        REQUIRE(interpreter.setGlobal("pending", Value(object)));
        object->setMetatable(metatable, LuaVersion::Lua55);
    }
    REQUIRE(calls == 1);
}

TEST_CASE("closed interpreters reject new execution and allocations",
    "[vm][gc][shutdown]")
{
    BytecodeInterpreter interpreter;
    (void)interpreter.close();
    REQUIRE(interpreter.isClosed());
    REQUIRE(interpreter.getGlobal("missing").isNil());
    REQUIRE_FALSE(interpreter.setGlobal("x", Value(std::int64_t{ 1 })));

    REQUIRE_THROWS(interpreter.createTable());
    REQUIRE_THROWS(interpreter.collectGarbage());
    REQUIRE_THROWS(interpreter.registerNative("late", [](std::span<const Value>)
    {
        return std::vector<Value>{};
    }));
}


TEST_CASE("non-callable non-nil __gc values produce finalizer warnings",
    "[vm][gc][finalizers][errors]")
{
    BytecodeInterpreter interpreter;
    std::shared_ptr<Table> metatable = interpreter.createTable();
    REQUIRE(metatable->rawSet(Value("__gc"), Value(std::int64_t{ 42 })));

    std::shared_ptr<Table> object = interpreter.createTable();
    std::weak_ptr<Table> weakObject = object;
    object->setMetatable(metatable, LuaVersion::Lua55);
    object.reset();
    metatable.reset();

    const auto stats = interpreter.collectGarbage();
    REQUIRE(stats.finalizersRun == 1);
    REQUIRE(stats.finalizerErrors == 1);
    REQUIRE(stats.finalizerWarnings.size() == 1);
    REQUIRE(stats.finalizerWarnings.front().find("non-function") != std::string::npos);
    REQUIRE_FALSE(weakObject.expired());

    (void)interpreter.collectGarbage();
    REQUIRE(weakObject.expired());
}


TEST_CASE("callable-table __gc values use the normal __call dispatch path",
    "[vm][gc][finalizers][call]")
{
    BytecodeInterpreter interpreter;
    std::size_t calls = 0;
    interpreter.registerNative("callable-gc-handler",
        [&calls](std::span<const Value> arguments)
        {
            ++calls;
            REQUIRE(arguments.size() == 2);
            REQUIRE(arguments.front().isTable());
            REQUIRE(arguments.back().isTable());
            return std::vector<Value>{};
        });

    std::shared_ptr<Table> callable = interpreter.createTable();
    std::shared_ptr<Table> callMetatable = interpreter.createTable();
    REQUIRE(callMetatable->rawSet(Value("__call"),
        interpreter.getGlobal("callable-gc-handler")));
    callable->setMetatable(callMetatable, LuaVersion::Lua55);

    std::shared_ptr<Table> finalizerMetatable = interpreter.createTable();
    REQUIRE(finalizerMetatable->rawSet(Value("__gc"), Value(callable)));

    std::shared_ptr<Table> object = interpreter.createTable();
    object->setMetatable(finalizerMetatable, LuaVersion::Lua55);
    object.reset();
    callable.reset();
    callMetatable.reset();
    finalizerMetatable.reset();

    const auto stats = interpreter.collectGarbage();
    REQUIRE(stats.finalizersRun == 1);
    REQUIRE(stats.finalizerErrors == 0);
    REQUIRE(calls == 1);
}


TEST_CASE("interpreter close clears objects allocated by shutdown finalizers",
    "[vm][gc][finalizers][shutdown]")
{
    BytecodeInterpreter interpreter;
    std::shared_ptr<Table> escaped;
    interpreter.registerNative("allocate-during-close",
        [&interpreter, &escaped](std::span<const Value>)
        {
            escaped = interpreter.createTable();
            std::shared_ptr<Table> child = interpreter.createTable();
            REQUIRE(escaped->rawSet(Value("child"), Value(child)));
            return std::vector<Value>{};
        });

    std::shared_ptr<Table> metatable = interpreter.createTable();
    REQUIRE(metatable->rawSet(Value("__gc"),
        interpreter.getGlobal("allocate-during-close")));
    std::shared_ptr<Table> finalizable = interpreter.createTable();
    finalizable->setMetatable(metatable, LuaVersion::Lua55);
    finalizable.reset();
    metatable.reset();

    (void)interpreter.close();

    REQUIRE(escaped != nullptr);
    REQUIRE(escaped->entries.empty());
    REQUIRE(escaped->rawGet(Value("child")).isNil());
}
