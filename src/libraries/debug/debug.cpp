#include <libraries/debug/debug.hpp>

#include <sstream>

#include <libraries/library_internal.hpp>
#include <runtime/closure.hpp>

namespace lunara::libraries
{
    namespace
    {
        using runtime::Value;

        [[nodiscard]] runtime::TablePtr getRawMetatable(const LibraryContext& context, const Value& value)
        {
            if (const runtime::TablePtr table = value.asTable()) return table->metatable;
            if (const runtime::UserdataPtr userdata = value.asUserdata()) return userdata->metatable;
            return context.interpreter().typeMetatable(value.type());
        }

        [[nodiscard]] bool installRawMetatable(const LibraryContext& context,
            const Value& value, runtime::TablePtr metatable)
        {
            if (const runtime::TablePtr table = value.asTable())
            {
                table->setMetatable(std::move(metatable), context.version());
                return true;
            }
            if (const runtime::UserdataPtr userdata = value.asUserdata())
            {
                userdata->setMetatable(std::move(metatable), context.version());
                return true;
            }
            return context.interpreter().setTypeMetatable(value.type(), std::move(metatable));
        }
    }

    void installDebugLibrary(LibraryContext& context)
    {
        runtime::TablePtr library = context.createTable();
        runtime::TablePtr registry = context.createTable();

        context.addFunction(library, "getmetatable", [context](std::span<const Value> args)
        {
            const runtime::TablePtr metatable = getRawMetatable(context,
                detail::argument(args, 0, "debug.getmetatable"));
            return std::vector<Value>{ metatable ? Value(metatable) : Value::nil() };
        }, runtime::LuaVersion::Lua50, runtime::LuaVersion::Lua55,
            HostCapability::DebugInspection);

        context.addFunction(library, "setmetatable", [context](std::span<const Value> args)
        {
            const Value& object = detail::argument(args, 0, "debug.setmetatable");
            runtime::TablePtr newMetatable;
            const Value& value = detail::argument(args, 1, "debug.setmetatable");
            if (!value.isNil())
            {
                newMetatable = value.asTable();
                if (!newMetatable) throw std::runtime_error("debug.setmetatable: table or nil expected");
            }
            const runtime::TablePtr oldMetatable = getRawMetatable(context, object);
            if (!installRawMetatable(context, object, std::move(newMetatable)))
            {
                throw std::runtime_error("debug.setmetatable: invalid value type");
            }
            return std::vector<Value>{ oldMetatable ? Value(oldMetatable) : Value::nil() };
        }, runtime::LuaVersion::Lua50, runtime::LuaVersion::Lua55,
            HostCapability::DebugInspection);

        context.addFunction(library, "traceback", [context](std::span<const Value> args)
        {
            std::string message;
            if (!args.empty() && !args[0].isNil()) message = detail::valueString(args[0], context.version());
            const std::int64_t level = args.size() > 1U
                ? detail::requireInteger(args, 1, context.version(), "debug.traceback") : 1;
            std::ostringstream stream;
            if (!message.empty()) stream << message << '\n';
            stream << "stack traceback:";
            const std::span<const std::string> stack = context.interpreter().currentCallStack();
            const std::size_t skip = level <= 0 ? 0U : std::min<std::size_t>(
                static_cast<std::size_t>(level), stack.size());
            for (std::size_t index = stack.size(); index > skip; --index)
            {
                stream << "\n\t" << stack[index - 1U];
            }
            return std::vector<Value>{ Value(stream.str()) };
        }, runtime::LuaVersion::Lua50, runtime::LuaVersion::Lua55,
            HostCapability::DebugInspection);

        context.addFunction(library, "getregistry", [registry](std::span<const Value>)
        {
            return std::vector<Value>{ Value(registry) };
        }, runtime::LuaVersion::Lua50, runtime::LuaVersion::Lua55,
            HostCapability::DebugInspection);

        context.addFunction(library, "getinfo", [context](std::span<const Value> args)
        {
            const Value& target = detail::argument(args, 0, "debug.getinfo");
            runtime::TablePtr information = context.createTable();
            std::string functionName = "?";
            std::string what = "C";
            if (const runtime::ClosurePtr closure = target.asClosure())
            {
                if (closure->prototype)
                {
                    functionName = closure->prototype->debugName.empty()
                        ? "?" : closure->prototype->debugName;
                    what = "Lua";
                    (void)information->rawSet(Value("nparams"), Value(
                        static_cast<std::int64_t>(closure->prototype->parameterCount)));
                    (void)information->rawSet(Value("isvararg"), Value(closure->prototype->isVararg));
                    (void)information->rawSet(Value("nups"), Value(
                        static_cast<std::int64_t>(closure->upvalues.size())));
                }
            }
            else if (const runtime::NativeFunctionPtr native = target.asNativeFunction())
            {
                functionName = native->name;
            }
            else
            {
                throw std::runtime_error("debug.getinfo: function expected");
            }
            (void)information->rawSet(Value("name"), Value(functionName));
            (void)information->rawSet(Value("what"), Value(what));
            (void)information->rawSet(Value("source"), Value("=?"));
            (void)information->rawSet(Value("short_src"), Value("[Lunara]"));
            (void)information->rawSet(Value("linedefined"), Value(std::int64_t{0}));
            (void)information->rawSet(Value("lastlinedefined"), Value(std::int64_t{0}));
            (void)information->rawSet(Value("currentline"), Value(std::int64_t{-1}));
            (void)information->rawSet(Value("istailcall"), Value(false));
            return std::vector<Value>{ Value(std::move(information)) };
        }, runtime::LuaVersion::Lua50, runtime::LuaVersion::Lua55,
            HostCapability::DebugInspection);

        context.addFunction(library, "getuservalue", [](std::span<const Value> args)
        {
            const runtime::UserdataPtr userdata = detail::argument(args, 0, "debug.getuservalue").asUserdata();
            if (!userdata) throw std::runtime_error("debug.getuservalue: userdata expected");
            const std::int64_t index = args.size() > 1U
                ? detail::requireInteger(args, 1, runtime::LuaVersion::Lua55, "debug.getuservalue") : 1;
            if (index < 1 || static_cast<std::size_t>(index) > userdata->userValues.size())
            {
                return std::vector<Value>{ Value::nil() };
            }
            return std::vector<Value>{ userdata->userValues[static_cast<std::size_t>(index - 1)] };
        }, runtime::LuaVersion::Lua52, runtime::LuaVersion::Lua53,
            HostCapability::DebugInspection);

        context.addFunction(library, "setuservalue", [](std::span<const Value> args)
        {
            const runtime::UserdataPtr userdata = detail::argument(args, 0, "debug.setuservalue").asUserdata();
            if (!userdata) throw std::runtime_error("debug.setuservalue: userdata expected");
            const Value& value = detail::argument(args, 1, "debug.setuservalue");
            const std::int64_t index = args.size() > 2U
                ? detail::requireInteger(args, 2, runtime::LuaVersion::Lua55, "debug.setuservalue") : 1;
            if (index < 1 || index > 100)
            {
                throw std::runtime_error("debug.setuservalue: invalid user value index");
            }
            if (userdata->userValues.size() < static_cast<std::size_t>(index))
            {
                userdata->userValues.resize(static_cast<std::size_t>(index));
            }
            userdata->userValues[static_cast<std::size_t>(index - 1)] = value;
            return std::vector<Value>{ args[0] };
        }, runtime::LuaVersion::Lua52, runtime::LuaVersion::Lua53,
            HostCapability::DebugInspection);

        context.addFunction(library, "getiuservalue", [](std::span<const Value> args)
        {
            const runtime::UserdataPtr userdata = detail::argument(args, 0, "debug.getiuservalue").asUserdata();
            if (!userdata) throw std::runtime_error("debug.getiuservalue: userdata expected");
            const std::int64_t index = detail::requireInteger(args, 1,
                runtime::LuaVersion::Lua55, "debug.getiuservalue");
            if (index < 1 || static_cast<std::size_t>(index) > userdata->userValues.size())
            {
                return std::vector<Value>{ Value::nil(), Value(false) };
            }
            return std::vector<Value>{ userdata->userValues[static_cast<std::size_t>(index - 1)], Value(true) };
        }, runtime::LuaVersion::Lua54, runtime::LuaVersion::Lua55,
            HostCapability::DebugInspection);

        context.addFunction(library, "setiuservalue", [](std::span<const Value> args)
        {
            const runtime::UserdataPtr userdata = detail::argument(args, 0, "debug.setiuservalue").asUserdata();
            if (!userdata) throw std::runtime_error("debug.setiuservalue: userdata expected");
            const Value& value = detail::argument(args, 1, "debug.setiuservalue");
            const std::int64_t index = detail::requireInteger(args, 2,
                runtime::LuaVersion::Lua55, "debug.setiuservalue");
            if (index < 1 || index > 100) throw std::runtime_error("debug.setiuservalue: invalid index");
            if (userdata->userValues.size() < static_cast<std::size_t>(index))
                userdata->userValues.resize(static_cast<std::size_t>(index));
            userdata->userValues[static_cast<std::size_t>(index - 1)] = value;
            return std::vector<Value>{ args[0] };
        }, runtime::LuaVersion::Lua54, runtime::LuaVersion::Lua55,
            HostCapability::DebugInspection);

        context.installModule("debug", library);
    }
}
