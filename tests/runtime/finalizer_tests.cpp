#include <catch2/catch_test_macros.hpp>

#include <runtime/managed_heap.hpp>
#include <runtime/value.hpp>

#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using lunara::runtime::GarbageCollectionStats;
using lunara::runtime::LuaVersion;
using lunara::runtime::ManagedHeap;
using lunara::runtime::Table;
using lunara::runtime::Value;

namespace
{
    std::shared_ptr<Table> makeFinalizerMetatable(
        ManagedHeap& heap,
        std::vector<std::string>& calls)
    {
        std::shared_ptr<Table> metatable = heap.make<Table>();
        std::shared_ptr<lunara::runtime::NativeFunction> function =
            heap.make<lunara::runtime::NativeFunction>();
        function->name = "__gc-test";
        function->callback = [&calls](std::span<const Value> arguments)
        {
            if (!arguments.empty())
            {
                const std::shared_ptr<Table> table = arguments.front().asTable();
                if (table)
                {
                    const Value value = table->rawGet(Value("id"));
                    if (const std::string* text = std::get_if<std::string>(&value.storage()))
                    {
                        calls.push_back(*text);
                    }
                }
            }
            return std::vector<Value>{};
        };
        REQUIRE(metatable->rawSet(Value("__gc"), Value(function)));
        return metatable;
    }
}

TEST_CASE("table finalizers are registered when their metatable is assigned",
    "[runtime][gc][finalizers][registration]")
{
    ManagedHeap heap;
    std::shared_ptr<Table> table = heap.make<Table>();
    std::shared_ptr<Table> metatable = heap.make<Table>();
    std::shared_ptr<lunara::runtime::NativeFunction> finalizer =
        heap.make<lunara::runtime::NativeFunction>();
    finalizer->callback = [](std::span<const Value>) { return std::vector<Value>{}; };
    REQUIRE(metatable->rawSet(Value("__gc"), Value(finalizer)));

    table->setMetatable(metatable, LuaVersion::Lua55);
    REQUIRE(table->isFinalizerRegistered());

    std::shared_ptr<Table> lateTable = heap.make<Table>();
    std::shared_ptr<Table> lateMetatable = heap.make<Table>();
    lateTable->setMetatable(lateMetatable, LuaVersion::Lua55);
    REQUIRE(lateMetatable->rawSet(Value("__gc"), Value(finalizer)));
    REQUIRE_FALSE(lateTable->isFinalizerRegistered());
}

TEST_CASE("table finalizers are not available before Lua 5.2",
    "[runtime][gc][finalizers][versions]")
{
    ManagedHeap heap;
    std::shared_ptr<Table> table = heap.make<Table>();
    std::shared_ptr<Table> metatable = heap.make<Table>();
    std::shared_ptr<lunara::runtime::NativeFunction> finalizer =
        heap.make<lunara::runtime::NativeFunction>();
    finalizer->callback = [](std::span<const Value>) { return std::vector<Value>{}; };
    REQUIRE(metatable->rawSet(Value("__gc"), Value(finalizer)));

    table->setMetatable(metatable, LuaVersion::Lua50);
    REQUIRE_FALSE(table->isFinalizerRegistered());

    table->setMetatable(metatable, LuaVersion::Lua51);
    REQUIRE_FALSE(table->isFinalizerRegistered());
}

TEST_CASE("finalizers run in reverse registration order and retain objects for one cycle",
    "[runtime][gc][finalizers][ordering]")
{
    ManagedHeap heap;
    std::vector<std::string> calls;
    std::shared_ptr<Table> first = heap.make<Table>();
    std::shared_ptr<Table> second = heap.make<Table>();
    std::weak_ptr<Table> weakFirst = first;
    std::weak_ptr<Table> weakSecond = second;
    REQUIRE(first->rawSet(Value("id"), Value("first")));
    REQUIRE(second->rawSet(Value("id"), Value("second")));

    ManagedHeap::FinalizerInvoker invoker = [](const Value& handler, const Value& object)
    {
        const auto function = handler.asNativeFunction();
        REQUIRE(function != nullptr);
        const std::vector<Value> arguments{ object };
        (void)function->callback(arguments);
    };

    std::shared_ptr<Table> firstMeta = makeFinalizerMetatable(heap, calls);
    std::shared_ptr<Table> secondMeta = makeFinalizerMetatable(heap, calls);
    first->setMetatable(firstMeta, LuaVersion::Lua55);
    second->setMetatable(secondMeta, LuaVersion::Lua55);
    first.reset();
    second.reset();
    firstMeta.reset();
    secondMeta.reset();

    const GarbageCollectionStats firstCollection = heap.collect(invoker);
    REQUIRE(firstCollection.finalizersRun == 2);
    REQUIRE(firstCollection.finalizerErrors == 0);
    REQUIRE(calls.size() == 2);
    REQUIRE(calls[0] == "second");
    REQUIRE(calls[1] == "first");
    REQUIRE_FALSE(weakFirst.expired());
    REQUIRE_FALSE(weakSecond.expired());

    const GarbageCollectionStats secondCollection = heap.collect(invoker);
    REQUIRE(secondCollection.objectsReclaimed >= 2);
    REQUIRE(weakFirst.expired());
    REQUIRE(weakSecond.expired());
}

TEST_CASE("finalizer errors become warnings and do not abort collection",
    "[runtime][gc][finalizers][errors]")
{
    ManagedHeap heap;
    std::shared_ptr<Table> table = heap.make<Table>();
    std::weak_ptr<Table> weakTable = table;
    std::shared_ptr<Table> metatable = heap.make<Table>();
    std::shared_ptr<lunara::runtime::NativeFunction> finalizer =
        heap.make<lunara::runtime::NativeFunction>();
    finalizer->callback = [](std::span<const Value>) -> std::vector<Value>
    {
        throw std::runtime_error("intentional finalizer failure");
    };
    REQUIRE(metatable->rawSet(Value("__gc"), Value(finalizer)));
    table->setMetatable(metatable, LuaVersion::Lua55);
    table.reset();
    metatable.reset();

    const auto stats = heap.collect(
        [](const Value& handler, const Value& object)
        {
            const auto function = handler.asNativeFunction();
            REQUIRE(function != nullptr);
            const std::vector<Value> arguments{ object };
            (void)function->callback(arguments);
        });

    REQUIRE(stats.finalizerErrors == 1);
    REQUIRE(stats.finalizerWarnings.size() == 1);
    REQUIRE(stats.finalizerWarnings.front().find("intentional") != std::string::npos);
    REQUIRE_FALSE(weakTable.expired());

    (void)heap.collect();
    REQUIRE(weakTable.expired());
}

TEST_CASE("a finalizer can resurrect an object until a later collection",
    "[runtime][gc][finalizers][resurrection]")
{
    ManagedHeap heap;
    std::shared_ptr<Table> resurrected;
    std::shared_ptr<Table> table = heap.make<Table>();
    std::weak_ptr<Table> weakTable = table;
    std::shared_ptr<Table> metatable = heap.make<Table>();
    std::shared_ptr<lunara::runtime::NativeFunction> finalizer =
        heap.make<lunara::runtime::NativeFunction>();
    finalizer->callback = [&resurrected](std::span<const Value> arguments)
    {
        if (!arguments.empty())
        {
            resurrected = arguments.front().asTable();
        }
        return std::vector<Value>{};
    };
    REQUIRE(metatable->rawSet(Value("__gc"), Value(finalizer)));
    table->setMetatable(metatable, LuaVersion::Lua55);
    table.reset();
    metatable.reset();

    const auto firstCollection = heap.collect(
        [](const Value& handler, const Value& object)
        {
            const auto function = handler.asNativeFunction();
            REQUIRE(function != nullptr);
            const std::vector<Value> arguments{ object };
            (void)function->callback(arguments);
        });

    REQUIRE(firstCollection.finalizersRun == 1);
    REQUIRE(resurrected != nullptr);
    REQUIRE_FALSE(weakTable.expired());

    (void)heap.collect();
    REQUIRE_FALSE(weakTable.expired());

    resurrected.reset();
    (void)heap.collect();
    REQUIRE(weakTable.expired());
}

TEST_CASE("a finalizer can register itself for a later finalization cycle",
    "[runtime][gc][finalizers][reregistration]")
{
    ManagedHeap heap;
    std::shared_ptr<Table> table = heap.make<Table>();
    std::weak_ptr<Table> weakTable = table;
    std::shared_ptr<Table> metatable = heap.make<Table>();
    std::shared_ptr<lunara::runtime::NativeFunction> finalizer =
        heap.make<lunara::runtime::NativeFunction>();
    std::size_t calls = 0;
    finalizer->callback = [&calls](std::span<const Value>)
    {
        ++calls;
        return std::vector<Value>{};
    };
    REQUIRE(metatable->rawSet(Value("__gc"), Value(finalizer)));
    table->setMetatable(metatable, LuaVersion::Lua55);
    table.reset();
    metatable.reset();

    const auto firstCollection = heap.collect(
        [&heap](const Value& handler, const Value& object)
        {
            const std::shared_ptr<Table> target = object.asTable();
            REQUIRE(target != nullptr);
            const std::shared_ptr<Table> newMetatable = heap.make<Table>();
            const auto function = handler.asNativeFunction();
            REQUIRE(function != nullptr);
            REQUIRE(newMetatable->rawSet(Value("__gc"), handler));
            target->setMetatable(newMetatable, LuaVersion::Lua55);
            const std::vector<Value> arguments{ object };
            (void)function->callback(arguments);
        });

    REQUIRE(firstCollection.finalizersRun == 1);
    REQUIRE_FALSE(weakTable.expired());

    // The finalizer marked the object again. It should therefore run once more
    // when the object is still unreachable in the following collection.
    std::size_t secondCalls = 0;
    const auto secondCollection = heap.collect(
        [&secondCalls](const Value& handler, const Value& object)
        {
            const auto function = handler.asNativeFunction();
            REQUIRE(function != nullptr);
            const std::vector<Value> arguments{ object };
            (void)function->callback(arguments);
            ++secondCalls;
        });
    REQUIRE(secondCollection.finalizersRun == 1);
    REQUIRE(secondCalls == 1);
    REQUIRE_FALSE(weakTable.expired());

    (void)heap.collect();
    REQUIRE(weakTable.expired());
}
