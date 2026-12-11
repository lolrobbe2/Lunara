#include <catch2/catch_test_macros.hpp>

#include <runtime/managed_heap.hpp>
#include <runtime/value.hpp>

#include <memory>
#include <string>

using lunara::runtime::ManagedHeap;
using lunara::runtime::Table;
using lunara::runtime::Value;

TEST_CASE("managed heap preserves externally rooted objects", "[runtime][gc][roots]")
{
    ManagedHeap heap;
    std::shared_ptr<Table> table = heap.make<Table>();
    const std::weak_ptr<Table> weakTable = table;

    const auto stats = heap.collect();

    REQUIRE(stats.objectsBefore == 1);
    REQUIRE(stats.roots == 1);
    REQUIRE(stats.reachable == 1);
    REQUIRE(stats.objectsCleared == 0);
    REQUIRE_FALSE(weakTable.expired());
}

TEST_CASE("managed heap reclaims an unreachable table cycle", "[runtime][gc][cycles]")
{
    ManagedHeap heap;
    std::shared_ptr<Table> first = heap.make<Table>();
    std::shared_ptr<Table> second = heap.make<Table>();
    const std::weak_ptr<Table> weakFirst = first;
    const std::weak_ptr<Table> weakSecond = second;

    REQUIRE(first->rawSet(Value("next"), Value(second)));
    REQUIRE(second->rawSet(Value("next"), Value(first)));

    first.reset();
    second.reset();

    const auto stats = heap.collect();

    REQUIRE(stats.objectsBefore == 2);
    REQUIRE(stats.roots == 0);
    REQUIRE(stats.reachable == 0);
    REQUIRE(stats.objectsCleared == 2);
    REQUIRE(stats.objectsReclaimed == 2);
    REQUIRE(weakFirst.expired());
    REQUIRE(weakSecond.expired());
}

TEST_CASE("managed heap keeps cycles reachable from an external root", "[runtime][gc][reachability]")
{
    ManagedHeap heap;
    std::shared_ptr<Table> root = heap.make<Table>();
    std::shared_ptr<Table> first = heap.make<Table>();
    std::shared_ptr<Table> second = heap.make<Table>();
    const std::weak_ptr<Table> weakFirst = first;
    const std::weak_ptr<Table> weakSecond = second;

    REQUIRE(first->rawSet(Value("next"), Value(second)));
    REQUIRE(second->rawSet(Value("next"), Value(first)));
    REQUIRE(root->rawSet(Value("child"), Value(first)));

    first.reset();
    second.reset();

    const auto firstCollection = heap.collect();
    REQUIRE(firstCollection.objectsCleared == 0);
    REQUIRE_FALSE(weakFirst.expired());
    REQUIRE_FALSE(weakSecond.expired());

    REQUIRE(root->rawSet(Value("child"), Value::nil()));
    const auto secondCollection = heap.collect();

    REQUIRE(secondCollection.objectsCleared == 2);
    REQUIRE(secondCollection.objectsReclaimed == 2);
    REQUIRE(weakFirst.expired());
    REQUIRE(weakSecond.expired());
}

TEST_CASE("table keys and metatables are traced as managed references", "[runtime][gc][edges]")
{
    ManagedHeap heap;
    std::shared_ptr<Table> owner = heap.make<Table>();
    std::shared_ptr<Table> keyTable = heap.make<Table>();
    std::shared_ptr<Table> metatable = heap.make<Table>();
    const std::weak_ptr<Table> weakKey = keyTable;
    const std::weak_ptr<Table> weakMetatable = metatable;

    REQUIRE(owner->rawSet(Value(keyTable), Value(std::int64_t{ 7 })));
    owner->metatable = metatable;
    keyTable.reset();
    metatable.reset();

    const auto stats = heap.collect();
    REQUIRE(stats.objectsCleared == 0);
    REQUIRE_FALSE(weakKey.expired());
    REQUIRE_FALSE(weakMetatable.expired());

    REQUIRE(owner->rawSet(Value(weakKey.lock()), Value::nil()));
    owner->metatable.reset();
    REQUIRE(weakKey.expired());
    REQUIRE(weakMetatable.expired());
    REQUIRE(heap.objectCount() == 1);
}

TEST_CASE("managed heap registry does not adopt objects allocated outside the heap", "[runtime][gc][ownership]")
{
    ManagedHeap heap;
    std::shared_ptr<Table> unmanaged = std::make_shared<Table>();
    const std::weak_ptr<Table> weakUnmanaged = unmanaged;

    const auto stats = heap.collect();

    REQUIRE(stats.objectsBefore == 0);
    REQUIRE(stats.objectsAfter == 0);
    REQUIRE_FALSE(weakUnmanaged.expired());
}
