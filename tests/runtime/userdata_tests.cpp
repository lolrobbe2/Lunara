#include <catch2/catch_test_macros.hpp>

#include <runtime/managed_heap.hpp>
#include <runtime/value.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

using lunara::runtime::LightUserdata;
using lunara::runtime::LuaVersion;
using lunara::runtime::ManagedHeap;
using lunara::runtime::Table;
using lunara::runtime::Userdata;
using lunara::runtime::Value;

TEST_CASE("full userdata owns an opaque byte buffer", "[runtime][userdata][storage]")
{
    ManagedHeap heap;
    std::shared_ptr<Userdata> userdata = heap.make<Userdata>(32, "device-handle");

    REQUIRE(userdata->size() == 32);
    REQUIRE(userdata->data() != nullptr);
    REQUIRE(reinterpret_cast<std::uintptr_t>(userdata->data())
        % alignof(std::max_align_t) == 0);
    REQUIRE(userdata->typeName() == "device-handle");

    auto* bytes = static_cast<std::byte*>(userdata->data());
    bytes[0] = std::byte{ 0x2A };
    REQUIRE(bytes[0] == std::byte{ 0x2A });
    REQUIRE(Value(userdata).isUserdata());
}

TEST_CASE("userdata host destructor runs once when storage is cleared", "[runtime][userdata][ownership]")
{
    ManagedHeap heap;
    int destructorCalls = 0;
    std::shared_ptr<Userdata> userdata = heap.make<Userdata>(sizeof(int), "host-int");
    userdata->setDestructor([&destructorCalls](void* data)
    {
        auto* value = static_cast<int*>(data);
        ++destructorCalls;
        *value = 0;
    });

    *static_cast<int*>(userdata->data()) = 42;
    userdata->clearReferences();
    userdata->clearReferences();

    REQUIRE(destructorCalls == 1);
    REQUIRE(userdata->size() == 0);
}

TEST_CASE("userdata and light userdata are valid identity table keys", "[runtime][userdata][keys]")
{
    ManagedHeap heap;
    std::shared_ptr<Table> table = heap.make<Table>();
    std::shared_ptr<Userdata> first = heap.make<Userdata>(1, "first");
    std::shared_ptr<Userdata> second = heap.make<Userdata>(1, "second");
    int nativeA = 1;
    int nativeB = 2;

    REQUIRE(table->rawSet(Value(first), Value("full-a")));
    REQUIRE(table->rawSet(Value(second), Value("full-b")));
    REQUIRE(table->rawSet(Value(LightUserdata{ &nativeA }), Value("light-a")));
    REQUIRE(table->rawSet(Value(LightUserdata{ &nativeB }), Value("light-b")));

    REQUIRE(table->rawGet(Value(first)).storage().index() == Value("full-a").storage().index());
    REQUIRE(lunara::runtime::valueEquals(table->rawGet(Value(first)), Value("full-a")));
    REQUIRE(lunara::runtime::valueEquals(table->rawGet(Value(second)), Value("full-b")));
    REQUIRE(lunara::runtime::valueEquals(table->rawGet(Value(LightUserdata{ &nativeA })), Value("light-a")));
    REQUIRE(lunara::runtime::valueEquals(table->rawGet(Value(LightUserdata{ &nativeB })), Value("light-b")));
    REQUIRE_FALSE(lunara::runtime::valueEquals(Value(LightUserdata{ &nativeA }), Value(LightUserdata{ &nativeB })));
}

TEST_CASE("userdata traces and releases its metatable references", "[runtime][userdata][gc]")
{
    ManagedHeap heap;
    std::shared_ptr<Userdata> userdata = heap.make<Userdata>(4, "traced");
    std::shared_ptr<Table> metatable = heap.make<Table>();
    std::weak_ptr<Table> weakMetatable = metatable;
    userdata->setMetatable(metatable, LuaVersion::Lua55);
    metatable.reset();

    const auto firstCollection = heap.collect();
    REQUIRE(firstCollection.objectsCleared == 0);
    REQUIRE_FALSE(weakMetatable.expired());

    userdata.reset();
    (void)heap.collect();
    REQUIRE(weakMetatable.expired());
}


TEST_CASE("weak values can release unreachable userdata", "[runtime][userdata][gc][weak]")
{
    ManagedHeap heap;
    std::shared_ptr<Table> weakValues = heap.make<Table>();
    std::shared_ptr<Table> metatable = heap.make<Table>();
    std::shared_ptr<Userdata> userdata = heap.make<Userdata>(8, "weak-value");
    std::weak_ptr<Userdata> weakUserdata = userdata;

    REQUIRE(metatable->rawSet(Value("__mode"), Value("v")));
    weakValues->setMetatable(metatable, LuaVersion::Lua55);
    REQUIRE(weakValues->rawSet(Value("resource"), Value(userdata)));

    metatable.reset();
    userdata.reset();
    (void)heap.collect();

    REQUIRE(weakUserdata.expired());
    REQUIRE(weakValues->rawGet(Value("resource")).isNil());
}

TEST_CASE("strong userdata user-values are traced by the collector", "[runtime][userdata][gc]")
{
    ManagedHeap heap;
    std::shared_ptr<Userdata> userdata = heap.make<Userdata>(1, "holder");
    std::shared_ptr<Table> held = heap.make<Table>();
    std::weak_ptr<Table> weakHeld = held;
    userdata->userValues.push_back(Value(held));
    held.reset();

    (void)heap.collect();
    REQUIRE_FALSE(weakHeld.expired());

    userdata.reset();
    (void)heap.collect();
    REQUIRE(weakHeld.expired());
}
