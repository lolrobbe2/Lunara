#include <catch2/catch_test_macros.hpp>

#include <runtime/managed_heap.hpp>
#include <runtime/value.hpp>

#include <memory>
#include <vector>

using lunara::runtime::LuaVersion;
using lunara::runtime::ManagedHeap;
using lunara::runtime::NativeFunction;
using lunara::runtime::Table;
using lunara::runtime::Userdata;
using lunara::runtime::Value;

TEST_CASE("full userdata finalizers are supported from Lua 5.0", "[runtime][userdata][finalizers]")
{
    for (const LuaVersion version : { LuaVersion::Lua50, LuaVersion::Lua51,
        LuaVersion::Lua52, LuaVersion::Lua53, LuaVersion::Lua54, LuaVersion::Lua55 })
    {
        ManagedHeap heap;
        int finalizerCalls = 0;
        std::shared_ptr<Userdata> userdata = heap.make<Userdata>(4, "resource");
        std::shared_ptr<Table> metatable = heap.make<Table>();
        std::shared_ptr<NativeFunction> finalizer = heap.make<NativeFunction>();
        finalizer->callback = [&finalizerCalls](std::span<const Value> arguments)
        {
            REQUIRE(arguments.size() == 1);
            REQUIRE(arguments.front().isUserdata());
            ++finalizerCalls;
            return std::vector<Value>{};
        };
        REQUIRE(metatable->rawSet(Value("__gc"), Value(finalizer)));
        userdata->setMetatable(metatable, version);
        REQUIRE(userdata->isFinalizerRegistered());
        userdata.reset();
        metatable.reset();
        finalizer.reset();

        const auto firstCollection = heap.collect(
            [](const Value& handler, const Value& object)
            {
                const auto function = handler.asNativeFunction();
                REQUIRE(function != nullptr);
                (void)function->callback(std::vector<Value>{ object });
            });
        REQUIRE(firstCollection.finalizersRun == 1);
        REQUIRE(finalizerCalls == 1);
    }
}
