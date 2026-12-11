#include <catch2/catch_test_macros.hpp>

#include <runtime/managed_heap.hpp>
#include <runtime/value.hpp>

#include <memory>

using lunara::runtime::LuaVersion;
using lunara::runtime::ManagedHeap;
using lunara::runtime::Table;
using lunara::runtime::Value;

namespace
{
    std::shared_ptr<Table> makeWeakMetatable(
        ManagedHeap& heap, const char* mode)
    {
        std::shared_ptr<Table> metatable = heap.make<Table>();
        REQUIRE(metatable->rawSet(Value("__mode"), Value(mode)));
        return metatable;
    }
}

TEST_CASE("weak-value tables remove entries whose object values are unreachable",
    "[runtime][gc][weak][values]")
{
    ManagedHeap heap;
    std::shared_ptr<Table> weakValues = heap.make<Table>();
    std::shared_ptr<Table> victim = heap.make<Table>();
    std::weak_ptr<Table> weakVictim = victim;
    std::shared_ptr<Table> metatable = makeWeakMetatable(heap, "v");
    weakValues->setMetatable(metatable, LuaVersion::Lua55);
    REQUIRE(weakValues->rawSet(Value("entry"), Value(victim)));

    victim.reset();
    metatable.reset();

    const auto stats = heap.collect();

    REQUIRE(stats.objectsCleared == 1);
    REQUIRE(weakVictim.expired());
    REQUIRE(weakValues->rawGet(Value("entry")).isNil());
}

TEST_CASE("Lua 5.2 and later weak-key tables use ephemeron semantics",
    "[runtime][gc][weak][ephemeron]")
{
    ManagedHeap heap;
    std::shared_ptr<Table> ephemeron = heap.make<Table>();
    std::shared_ptr<Table> key = heap.make<Table>();
    std::shared_ptr<Table> value = heap.make<Table>();
    std::weak_ptr<Table> weakKey = key;
    std::weak_ptr<Table> weakValue = value;
    std::shared_ptr<Table> metatable = makeWeakMetatable(heap, "k");
    ephemeron->setMetatable(metatable, LuaVersion::Lua52);

    REQUIRE(key->rawSet(Value("back"), Value(value)));
    REQUIRE(value->rawSet(Value("back"), Value(key)));
    REQUIRE(ephemeron->rawSet(Value(key), Value(value)));

    key.reset();
    value.reset();
    metatable.reset();

    const auto stats = heap.collect();

    REQUIRE(stats.objectsCleared == 2);
    REQUIRE(weakKey.expired());
    REQUIRE(weakValue.expired());
    REQUIRE(ephemeron->entries.empty());
}

TEST_CASE("an externally reachable ephemeron key keeps its value alive",
    "[runtime][gc][weak][ephemeron]")
{
    ManagedHeap heap;
    std::shared_ptr<Table> ephemeron = heap.make<Table>();
    std::shared_ptr<Table> key = heap.make<Table>();
    std::shared_ptr<Table> value = heap.make<Table>();
    std::weak_ptr<Table> weakValue = value;
    std::shared_ptr<Table> metatable = makeWeakMetatable(heap, "k");
    ephemeron->setMetatable(metatable, LuaVersion::Lua55);
    REQUIRE(ephemeron->rawSet(Value(key), Value(value)));

    value.reset();
    metatable.reset();

    const auto stats = heap.collect();

    REQUIRE(stats.objectsCleared == 0);
    REQUIRE_FALSE(weakValue.expired());
    REQUIRE(ephemeron->rawGet(Value(key)).isTable());
}

TEST_CASE("Lua 5.0 and 5.1 weak-key tables keep values strong for the current cycle",
    "[runtime][gc][weak][legacy]")
{
    for (const LuaVersion version : { LuaVersion::Lua50, LuaVersion::Lua51 })
    {
        ManagedHeap heap;
        std::shared_ptr<Table> weakKeys = heap.make<Table>();
        std::shared_ptr<Table> key = heap.make<Table>();
        std::shared_ptr<Table> value = heap.make<Table>();
        std::weak_ptr<Table> weakKey = key;
        std::weak_ptr<Table> weakValue = value;
        std::shared_ptr<Table> metatable = makeWeakMetatable(heap, "k");
        weakKeys->setMetatable(metatable, version);
        REQUIRE(weakKeys->rawSet(Value(key), Value(value)));

        key.reset();
        value.reset();
        metatable.reset();

        const auto firstCollection = heap.collect();
        REQUIRE(firstCollection.objectsCleared == 1);
        REQUIRE(weakKey.expired());
        REQUIRE_FALSE(weakValue.expired());
        REQUIRE(weakKeys->entries.empty());

        const auto secondCollection = heap.collect();
        REQUIRE(secondCollection.objectsCleared == 1);
        REQUIRE(weakValue.expired());
    }
}

TEST_CASE("weak-key and weak-value tables remove a pair when either object side dies",
    "[runtime][gc][weak][both]")
{
    ManagedHeap heap;
    std::shared_ptr<Table> weakBoth = heap.make<Table>();
    std::shared_ptr<Table> key = heap.make<Table>();
    std::shared_ptr<Table> value = heap.make<Table>();
    std::weak_ptr<Table> weakKey = key;
    std::weak_ptr<Table> weakValue = value;
    std::shared_ptr<Table> metatable = makeWeakMetatable(heap, "kv");
    weakBoth->setMetatable(metatable, LuaVersion::Lua55);
    REQUIRE(weakBoth->rawSet(Value(key), Value(value)));

    key.reset();
    value.reset();
    metatable.reset();

    const auto stats = heap.collect();
    REQUIRE(stats.objectsCleared == 2);
    REQUIRE(weakKey.expired());
    REQUIRE(weakValue.expired());
    REQUIRE(weakBoth->entries.empty());
}

TEST_CASE("ephemeron processing repeats until dependent values become reachable",
    "[runtime][gc][weak][ephemeron]")
{
    ManagedHeap heap;
    std::shared_ptr<Table> ephemeron = heap.make<Table>();
    std::shared_ptr<Table> firstKey = heap.make<Table>();
    std::shared_ptr<Table> firstValue = heap.make<Table>();
    std::shared_ptr<Table> secondKey = heap.make<Table>();
    std::shared_ptr<Table> secondValue = heap.make<Table>();
    std::weak_ptr<Table> weakFirstValue = firstValue;
    std::weak_ptr<Table> weakSecondValue = secondValue;
    std::shared_ptr<Table> metatable = makeWeakMetatable(heap, "k");
    ephemeron->setMetatable(metatable, LuaVersion::Lua55);

    REQUIRE(firstValue->rawSet(Value("next"), Value(secondKey)));
    REQUIRE(ephemeron->rawSet(Value(firstKey), Value(firstValue)));
    REQUIRE(ephemeron->rawSet(Value(secondKey), Value(secondValue)));

    firstValue.reset();
    secondKey.reset();
    secondValue.reset();
    metatable.reset();

    const auto stats = heap.collect();
    REQUIRE(stats.objectsCleared == 0);
    REQUIRE_FALSE(weakFirstValue.expired());
    REQUIRE_FALSE(weakSecondValue.expired());
}

TEST_CASE("weak tables do not collect primitive keys or string values",
    "[runtime][gc][weak][primitives]")
{
    ManagedHeap heap;
    std::shared_ptr<Table> weakBoth = heap.make<Table>();
    std::shared_ptr<Table> metatable = makeWeakMetatable(heap, "kv");
    weakBoth->setMetatable(metatable, LuaVersion::Lua55);
    REQUIRE(weakBoth->rawSet(Value("name"), Value("value")));
    REQUIRE(weakBoth->rawSet(Value(std::int64_t{ 7 }), Value(std::int64_t{ 42 })));

    (void)heap.collect();

    REQUIRE(weakBoth->rawGet(Value("name")).storage().index() == Value("value").storage().index());
    REQUIRE(weakBoth->rawGet(Value("name")).isString());
    REQUIRE(weakBoth->rawGet(Value(std::int64_t{ 7 })).isInteger());
}


TEST_CASE("Lua 5.4 and later use canonical weak mode strings",
    "[runtime][gc][weak][version]")
{
    ManagedHeap heap;
    std::shared_ptr<Table> table = heap.make<Table>();
    std::shared_ptr<Table> metatable = makeWeakMetatable(heap, "keyvalue");

    table->setMetatable(metatable, LuaVersion::Lua53);
    REQUIRE(table->weakMode().weakKeys);
    REQUIRE(table->weakMode().weakValues);

    table->setMetatable(metatable, LuaVersion::Lua54);
    REQUIRE_FALSE(table->weakMode().weakKeys);
    REQUIRE_FALSE(table->weakMode().weakValues);

    REQUIRE(metatable->rawSet(Value("__mode"), Value("kv")));
    REQUIRE(table->weakMode().weakKeys);
    REQUIRE(table->weakMode().weakValues);
}
