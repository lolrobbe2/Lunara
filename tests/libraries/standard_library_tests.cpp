#include <catch2/catch_test_macros.hpp>

#include <libraries/library_api.hpp>
#include <vm/interpreter.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

using namespace lunara;

namespace
{
    [[nodiscard]] runtime::Value callGlobal(vm::BytecodeInterpreter& interpreter,
        const std::string& name, std::span<const runtime::Value> arguments = {})
    {
        const vm::NativeCallResult result = interpreter.call(interpreter.getGlobal(name), arguments);
        REQUIRE(result.succeeded());
        REQUIRE_FALSE(result.values.empty());
        return result.values.front();
    }

}

TEST_CASE("LuaApiProfile exposes versioned library availability", "[libraries][api-profile]")
{
    const libraries::LuaApiProfile lua50(runtime::LuaVersion::Lua50);
    REQUIRE(lua50.has("string", "gfind"));
    REQUIRE_FALSE(lua50.has("string", "gmatch"));
    REQUIRE(lua50.has("table", "foreach"));
    REQUIRE_FALSE(lua50.has("table", "pack"));
    REQUIRE_FALSE(lua50.has("utf8", "char"));
    REQUIRE_FALSE(lua50.has("package", "path"));

    const libraries::LuaApiProfile lua51(runtime::LuaVersion::Lua51);
    REQUIRE(lua51.has("string", "gmatch"));
    REQUIRE_FALSE(lua51.has("string", "gfind"));
    REQUIRE(lua51.has("table", "maxn"));
    REQUIRE_FALSE(lua51.has("table", "pack"));
    REQUIRE(lua51.has("package", "loaders"));
    REQUIRE_FALSE(lua51.has("package", "searchers"));

    const libraries::LuaApiProfile lua52(runtime::LuaVersion::Lua52);
    REQUIRE(lua52.has("table", "pack"));
    REQUIRE(lua52.has("package", "searchers"));
    REQUIRE(lua52.has("_G", "load"));
    REQUIRE_FALSE(lua52.has("string", "pack"));

    const libraries::LuaApiProfile lua53(runtime::LuaVersion::Lua53);
    REQUIRE(lua53.has("utf8", "char"));
    REQUIRE(lua53.has("string", "pack"));
    REQUIRE(lua53.has("math", "tointeger"));
    REQUIRE_FALSE(lua53.has("math", "pow"));

    const libraries::LuaApiProfile lua55(runtime::LuaVersion::Lua55);
    REQUIRE(lua55.has("table", "create"));
    REQUIRE(lua55.has("string", "packsize"));
    REQUIRE(lua55.has("debug", "getiuservalue"));
}

TEST_CASE("LuaApiProfile separates language version from host permissions", "[libraries][api-profile]")
{
    const libraries::LuaApiProfile restricted(runtime::LuaVersion::Lua55);
    REQUIRE(restricted.has("os", "execute"));
    REQUIRE_FALSE(restricted.enabled("os", "execute"));
    REQUIRE_FALSE(restricted.enabled("debug", "getinfo"));
    REQUIRE_FALSE(restricted.enabled("string", "dump"));

    const libraries::HostCapability capabilities = libraries::HostCapability::ProcessExecution
        | libraries::HostCapability::DebugInspection
        | libraries::HostCapability::BytecodeDump;
    const libraries::LuaApiProfile privileged(runtime::LuaVersion::Lua55, capabilities);
    REQUIRE(privileged.enabled("os", "execute"));
    REQUIRE(privileged.enabled("debug", "getinfo"));
    REQUIRE(privileged.enabled("string", "dump"));
}

TEST_CASE("Standard library installation is versioned", "[libraries][install]")
{
    for (const runtime::LuaVersion version : {
        runtime::LuaVersion::Lua50, runtime::LuaVersion::Lua51,
        runtime::LuaVersion::Lua52, runtime::LuaVersion::Lua53,
        runtime::LuaVersion::Lua54, runtime::LuaVersion::Lua55 })
    {
        vm::BytecodeInterpreter interpreter;
        libraries::StandardLibraryOptions options;
        options.capabilities = libraries::HostCapability::DebugInspection;
        const libraries::LibraryInstallReport report =
            libraries::installStandardLibraries(interpreter, version, options);
        REQUIRE_FALSE(report.installed.empty());
        REQUIRE_FALSE(interpreter.getGlobal("string").isNil());
        REQUIRE_FALSE(interpreter.getGlobal("table").isNil());
        REQUIRE_FALSE(interpreter.getGlobal("math").isNil());
        REQUIRE_FALSE(interpreter.getGlobal("debug").isNil());
        REQUIRE_FALSE(interpreter.getGlobal("_VERSION").isNil());
        if (runtime::isAtLeast(version, runtime::LuaVersion::Lua53))
        {
            REQUIRE_FALSE(interpreter.getGlobal("utf8").isNil());
        }
        else
        {
            REQUIRE(interpreter.getGlobal("utf8").isNil());
        }
    }
}

TEST_CASE("Base library installs load through the host compiler adapter", "[libraries][base]")
{
    vm::BytecodeInterpreter interpreter;
    libraries::StandardLibraryOptions options;
    options.capabilities = libraries::HostCapability::ChunkCompilation;
    options.chunkCompiler = [&interpreter](std::string_view source, std::string_view)
        -> std::optional<runtime::Value>
    {
        return interpreter.createNativeFunction("compiled test chunk",
            [text = std::string(source)](std::span<const runtime::Value>)
            {
                return std::vector<runtime::Value>{ runtime::Value(text) };
            });
    };
    const libraries::LibraryInstallReport report =
        libraries::installStandardLibraries(interpreter, runtime::LuaVersion::Lua55, options);
    REQUIRE_FALSE(report.installed.empty());

    const std::array<runtime::Value, 2> loadArguments = {
        runtime::Value("return 42"), runtime::Value("test-chunk") };
    const runtime::Value function = callGlobal(interpreter, "load", loadArguments);
    const vm::NativeCallResult execution = interpreter.call(function);
    REQUIRE(execution.succeeded());
    REQUIRE(std::get<std::string>(execution.values.front().storage()) == "return 42");
}

TEST_CASE("String pack and unpack round-trip supported formats", "[libraries][string][pack]")
{
    vm::BytecodeInterpreter interpreter;
    const libraries::LibraryInstallReport report =
        libraries::installStandardLibraries(interpreter, runtime::LuaVersion::Lua55);
    REQUIRE_FALSE(report.installed.empty());

    const runtime::TablePtr stringLibrary = interpreter.getGlobal("string").asTable();
    REQUIRE(stringLibrary != nullptr);
    const runtime::Value pack = stringLibrary->rawGet(runtime::Value("pack"));
    const runtime::Value unpack = stringLibrary->rawGet(runtime::Value("unpack"));
    const runtime::Value packsize = stringLibrary->rawGet(runtime::Value("packsize"));

    const std::array<runtime::Value, 3> values = {
        runtime::Value("<i[4]z"), runtime::Value(std::int64_t{-123456}), runtime::Value("hello") };
    const vm::NativeCallResult packed = interpreter.call(pack, values);
    REQUIRE(packed.succeeded());
    REQUIRE(packed.values.front().isString());

    const std::array<runtime::Value, 2> unpackArguments = {
        runtime::Value("<i[4]z"), packed.values.front() };
    const vm::NativeCallResult unpacked = interpreter.call(unpack, unpackArguments);
    REQUIRE(unpacked.succeeded());
    REQUIRE(std::get<std::int64_t>(unpacked.values[0].storage()) == -123456);
    REQUIRE(std::get<std::string>(unpacked.values[1].storage()) == "hello");
    REQUIRE(std::get<std::int64_t>(unpacked.values[2].storage())
        == static_cast<std::int64_t>(std::get<std::string>(packed.values.front().storage()).size() + 1U));

    const std::array<runtime::Value, 1> sizeArguments = { runtime::Value("<i[4]f") };
    const vm::NativeCallResult size = interpreter.call(packsize, sizeArguments);
    REQUIRE(size.succeeded());
    REQUIRE(std::get<std::int64_t>(size.values.front().storage()) == 8);
}

TEST_CASE("Package preload searcher participates in require", "[libraries][package]")
{
    vm::BytecodeInterpreter interpreter;
    const libraries::LibraryInstallReport report =
        libraries::installStandardLibraries(interpreter, runtime::LuaVersion::Lua55);
    REQUIRE_FALSE(report.installed.empty());
    const runtime::TablePtr package = interpreter.getGlobal("package").asTable();
    REQUIRE(package != nullptr);
    const runtime::TablePtr preload = package->rawGet(runtime::Value("preload")).asTable();
    REQUIRE(preload != nullptr);
    const runtime::Value loader = interpreter.createNativeFunction("preloaded module",
        [](std::span<const runtime::Value>)
        {
            return std::vector<runtime::Value>{ runtime::Value("module value") };
        });
    REQUIRE(preload->rawSet(runtime::Value("sample"), loader));
    const std::array<runtime::Value, 1> requireArguments = { runtime::Value("sample") };
    const runtime::Value result = callGlobal(interpreter, "require", requireArguments);
    REQUIRE(std::get<std::string>(result.storage()) == "module value");
}

TEST_CASE("Installed fields agree with the unified versioned API catalogue", "[libraries][api-profile][conformance]")
{
    const libraries::HostCapability allCapabilities = static_cast<libraries::HostCapability>(0x7FFU);
    for (const runtime::LuaVersion version : {
        runtime::LuaVersion::Lua50, runtime::LuaVersion::Lua51,
        runtime::LuaVersion::Lua52, runtime::LuaVersion::Lua53,
        runtime::LuaVersion::Lua54, runtime::LuaVersion::Lua55 })
    {
        vm::BytecodeInterpreter interpreter;
        libraries::StandardLibraryOptions options;
        options.capabilities = allCapabilities;
        options.chunkCompiler = [&interpreter](std::string_view, std::string_view)
            -> std::optional<runtime::Value>
        {
            return interpreter.createNativeFunction("stub chunk", [](std::span<const runtime::Value>)
            {
                return std::vector<runtime::Value>{};
            });
        };
        options.sourceReader = [](std::string_view) -> std::optional<std::string>
        {
            return std::string{};
        };
        options.dynamicLibraryLoader = [&interpreter](std::string_view, std::string_view)
            -> std::optional<runtime::Value>
        {
            return interpreter.createNativeFunction("stub dynamic symbol", [](std::span<const runtime::Value>)
            {
                return std::vector<runtime::Value>{};
            });
        };
        options.bytecodeDumper = [](const runtime::ClosurePtr&, bool) -> std::optional<std::string>
        {
            return std::string("bytecode");
        };
        options.localeHandler = [](std::string_view, std::string_view) -> std::optional<std::string>
        {
            return std::string("C");
        };

        (void)libraries::installStandardLibraries(interpreter, version, std::move(options));
        for (const libraries::ApiEntry& entry : libraries::apiCatalog())
        {
            const libraries::LuaApiProfile profile(version, allCapabilities);
            if (!profile.has(entry.library, entry.name))
            {
                continue;
            }
            if (entry.library == "file")
            {
                continue;
            }
            const runtime::Value container = entry.library == "_G" || entry.library == "globals"
                ? runtime::Value(interpreter.globalEnvironment())
                : interpreter.getGlobal(std::string(entry.library));
            REQUIRE(container.isTable());
            REQUIRE_FALSE(container.asTable()->rawGet(runtime::Value(std::string(entry.name))).isNil());
        }
    }
}

TEST_CASE("Package source searcher uses the versioned sandbox adapters", "[libraries][package][sandbox]")
{
    vm::BytecodeInterpreter interpreter;
    libraries::StandardLibraryOptions options;
    options.capabilities = libraries::HostCapability::FileRead
        | libraries::HostCapability::ChunkCompilation;
    options.sourceReader = [](std::string_view path) -> std::optional<std::string>
    {
        if (path == "sample.lua") return std::string("return 'loaded from source'");
        return std::nullopt;
    };
    options.chunkCompiler = [&interpreter](std::string_view source, std::string_view)
        -> std::optional<runtime::Value>
    {
        return interpreter.createNativeFunction("source module", [text = std::string(source)](
            std::span<const runtime::Value>)
        {
            return std::vector<runtime::Value>{ runtime::Value(text) };
        });
    };
    (void)libraries::installStandardLibraries(interpreter, runtime::LuaVersion::Lua55,
        std::move(options));
    const runtime::TablePtr package = interpreter.getGlobal("package").asTable();
    REQUIRE(package != nullptr);
    REQUIRE(package->rawSet(runtime::Value("path"), runtime::Value("?.lua")));

    const std::array<runtime::Value, 1> requireArguments = { runtime::Value("sample") };
    const runtime::Value result = callGlobal(interpreter, "require", requireArguments);
    REQUIRE(std::get<std::string>(result.storage()) == "return 'loaded from source'");
}

TEST_CASE("io.lines uses the configured input provider without file permissions", "[libraries][io]")
{
    vm::BytecodeInterpreter interpreter;
    auto lines = std::make_shared<std::vector<std::string>>(
        std::initializer_list<std::string>{ "first", "second" });
    auto index = std::make_shared<std::size_t>(0U);
    libraries::StandardLibraryOptions options;
    options.input = [lines, index]() -> std::optional<std::string>
    {
        if (*index >= lines->size()) return std::nullopt;
        return (*lines)[(*index)++];
    };
    (void)libraries::installStandardLibraries(interpreter, runtime::LuaVersion::Lua55,
        std::move(options));

    const runtime::TablePtr io = interpreter.getGlobal("io").asTable();
    REQUIRE(io != nullptr);
    const vm::NativeCallResult iteratorResult = interpreter.call(io->rawGet(runtime::Value("lines")));
    REQUIRE(iteratorResult.succeeded());
    const runtime::Value iterator = iteratorResult.values.front();
    const vm::NativeCallResult first = interpreter.call(iterator);
    const vm::NativeCallResult second = interpreter.call(iterator);
    const vm::NativeCallResult end = interpreter.call(iterator);
    REQUIRE(first.succeeded());
    REQUIRE(second.succeeded());
    REQUIRE(end.succeeded());
    REQUIRE(std::get<std::string>(first.values.front().storage()) == "first");
    REQUIRE(std::get<std::string>(second.values.front().storage()) == "second");
    REQUIRE(end.values.front().isNil());
}

TEST_CASE("loadfile rejects binary-only modes and supports the configured stdin adapter", "[libraries][base]")
{
    vm::BytecodeInterpreter interpreter;
    libraries::StandardLibraryOptions options;
    options.capabilities = libraries::HostCapability::ChunkCompilation
        | libraries::HostCapability::FileRead;
    auto lineIndex = std::make_shared<std::size_t>(0U);
    options.input = [lineIndex]() -> std::optional<std::string>
    {
        if (*lineIndex == 0U)
        {
            ++(*lineIndex);
            return std::string("return 7");
        }
        return std::nullopt;
    };
    options.chunkCompiler = [&interpreter](std::string_view source, std::string_view chunkName)
        -> std::optional<runtime::Value>
    {
        REQUIRE(chunkName == "=stdin");
        return interpreter.createNativeFunction("stdin chunk", [text = std::string(source)](
            std::span<const runtime::Value>)
        {
            return std::vector<runtime::Value>{ runtime::Value(text) };
        });
    };
    (void)libraries::installStandardLibraries(interpreter, runtime::LuaVersion::Lua55,
        std::move(options));

    const runtime::TablePtr globals = interpreter.globalEnvironment();
    const std::array<runtime::Value, 2> invalidMode = { runtime::Value("sample.lua"), runtime::Value("b") };
    const vm::NativeCallResult rejected = interpreter.call(globals->rawGet(runtime::Value("loadfile")), invalidMode);
    REQUIRE(rejected.succeeded());
    REQUIRE(rejected.values.front().isNil());

    const vm::NativeCallResult loaded = interpreter.call(globals->rawGet(runtime::Value("loadfile")));
    REQUIRE(loaded.succeeded());
    REQUIRE((loaded.values.front().isClosure() || loaded.values.front().isNativeFunction()));
    const vm::NativeCallResult executed = interpreter.call(loaded.values.front());
    REQUIRE(executed.succeeded());
    REQUIRE(std::get<std::string>(executed.values.front().storage()) == "return 7\n");
}

TEST_CASE("string.pack applies maximum alignment to explicit integer widths", "[libraries][string][pack]")
{
    vm::BytecodeInterpreter interpreter;
    (void)libraries::installStandardLibraries(interpreter, runtime::LuaVersion::Lua55);
    const runtime::TablePtr stringLibrary = interpreter.getGlobal("string").asTable();
    REQUIRE(stringLibrary != nullptr);
    const runtime::Value packsize = stringLibrary->rawGet(runtime::Value("packsize"));
    const std::array<runtime::Value, 1> format = { runtime::Value("!8bi[2]") };
    const vm::NativeCallResult result = interpreter.call(packsize, format);
    REQUIRE(result.succeeded());
    REQUIRE(std::get<std::int64_t>(result.values.front().storage()) == 4);
}

TEST_CASE("Base conversion and raw access use the selected runtime version", "[libraries][base]")
{
    vm::BytecodeInterpreter interpreter;
    (void)libraries::installStandardLibraries(interpreter, runtime::LuaVersion::Lua55);

    const std::array<runtime::Value, 1> typeArguments = { runtime::Value(std::int64_t{ 7 }) };
    REQUIRE(std::get<std::string>(callGlobal(interpreter, "type", typeArguments).storage()) == "number");

    const std::array<runtime::Value, 1> numberArguments = { runtime::Value("0x2A") };
    const runtime::Value converted = callGlobal(interpreter, "tonumber", numberArguments);
    REQUIRE(converted.isInteger());
    REQUIRE(std::get<std::int64_t>(converted.storage()) == 42);

    const runtime::TablePtr table = interpreter.createTable();
    const std::array<runtime::Value, 3> rawSetArguments = {
        runtime::Value(table), runtime::Value("answer"), runtime::Value(std::int64_t{ 42 }) };
    const vm::NativeCallResult setResult = interpreter.call(interpreter.getGlobal("rawset"), rawSetArguments);
    REQUIRE(setResult.succeeded());
    const std::array<runtime::Value, 2> rawGetArguments = {
        runtime::Value(table), runtime::Value("answer") };
    REQUIRE(std::get<std::int64_t>(callGlobal(interpreter, "rawget", rawGetArguments).storage()) == 42);
}

TEST_CASE("Table pack, unpack and move preserve multiple values", "[libraries][table]")
{
    vm::BytecodeInterpreter interpreter;
    (void)libraries::installStandardLibraries(interpreter, runtime::LuaVersion::Lua55);
    const runtime::TablePtr tableLibrary = interpreter.getGlobal("table").asTable();
    REQUIRE(tableLibrary != nullptr);

    const std::array<runtime::Value, 3> packArguments = {
        runtime::Value(std::int64_t{ 10 }), runtime::Value::nil(), runtime::Value(std::int64_t{ 30 }) };
    const vm::NativeCallResult packed = interpreter.call(tableLibrary->rawGet(runtime::Value("pack")), packArguments);
    REQUIRE(packed.succeeded());
    const runtime::TablePtr table = packed.values.front().asTable();
    REQUIRE(table != nullptr);
    REQUIRE(std::get<std::int64_t>(table->rawGet(runtime::Value("n")).storage()) == 3);

    const std::array<runtime::Value, 4> unpackArguments = {
        runtime::Value(table), runtime::Value(std::int64_t{ 1 }), runtime::Value(std::int64_t{ 3 }), runtime::Value::nil() };
    const vm::NativeCallResult unpacked = interpreter.call(tableLibrary->rawGet(runtime::Value("unpack")), unpackArguments);
    REQUIRE(unpacked.succeeded());
    REQUIRE(unpacked.values.size() == 3);
    REQUIRE(unpacked.values[1].isNil());

    const runtime::TablePtr destination = interpreter.createTable();
    (void)destination->rawSet(runtime::Value(std::int64_t{ 1 }), runtime::Value("a"));
    (void)destination->rawSet(runtime::Value(std::int64_t{ 2 }), runtime::Value("b"));
    const std::array<runtime::Value, 5> moveArguments = {
        runtime::Value(destination), runtime::Value(std::int64_t{ 1 }),
        runtime::Value(std::int64_t{ 2 }), runtime::Value(std::int64_t{ 2 }), runtime::Value(destination) };
    const vm::NativeCallResult moved = interpreter.call(tableLibrary->rawGet(runtime::Value("move")), moveArguments);
    REQUIRE(moved.succeeded());
    REQUIRE(std::get<std::string>(destination->rawGet(runtime::Value(std::int64_t{ 2 })).storage()) == "a");
    REQUIRE(std::get<std::string>(destination->rawGet(runtime::Value(std::int64_t{ 3 })).storage()) == "b");
}

TEST_CASE("String and math helpers are installed as versioned modules", "[libraries][string][math]")
{
    vm::BytecodeInterpreter interpreter;
    (void)libraries::installStandardLibraries(interpreter, runtime::LuaVersion::Lua55);
    const runtime::TablePtr stringLibrary = interpreter.getGlobal("string").asTable();
    const runtime::TablePtr mathLibrary = interpreter.getGlobal("math").asTable();
    REQUIRE(stringLibrary != nullptr);
    REQUIRE(mathLibrary != nullptr);

    const std::array<runtime::Value, 3> subArguments = {
        runtime::Value("Lunara"), runtime::Value(std::int64_t{ 2 }), runtime::Value(std::int64_t{ 4 }) };
    const vm::NativeCallResult substring = interpreter.call(stringLibrary->rawGet(runtime::Value("sub")), subArguments);
    REQUIRE(substring.succeeded());
    REQUIRE(std::get<std::string>(substring.values.front().storage()) == "una");

    const std::array<runtime::Value, 1> toIntegerArguments = { runtime::Value(12.0) };
    const vm::NativeCallResult integer = interpreter.call(mathLibrary->rawGet(runtime::Value("tointeger")), toIntegerArguments);
    REQUIRE(integer.succeeded());
    REQUIRE(integer.values.front().isInteger());
    REQUIRE(std::get<std::int64_t>(integer.values.front().storage()) == 12);
}

TEST_CASE("UTF-8 library is available only in Lua 5.3 and later", "[libraries][utf8]")
{
    vm::BytecodeInterpreter oldInterpreter;
    (void)libraries::installStandardLibraries(oldInterpreter, runtime::LuaVersion::Lua52);
    REQUIRE(oldInterpreter.getGlobal("utf8").isNil());

    vm::BytecodeInterpreter interpreter;
    (void)libraries::installStandardLibraries(interpreter, runtime::LuaVersion::Lua55);
    const runtime::TablePtr utf8 = interpreter.getGlobal("utf8").asTable();
    REQUIRE(utf8 != nullptr);
    const std::array<runtime::Value, 1> arguments = { runtime::Value(std::string("a\xCE\xBB")) };
    const vm::NativeCallResult length = interpreter.call(utf8->rawGet(runtime::Value("len")), arguments);
    REQUIRE(length.succeeded());
    REQUIRE(std::get<std::int64_t>(length.values.front().storage()) == 2);
}

TEST_CASE("OS process execution is delegated to the configured host adapter", "[libraries][os][security]")
{
    vm::BytecodeInterpreter restrictedInterpreter;
    (void)libraries::installStandardLibraries(restrictedInterpreter, runtime::LuaVersion::Lua55);
    const runtime::TablePtr restrictedOs = restrictedInterpreter.getGlobal("os").asTable();
    REQUIRE(restrictedOs != nullptr);
    const std::array<runtime::Value, 1> command = { runtime::Value("not-executed-by-lunara") };
    const vm::NativeCallResult denied = restrictedInterpreter.call(restrictedOs->rawGet(runtime::Value("execute")), command);
    REQUIRE_FALSE(denied.succeeded());

    vm::BytecodeInterpreter allowedInterpreter;
    libraries::StandardLibraryOptions options;
    options.capabilities = libraries::HostCapability::ProcessExecution;
    bool callbackInvoked = false;
    options.processExecutor = [&callbackInvoked](std::string_view received) -> std::optional<int>
    {
        callbackInvoked = received == "host-command";
        return 0;
    };
    (void)libraries::installStandardLibraries(allowedInterpreter, runtime::LuaVersion::Lua55,
        std::move(options));
    const runtime::TablePtr allowedOs = allowedInterpreter.getGlobal("os").asTable();
    const std::array<runtime::Value, 1> hostCommand = { runtime::Value("host-command") };
    const vm::NativeCallResult executed = allowedInterpreter.call(allowedOs->rawGet(runtime::Value("execute")), hostCommand);
    REQUIRE(executed.succeeded());
    REQUIRE(callbackInvoked);
    REQUIRE(executed.values.size() == 3);
}
