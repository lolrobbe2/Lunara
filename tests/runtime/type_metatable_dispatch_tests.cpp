#include <catch2/catch_test_macros.hpp>

#include <runtime/metamethods.hpp>
#include <runtime/type_registry.hpp>

#include <memory>
#include <vector>

using lunara::runtime::LuaVersion;
using lunara::runtime::MetamethodDispatcher;
using lunara::runtime::NativeFunction;
using lunara::runtime::RuntimeTypeRegistry;
using lunara::runtime::Table;
using lunara::runtime::Userdata;
using lunara::runtime::Value;
using lunara::runtime::ValueType;

TEST_CASE("type-wide string metatable dispatches __index", "[runtime][types][dispatch]")
{
    RuntimeTypeRegistry registry;
    std::shared_ptr<Table> metatable = std::make_shared<Table>();
    std::shared_ptr<NativeFunction> index = std::make_shared<NativeFunction>();
    index->callback = [](std::span<const Value> arguments)
    {
        REQUIRE(arguments.size() == 2);
        REQUIRE(arguments[0].isString());
        return std::vector<Value>{ Value("string-type-index") };
    };
    REQUIRE(metatable->rawSet(Value("__index"), Value(index)));
    REQUIRE(registry.setTypeMetatable(ValueType::String, metatable));

    MetamethodDispatcher dispatcher(LuaVersion::Lua55, 200, &registry);
    const Value result = dispatcher.get(Value("hello"), Value("missing"),
        [](const Value& callable, const std::vector<Value>& arguments)
        {
            const auto function = callable.asNativeFunction();
            REQUIRE(function != nullptr);
            return function->callback(arguments);
        });

    REQUIRE(lunara::runtime::valueEquals(result, Value("string-type-index")));
}

TEST_CASE("full userdata uses its per-object __index and light userdata uses its type metatable", "[runtime][types][dispatch]")
{
    RuntimeTypeRegistry registry;
    std::shared_ptr<Table> lightMetatable = std::make_shared<Table>();
    std::shared_ptr<Table> objectMetatable = std::make_shared<Table>();
    std::shared_ptr<Userdata> userdata = std::make_shared<Userdata>(1, "native-handle");
    std::shared_ptr<NativeFunction> lightIndex = std::make_shared<NativeFunction>();
    std::shared_ptr<NativeFunction> objectIndex = std::make_shared<NativeFunction>();
    int hostObject = 0;

    lightIndex->callback = [](std::span<const Value>)
    {
        return std::vector<Value>{ Value("light-type") };
    };
    objectIndex->callback = [](std::span<const Value>)
    {
        return std::vector<Value>{ Value("object") };
    };
    REQUIRE(lightMetatable->rawSet(Value("__index"), Value(lightIndex)));
    REQUIRE(objectMetatable->rawSet(Value("__index"), Value(objectIndex)));
    REQUIRE(registry.setTypeMetatable(ValueType::LightUserdata, lightMetatable));
    REQUIRE_FALSE(registry.setTypeMetatable(ValueType::Userdata, lightMetatable));
    userdata->setMetatable(objectMetatable, LuaVersion::Lua55);

    MetamethodDispatcher dispatcher(LuaVersion::Lua55, 200, &registry);
    const auto invoke = [](const Value& callable, const std::vector<Value>& arguments)
    {
        const auto function = callable.asNativeFunction();
        REQUIRE(function != nullptr);
        return function->callback(arguments);
    };

    const Value objectResult = dispatcher.get(Value(userdata), Value("field"), invoke);
    const Value lightResult = dispatcher.get(Value(lunara::runtime::LightUserdata{ &hostObject }),
        Value("field"), invoke);

    REQUIRE(lunara::runtime::valueEquals(objectResult, Value("object")));
    REQUIRE(lunara::runtime::valueEquals(lightResult, Value("light-type")));
}

TEST_CASE("type-wide numeric metatables resolve arithmetic events", "[runtime][types][dispatch]")
{
    RuntimeTypeRegistry registry;
    std::shared_ptr<Table> metatable = std::make_shared<Table>();
    std::shared_ptr<NativeFunction> add = std::make_shared<NativeFunction>();
    add->callback = [](std::span<const Value> arguments)
    {
        REQUIRE(arguments.size() == 2);
        return std::vector<Value>{ Value(std::int64_t{ 99 }) };
    };
    REQUIRE(metatable->rawSet(Value("__add"), Value(add)));
    REQUIRE(registry.setTypeMetatable(ValueType::Number, metatable));

    MetamethodDispatcher dispatcher(LuaVersion::Lua55, 200, &registry);
    const auto result = dispatcher.tryBinary("add", Value(std::int64_t{ 3 }),
        Value(std::int64_t{ 4 }),
        [](const Value& callable, const std::vector<Value>& arguments)
        {
            const auto function = callable.asNativeFunction();
            REQUIRE(function != nullptr);
            return function->callback(arguments);
        });

    REQUIRE(result.has_value());
    REQUIRE(lunara::runtime::valueEquals(*result, Value(std::int64_t{ 99 })));
}


TEST_CASE("type-wide string __len does not override primitive string length", "[runtime][types][dispatch]")
{
    RuntimeTypeRegistry registry;
    std::shared_ptr<Table> metatable = std::make_shared<Table>();
    std::shared_ptr<NativeFunction> length = std::make_shared<NativeFunction>();
    length->callback = [](std::span<const Value>)
    {
        return std::vector<Value>{ Value(std::int64_t{ 999 }) };
    };
    REQUIRE(metatable->rawSet(Value("__len"), Value(length)));
    REQUIRE(registry.setTypeMetatable(ValueType::String, metatable));

    MetamethodDispatcher dispatcher(LuaVersion::Lua55, 200, &registry);
    const auto result = dispatcher.tryLength(Value("abc"),
        [](const Value& callable, const std::vector<Value>& arguments)
        {
            const auto function = callable.asNativeFunction();
            REQUIRE(function != nullptr);
            return function->callback(arguments);
        });

    REQUIRE_FALSE(result.has_value());
}
