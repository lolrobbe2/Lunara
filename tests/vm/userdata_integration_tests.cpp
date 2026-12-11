#include <catch2/catch_test_macros.hpp>

#include <vm/interpreter.hpp>

#include <memory>
#include <span>
#include <vector>

using lunara::runtime::LuaVersion;
using lunara::runtime::NativeFunction;
using lunara::runtime::Table;
using lunara::runtime::Userdata;
using lunara::runtime::Value;
using lunara::vm::BytecodeInterpreter;

TEST_CASE("interpreter finalizes managed userdata through the normal VM call path", "[vm][userdata][finalizers]")
{
    BytecodeInterpreter interpreter;
    int finalizerCalls = 0;

    interpreter.registerNative("userdataFinalizer",
        [&finalizerCalls](std::span<const Value> arguments)
        {
            REQUIRE(arguments.size() == 1);
            REQUIRE(arguments.front().isUserdata());
            ++finalizerCalls;
            return std::vector<Value>{};
        });

    std::shared_ptr<Table> metatable = interpreter.createTable();
    REQUIRE(metatable->rawSet(Value("__gc"), interpreter.getGlobal("userdataFinalizer")));

    std::shared_ptr<Userdata> userdata = interpreter.createUserdata(16, "sample-resource");
    userdata->setMetatable(metatable, LuaVersion::Lua50);

    userdata.reset();
    metatable.reset();

    const auto stats = interpreter.collectGarbage();
    REQUIRE(stats.finalizersRun == 1);
    REQUIRE(stats.finalizerErrors == 0);
    REQUIRE(finalizerCalls == 1);
}

TEST_CASE("interpreter exposes type-wide metatables through its state registry", "[vm][types][metatables]")
{
    BytecodeInterpreter interpreter;
    std::shared_ptr<Table> stringMetatable = interpreter.createTable();

    REQUIRE(interpreter.setTypeMetatable(lunara::runtime::ValueType::String, stringMetatable));
    REQUIRE(interpreter.typeMetatable(lunara::runtime::ValueType::String) == stringMetatable);
    REQUIRE(interpreter.metatableFor(Value("Lunara")) == stringMetatable);
    REQUIRE_FALSE(interpreter.setTypeMetatable(lunara::runtime::ValueType::Table, stringMetatable));
}
