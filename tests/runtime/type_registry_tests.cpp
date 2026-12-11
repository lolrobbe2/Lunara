#include <catch2/catch_test_macros.hpp>

#include <runtime/type_registry.hpp>
#include <runtime/value.hpp>

#include <memory>

using lunara::runtime::RuntimeTypeRegistry;
using lunara::runtime::Table;
using lunara::runtime::Value;
using lunara::runtime::ValueType;

TEST_CASE("type registry stores metatables independently for each primitive type", "[runtime][types][metatables]")
{
    RuntimeTypeRegistry registry;
    std::shared_ptr<Table> stringMetatable = std::make_shared<Table>();
    std::shared_ptr<Table> numberMetatable = std::make_shared<Table>();

    REQUIRE(registry.setTypeMetatable(ValueType::String, stringMetatable));
    REQUIRE(registry.setTypeMetatable(ValueType::Number, numberMetatable));
    REQUIRE(registry.typeMetatable(ValueType::String) == stringMetatable);
    REQUIRE(registry.typeMetatable(ValueType::Number) == numberMetatable);
    REQUIRE(registry.typeMetatable(ValueType::Boolean) == nullptr);
    REQUIRE_FALSE(registry.setTypeMetatable(ValueType::Count, nullptr));
}

TEST_CASE("per-object metatables override the type-wide fallback", "[runtime][types][metatables]")
{
    RuntimeTypeRegistry registry;
    std::shared_ptr<Table> typeMetatable = std::make_shared<Table>();
    std::shared_ptr<Table> objectMetatable = std::make_shared<Table>();
    std::shared_ptr<Table> table = std::make_shared<Table>();

    REQUIRE_FALSE(registry.setTypeMetatable(ValueType::Table, typeMetatable));
    REQUIRE(registry.metatableFor(Value(table)) == nullptr);

    table->metatable = objectMetatable;
    REQUIRE(registry.metatableFor(Value(table)) == objectMetatable);

    table->metatable.reset();
    REQUIRE(registry.metatableFor(Value(table)) == nullptr);
}

TEST_CASE("full and light userdata share Lua's userdata type metatable", "[runtime][types][userdata]")
{
    RuntimeTypeRegistry registry;
    std::shared_ptr<Table> metatable = std::make_shared<Table>();
    std::shared_ptr<lunara::runtime::Userdata> userdata =
        std::make_shared<lunara::runtime::Userdata>(8, "test-buffer");
    int hostObject = 7;

    REQUIRE_FALSE(registry.setTypeMetatable(ValueType::Userdata, metatable));
    REQUIRE(registry.metatableFor(Value(userdata)) == nullptr);
    REQUIRE(registry.setTypeMetatable(ValueType::LightUserdata, metatable));
    REQUIRE(registry.metatableFor(Value(lunara::runtime::LightUserdata{ &hostObject })) == metatable);

    REQUIRE(Value(userdata).type() == ValueType::Userdata);
    REQUIRE(Value(lunara::runtime::LightUserdata{ &hostObject }).type() == ValueType::LightUserdata);
    REQUIRE(std::string(lunara::runtime::valueTypeName(ValueType::Userdata)) == "userdata");
}

TEST_CASE("type registry can be cleared when an interpreter closes", "[runtime][types][metatables]")
{
    RuntimeTypeRegistry registry;
    REQUIRE(registry.setTypeMetatable(ValueType::Function, std::make_shared<Table>()));
    registry.clear();
    REQUIRE(registry.typeMetatable(ValueType::Function) == nullptr);
}
