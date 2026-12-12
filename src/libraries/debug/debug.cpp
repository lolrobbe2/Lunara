
#include <libraries/debug/debug.hpp>
#include <libraries/library_internal.hpp>

#include <algorithm>
#include <functional>
#include <sstream>

namespace lunara::libraries::internal {
namespace lib = ::lunara::libraries::detail;

using runtime::Value;

void DebugLibrary::install(LibraryContext& context)
{
    runtime::TablePtr library  = context.createTable();
    runtime::TablePtr registry = context.createTable();

    context.addFunction(
        library, "getmetatable", std::bind_front(&DebugLibrary::getMetatable, context),
        runtime::LuaVersion::Lua50, runtime::LuaVersion::Lua55, HostCapability::DebugInspection);

    context.addFunction(
        library, "setmetatable", std::bind_front(&DebugLibrary::setMetatable, context),
        runtime::LuaVersion::Lua50, runtime::LuaVersion::Lua55, HostCapability::DebugInspection);

    context.addFunction(library, "traceback", std::bind_front(&DebugLibrary::traceback, context),
                        runtime::LuaVersion::Lua50, runtime::LuaVersion::Lua55,
                        HostCapability::DebugInspection);

    context.addFunction(
        library, "getregistry", std::bind_front(&DebugLibrary::getRegistry, registry),
        runtime::LuaVersion::Lua50, runtime::LuaVersion::Lua55, HostCapability::DebugInspection);

    context.addFunction(library, "getinfo", std::bind_front(&DebugLibrary::getInfo, context),
                        runtime::LuaVersion::Lua50, runtime::LuaVersion::Lua55,
                        HostCapability::DebugInspection);

    context.addFunction(library, "getuservalue", &DebugLibrary::getUserValue,
                        runtime::LuaVersion::Lua52, runtime::LuaVersion::Lua53,
                        HostCapability::DebugInspection);

    context.addFunction(library, "setuservalue", &DebugLibrary::setUserValue,
                        runtime::LuaVersion::Lua52, runtime::LuaVersion::Lua53,
                        HostCapability::DebugInspection);

    context.addFunction(library, "getiuservalue", &DebugLibrary::getIUserValue,
                        runtime::LuaVersion::Lua54, runtime::LuaVersion::Lua55,
                        HostCapability::DebugInspection);

    context.addFunction(library, "setiuservalue", &DebugLibrary::setIUserValue,
                        runtime::LuaVersion::Lua54, runtime::LuaVersion::Lua55,
                        HostCapability::DebugInspection);

    context.installModule("debug", library);
}

runtime::TablePtr DebugLibrary::getRawMetatable(const LibraryContext& context, const Value& value)
{
    if (const runtime::TablePtr table = value.asTable()) {
        return table->metatable;
    }

    if (const runtime::UserdataPtr userdata = value.asUserdata()) {
        return userdata->metatable;
    }

    return context.interpreter().typeMetatable(value.type());
}

bool DebugLibrary::installRawMetatable(const LibraryContext& context, const Value& value,
                                       runtime::TablePtr metatable)
{
    if (const runtime::TablePtr table = value.asTable()) {
        table->setMetatable(std::move(metatable), context.version());
        return true;
    }

    if (const runtime::UserdataPtr userdata = value.asUserdata()) {
        userdata->setMetatable(std::move(metatable), context.version());
        return true;
    }

    return context.interpreter().setTypeMetatable(value.type(), std::move(metatable));
}

std::vector<Value> DebugLibrary::getMetatable(const LibraryContext&  context,
                                              std::span<const Value> args)
{
    const runtime::TablePtr metatable =
        getRawMetatable(context, lib::argument(args, 0, "debug.getmetatable"));

    return {metatable ? Value(metatable) : Value::nil()};
}

std::vector<Value> DebugLibrary::setMetatable(const LibraryContext&  context,
                                              std::span<const Value> args)
{
    const Value& object = lib::argument(args, 0, "debug.setmetatable");
    const Value& value = lib::argument(args, 1, "debug.setmetatable");

    runtime::TablePtr newMetatable;

    if (!value.isNil()) {
        newMetatable = value.asTable();

        if (!newMetatable) {
            throw std::runtime_error("debug.setmetatable: table or nil expected");
        }
    }

    const runtime::TablePtr oldMetatable = getRawMetatable(context, object);

    if (!installRawMetatable(context, object, std::move(newMetatable))) {
        throw std::runtime_error("debug.setmetatable: invalid value type");
    }

    return {oldMetatable ? Value(oldMetatable) : Value::nil()};
}

std::vector<Value> DebugLibrary::traceback(const LibraryContext&  context,
                                           std::span<const Value> args)
{
    std::string message;

    if (!args.empty() && !args[0].isNil()) {
        message = lib::valueString(args[0], context.version());
    }

    const std::int64_t level =
        args.size() > 1U ? lib::requireInteger(args, 1, context.version(), "debug.traceback") : 1;

    std::ostringstream stream;

    if (!message.empty()) {
        stream << message << '\n';
    }

    stream << "stack traceback:";

    const std::span<const std::string> stack = context.interpreter().currentCallStack();

    const std::size_t skip =
        level <= 0 ? 0U : std::min<std::size_t>(static_cast<std::size_t>(level), stack.size());

    for (std::size_t index = stack.size(); index > skip; --index) {
        stream << "\n\t" << stack[index - 1U];
    }

    return {Value(stream.str())};
}

std::vector<Value> DebugLibrary::getRegistry(const runtime::TablePtr& registry,
                                             std::span<const Value>)
{
    return {Value(registry)};
}

std::vector<Value> DebugLibrary::getInfo(const LibraryContext& context, std::span<const Value> args)
{
    const Value& target = lib::argument(args, 0, "debug.getinfo");

    runtime::TablePtr information = context.createTable();

    std::string functionName = "?";
    std::string what         = "C";

    if (const runtime::ClosurePtr closure = target.asClosure()) {
        if (closure->prototype) {
            functionName =
                closure->prototype->debugName.empty() ? "?" : closure->prototype->debugName;

            what = "Lua";

            (void)information->rawSet(Value("nparams"), Value(static_cast<std::int64_t>(
                                                            closure->prototype->parameterCount)));

            (void)information->rawSet(Value("isvararg"), Value(closure->prototype->isVararg));

            (void)information->rawSet(Value("nups"),
                                      Value(static_cast<std::int64_t>(closure->upvalues.size())));
        }
    } else if (const runtime::NativeFunctionPtr native = target.asNativeFunction()) {
        functionName = native->name;
    } else {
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

    return {Value(std::move(information))};
}

std::vector<Value> DebugLibrary::getUserValue(std::span<const Value> args)
{
    const runtime::UserdataPtr userdata = lib::argument(args, 0, "debug.getuservalue").asUserdata();

    if (!userdata) {
        throw std::runtime_error("debug.getuservalue: userdata expected");
    }

    const std::int64_t index =
        args.size() > 1U
            ? lib::requireInteger(args, 1, runtime::LuaVersion::Lua55, "debug.getuservalue")
            : 1;

    if (index < 1 || static_cast<std::size_t>(index) > userdata->userValues.size()) {
        return {Value::nil()};
    }

    return {userdata->userValues[static_cast<std::size_t>(index - 1)]};
}

std::vector<Value> DebugLibrary::setUserValue(std::span<const Value> args)
{
    const runtime::UserdataPtr userdata = lib::argument(args, 0, "debug.setuservalue").asUserdata();

    if (!userdata) {
        throw std::runtime_error("debug.setuservalue: userdata expected");
    }

    const Value& value = lib::argument(args, 1, "debug.setuservalue");

    const std::int64_t index =
        args.size() > 2U
            ? lib::requireInteger(args, 2, runtime::LuaVersion::Lua55, "debug.setuservalue")
            : 1;

    if (index < 1 || index > 100) {
        throw std::runtime_error("debug.setuservalue: invalid user value index");
    }

    if (userdata->userValues.size() < static_cast<std::size_t>(index)) {
        userdata->userValues.resize(static_cast<std::size_t>(index));
    }

    userdata->userValues[static_cast<std::size_t>(index - 1)] = value;

    return {args[0]};
}

std::vector<Value> DebugLibrary::getIUserValue(std::span<const Value> args)
{
    const runtime::UserdataPtr userdata =
        lib::argument(args, 0, "debug.getiuservalue").asUserdata();

    if (!userdata) {
        throw std::runtime_error("debug.getiuservalue: userdata expected");
    }

    const std::int64_t index =
        lib::requireInteger(args, 1, runtime::LuaVersion::Lua55, "debug.getiuservalue");

    if (index < 1 || static_cast<std::size_t>(index) > userdata->userValues.size()) {
        return {Value::nil(), Value(false)};
    }

    return {userdata->userValues[static_cast<std::size_t>(index - 1)], Value(true)};
}

std::vector<Value> DebugLibrary::setIUserValue(std::span<const Value> args)
{
    const runtime::UserdataPtr userdata =
        lib::argument(args, 0, "debug.setiuservalue").asUserdata();

    if (!userdata) {
        throw std::runtime_error("debug.setiuservalue: userdata expected");
    }

    const Value& value = lib::argument(args, 1, "debug.setiuservalue");

    const std::int64_t index =
        lib::requireInteger(args, 2, runtime::LuaVersion::Lua55, "debug.setiuservalue");

    if (index < 1 || index > 100) {
        throw std::runtime_error("debug.setiuservalue: invalid index");
    }

    if (userdata->userValues.size() < static_cast<std::size_t>(index)) {
        userdata->userValues.resize(static_cast<std::size_t>(index));
    }

    userdata->userValues[static_cast<std::size_t>(index - 1)] = value;

    return {args[0]};
}
} // namespace lunara::libraries::internal

namespace lunara::libraries {
void installDebugLibrary(LibraryContext& context)
{
    internal::DebugLibrary::install(context);
}
} // namespace lunara::libraries
