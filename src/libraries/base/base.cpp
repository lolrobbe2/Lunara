
#include <libraries/base/base.hpp>
#include <libraries/library_internal.hpp>
#include <runtime/metamethods.hpp>

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace lunara::libraries::internal {
namespace detail = ::lunara::libraries::detail;

namespace {
using runtime::LuaVersion;
using runtime::Value;

[[nodiscard]] std::string toLuaString(const LibraryContext& context, const Value& value)
{
    if (value.isString() || value.isNumber()) {
        return detail::valueString(value, context.version());
    }

    const runtime::TablePtr metatable = context.interpreter().metatableFor(value);

    if (metatable) {
        const Value handler = metatable->rawGet(Value("__tostring"));

        if (!handler.isNil()) {
            const std::vector<Value> arguments{value};

            const vm::NativeCallResult result = context.interpreter().call(handler, arguments);

            if (!result.succeeded()) {
                throw std::runtime_error(result.error->message);
            }

            if (result.values.empty() || !result.values.front().isString()) {
                throw std::runtime_error("'__tostring' must return a string");
            }

            return std::get<std::string>(result.values.front().storage());
        }
    }

    return runtime::valueToString(value);
}

[[nodiscard]] Value keyValue(const runtime::TableKey& key)
{
    return std::visit([](const auto& value) -> Value { return Value(value); }, key.storage);
}

[[nodiscard]] std::vector<Value> nextValues(const runtime::TablePtr& table, const Value& previous)
{
    auto iterator = table->entries.begin();

    if (!previous.isNil()) {
        const std::optional<runtime::TableKey> key = runtime::TableKey::fromValue(previous);

        if (!key.has_value()) {
            throw std::runtime_error("invalid key to 'next'");
        }

        const auto found = table->entries.find(*key);

        if (found == table->entries.end()) {
            throw std::runtime_error("invalid key to 'next'");
        }

        iterator = std::next(found);
    }

    if (iterator == table->entries.end()) {
        return {Value::nil()};
    }

    return {keyValue(iterator->first), iterator->second};
}

[[nodiscard]] bool pathWithin(const std::filesystem::path& root,
                              const std::filesystem::path& candidate)
{
    auto rootIterator      = root.begin();
    auto candidateIterator = candidate.begin();

    for (; rootIterator != root.end(); ++rootIterator, ++candidateIterator) {
        if (candidateIterator == candidate.end() || *candidateIterator != *rootIterator) {
            return false;
        }
    }

    return true;
}

[[nodiscard]] std::optional<std::string> readSource(const LibraryContext& context,
                                                    std::string_view      requested)
{
    if (!context.has(HostCapability::FileRead)) {
        return std::nullopt;
    }

    if (context.options().sourceReader) {
        return context.options().sourceReader(requested);
    }

    std::error_code error;

    const std::filesystem::path root =
        std::filesystem::weakly_canonical(context.options().fileRoot, error);

    if (error) {
        return std::nullopt;
    }

    std::filesystem::path candidate(requested);

    if (candidate.is_relative()) {
        candidate = root / candidate;
    }

    const std::filesystem::path canonical = std::filesystem::canonical(candidate, error);

    if (error || !pathWithin(root, canonical)) {
        return std::nullopt;
    }

    std::ifstream input(canonical, std::ios::binary);

    if (!input) {
        return std::nullopt;
    }

    std::string contents{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>{}};

    if (contents.size() > context.options().maximumStringBytes) {
        return std::nullopt;
    }

    return contents;
}

[[nodiscard]] std::optional<Value>
compileSource(const LibraryContext& context, std::string_view source, std::string_view chunkName)
{
    if (!context.has(HostCapability::ChunkCompilation) || !context.options().chunkCompiler) {
        return std::nullopt;
    }

    return context.options().chunkCompiler(source, chunkName);
}

[[nodiscard]] std::optional<std::string> readDefaultInput(const LibraryContext& context)
{
    if (!context.options().input) {
        return std::nullopt;
    }

    std::string source;

    while (const std::optional<std::string> line = context.options().input()) {
        const std::size_t maximumBytes = context.options().maximumStringBytes;

        if (source.size() >= maximumBytes || line->size() > maximumBytes - source.size() - 1U) {
            return std::nullopt;
        }

        source += *line;
        source.push_back('\n');
    }

    return source;
}

[[nodiscard]] bool textOnlyMode(std::span<const Value> args, std::size_t index,
                                std::string_view function)
{
    if (args.size() <= index || args[index].isNil()) {
        return true;
    }

    const std::string mode = detail::requireString(args, index, function);

    return mode.find('t') != std::string::npos && mode.find_first_not_of("bt") == std::string::npos;
}

[[nodiscard]] std::vector<Value> loadFailure(std::string message)
{
    return {Value::nil(), Value(std::move(message))};
}
} // namespace

// -------------------------------------------------------------------------
// Registration
// -------------------------------------------------------------------------

void BaseLibrary::install(LibraryContext& context)
{
    const LuaVersion version = context.version();

    context.addGlobalFunction("type", &BaseLibrary::getType);

    context.addGlobalFunction("tostring", std::bind_front(&BaseLibrary::toString, context));

    context.addGlobalFunction("tonumber", std::bind_front(&BaseLibrary::toNumber, context));

    context.addGlobalFunction("assert", &BaseLibrary::assertValue);

    context.addGlobalFunction("error", &BaseLibrary::raiseError);

    const runtime::NativeCallback loadFromString =
        std::bind_front(&BaseLibrary::loadFromString, context);

    context.addGlobalFunction("loadstring", loadFromString, LuaVersion::Lua50, LuaVersion::Lua51);

    context.addGlobalFunction("load", loadFromString, LuaVersion::Lua52);

    context.addGlobalFunction("loadfile", std::bind_front(&BaseLibrary::loadFile, context));

    context.addGlobalFunction("dofile", std::bind_front(&BaseLibrary::doFile, context));

    context.addGlobalFunction("select", &BaseLibrary::select, LuaVersion::Lua51);

    context.addGlobalFunction("rawequal", &BaseLibrary::rawEqual);

    context.addGlobalFunction("rawget", &BaseLibrary::rawGet);

    context.addGlobalFunction("rawset", &BaseLibrary::rawSet);

    context.addGlobalFunction("rawlen", &BaseLibrary::rawLength, LuaVersion::Lua52);

    context.addGlobalFunction("getmetatable", std::bind_front(&BaseLibrary::getMetatable, context));

    context.addGlobalFunction("setmetatable", std::bind_front(&BaseLibrary::setMetatable, context));

    const Value nextFunction = context.makeFunction("next", &BaseLibrary::next);

    (void)context.interpreter().setGlobal("next", nextFunction);

    context.addGlobalFunction("pairs", std::bind_front(&BaseLibrary::pairs, context, nextFunction));

    context.addGlobalFunction("ipairs", std::bind_front(&BaseLibrary::ipairs, context),
                              LuaVersion::Lua50);

    context.addGlobalFunction("pcall", std::bind_front(&BaseLibrary::protectedCall, context));

    context.addGlobalFunction("xpcall",
                              std::bind_front(&BaseLibrary::protectedCallWithHandler, context));

    context.addGlobalFunction("print", std::bind_front(&BaseLibrary::print, context));

    context.addGlobalFunction("collectgarbage",
                              std::bind_front(&BaseLibrary::collectGarbage, context));

    if (runtime::isAtLeast(version, LuaVersion::Lua54)) {
        context.addGlobalFunction("warn", std::bind_front(&BaseLibrary::warn, context),
                                  LuaVersion::Lua54);
    }

    if (runtime::isAtLeast(version, LuaVersion::Lua52)) {
        // _ENV is a language-level lexical environment; _G remains the persistent global table.
        (void)context.interpreter().setGlobal("_G",
                                              Value(context.interpreter().globalEnvironment()));
    }

    if (runtime::isAtLeast(version, LuaVersion::Lua50) &&
        !runtime::isAtLeast(version, LuaVersion::Lua52)) {
        context.addGlobalFunction("unpack", std::bind_front(&BaseLibrary::unpack, context),
                                  LuaVersion::Lua50, LuaVersion::Lua51);
    }
}

// -------------------------------------------------------------------------
// type
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::getType(std::span<const Value> args)
{
    const Value& value = detail::argument(args, 0, "type");

    return {Value(runtime::valueTypeName(value.type()))};
}

// -------------------------------------------------------------------------
// tostring
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::toString(const LibraryContext& context, std::span<const Value> args)
{
    return {Value(toLuaString(context, detail::argument(args, 0, "tostring")))};
}

// -------------------------------------------------------------------------
// tonumber
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::toNumber(const LibraryContext& context, std::span<const Value> args)
{
    const LuaVersion version = context.version();

    if (args.empty()) {
        throw std::runtime_error("tonumber: value expected");
    }

    const Value& value = args[0];

    if (value.isNumber()) {
        return {runtime::NumericSemantics(version).normalize(value)};
    }

    if (!value.isString()) {
        return {Value::nil()};
    }

    const std::string& text = std::get<std::string>(value.storage());

    if (args.size() >= 2U && !args[1].isNil()) {
        const std::int64_t base = detail::requireInteger(args, 1, version, "tonumber");

        if (base < 2 || base > 36) {
            throw std::runtime_error("tonumber: base out of range");
        }

        std::string_view input(text);

        while (!input.empty() && (input.front() == ' ' || input.front() == '\t' ||
                                  input.front() == '\n' || input.front() == '\r')) {
            input.remove_prefix(1U);
        }

        while (!input.empty() && (input.back() == ' ' || input.back() == '\t' ||
                                  input.back() == '\n' || input.back() == '\r')) {
            input.remove_suffix(1U);
        }

        bool negative = false;

        if (!input.empty() && (input.front() == '+' || input.front() == '-')) {
            negative = input.front() == '-';
            input.remove_prefix(1U);
        }

        std::uint64_t parsed = 0;

        const auto conversion = std::from_chars(input.data(), input.data() + input.size(), parsed,
                                                static_cast<int>(base));

        if (input.empty() || conversion.ec != std::errc{} ||
            conversion.ptr != input.data() + input.size()) {
            return {Value::nil()};
        }

        if (negative) {
            if (parsed > (std::uint64_t{1} << 63U)) {
                return {Value::nil()};
            }

            const std::int64_t signedValue = parsed == (std::uint64_t{1} << 63U)
                                                 ? std::numeric_limits<std::int64_t>::min()
                                                 : -static_cast<std::int64_t>(parsed);

            return {runtime::NumericSemantics(version).normalize(Value(signedValue))};
        }

        if (parsed > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
            return {Value::nil()};
        }

        return {
            runtime::NumericSemantics(version).normalize(Value(static_cast<std::int64_t>(parsed)))};
    }

    const runtime::NumericResult parsed = runtime::NumericSemantics(version).parseString(text);

    return {parsed ? parsed.value : Value::nil()};
}

// -------------------------------------------------------------------------
// assert
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::assertValue(std::span<const Value> args)
{
    if (args.empty() || !runtime::isTruthy(args.front())) {
        const std::string message =
            args.size() > 1U ? runtime::valueToString(args[1]) : "assertion failed!";

        throw std::runtime_error(message);
    }

    return std::vector<Value>(args.begin(), args.end());
}

// -------------------------------------------------------------------------
// error
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::raiseError(std::span<const Value> args)
{
    if (args.empty()) {
        throw std::runtime_error("nil");
    }

    throw std::runtime_error(runtime::valueToString(args.front()));
}

// -------------------------------------------------------------------------
// load / loadstring
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::loadFromString(const LibraryContext&  context,
                                               std::span<const Value> args)
{
    if (args.empty() || !args[0].isString()) {
        return loadFailure("load: string source expected (reader functions are not supported by "
                           "this embedding adapter)");
    }

    const std::string& source = std::get<std::string>(args[0].storage());

    if (source.size() > context.options().maximumStringBytes) {
        return loadFailure("load: source exceeds configured size limit");
    }

    const std::string chunkName =
        args.size() > 1U && !args[1].isNil() ? detail::requireString(args, 1, "load") : "=(load)";

    const bool modernLoad = runtime::isAtLeast(context.version(), LuaVersion::Lua52);

    const std::string mode = modernLoad && args.size() > 2U && !args[2].isNil()
                                 ? detail::requireString(args, 2, "load")
                                 : "bt";

    if (mode.find('t') == std::string::npos || mode.find_first_not_of("bt") != std::string::npos) {
        return loadFailure("load: this runtime adapter only accepts text chunks");
    }

    if (modernLoad && args.size() > 3U && !args[3].isNil()) {
        return loadFailure("load: custom environments are not supported by this adapter");
    }

    try {
        const std::optional<Value> function = compileSource(context, source, chunkName);

        if (!function.has_value()) {
            return loadFailure("load: chunk compilation is unavailable or failed");
        }

        if (!function->isClosure() && !function->isNativeFunction()) {
            return loadFailure("load: compiler callback did not return a function");
        }

        return {*function};
    } catch (const std::exception& exception) {
        return loadFailure(exception.what());
    }
}

// -------------------------------------------------------------------------
// loadfile
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::loadFile(const LibraryContext& context, std::span<const Value> args)
{
    const bool hasFilename = !args.empty() && !args[0].isNil();

    const std::string path =
        hasFilename ? detail::requireString(args, 0, "loadfile") : std::string("stdin");

    const std::string chunkName = hasFilename ? "@" + path : "=stdin";

    if (runtime::isAtLeast(context.version(), LuaVersion::Lua52)) {
        if (!textOnlyMode(args, 1U, "loadfile")) {
            return loadFailure("loadfile: this runtime adapter only accepts text chunks");
        }

        if (args.size() > 2U && !args[2].isNil()) {
            return loadFailure("loadfile: custom environments are not supported by this adapter");
        }
    }

    const std::optional<std::string> source =
        hasFilename ? readSource(context, path) : readDefaultInput(context);

    if (!source.has_value()) {
        return loadFailure(hasFilename ? "loadfile: cannot read '" + path + "'"
                                       : "loadfile: default input is unavailable");
    }

    try {
        const std::optional<Value> function = compileSource(context, *source, chunkName);

        if (!function.has_value()) {
            return loadFailure("loadfile: chunk compilation is unavailable or failed");
        }

        if (!function->isClosure() && !function->isNativeFunction()) {
            return loadFailure("loadfile: compiler callback did not return a function");
        }

        return {*function};
    } catch (const std::exception& exception) {
        return loadFailure(exception.what());
    }
}

// -------------------------------------------------------------------------
// dofile
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::doFile(const LibraryContext& context, std::span<const Value> args)
{
    const bool hasFilename = !args.empty() && !args[0].isNil();

    const std::string path =
        hasFilename ? detail::requireString(args, 0, "dofile") : std::string("stdin");

    const std::optional<std::string> source =
        hasFilename ? readSource(context, path) : readDefaultInput(context);

    if (!source.has_value()) {
        throw std::runtime_error(hasFilename ? "dofile: cannot read '" + path + "'"
                                             : "dofile: default input is unavailable");
    }

    const std::optional<Value> function =
        compileSource(context, *source, hasFilename ? "@" + path : "=stdin");

    if (!function.has_value()) {
        throw std::runtime_error("dofile: chunk compilation is unavailable or failed");
    }

    const vm::NativeCallResult result = context.interpreter().call(*function, {});

    if (!result.succeeded()) {
        throw std::runtime_error(result.error->message);
    }

    return result.values;
}

// -------------------------------------------------------------------------
// select
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::select(std::span<const Value> args)
{
    if (args.empty()) {
        throw std::runtime_error("select: index expected");
    }

    if (const std::string* selector = std::get_if<std::string>(&args[0].storage());
        selector != nullptr && *selector == "#") {
        return {Value(static_cast<std::int64_t>(args.size() - 1U))};
    }

    const std::int64_t index = detail::requireInteger(args, 0, LuaVersion::Lua55, "select");

    const std::int64_t count = static_cast<std::int64_t>(args.size() - 1U);

    std::int64_t first = index < 0 ? count + index + 1 : index;

    if (first < 1) {
        first = 1;
    }

    if (first > count + 1) {
        throw std::runtime_error("select: index out of range");
    }

    return std::vector<Value>(args.begin() + first, args.end());
}

// -------------------------------------------------------------------------
// rawequal
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::rawEqual(std::span<const Value> args)
{
    return {Value(args.size() >= 2U && runtime::valueEquals(args[0], args[1]))};
}

// -------------------------------------------------------------------------
// rawget
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::rawGet(std::span<const Value> args)
{
    return {detail::requireTable(args, 0, "rawget")->rawGet(detail::argument(args, 1, "rawget"))};
}

// -------------------------------------------------------------------------
// rawset
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::rawSet(std::span<const Value> args)
{
    runtime::TablePtr table = detail::requireTable(args, 0, "rawset");

    const Value& key = detail::argument(args, 1, "rawset");

    const Value& value = detail::argument(args, 2, "rawset");

    if (!table->rawSet(key, value)) {
        throw std::runtime_error("rawset: table index is nil or NaN");
    }

    return {Value(table)};
}

// -------------------------------------------------------------------------
// rawlen
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::rawLength(std::span<const Value> args)
{
    const Value& value = detail::argument(args, 0, "rawlen");

    if (const runtime::TablePtr table = value.asTable()) {
        return {Value(static_cast<std::int64_t>(table->rawLength()))};
    }

    if (const std::string* text = std::get_if<std::string>(&value.storage())) {
        return {Value(static_cast<std::int64_t>(text->size()))};
    }

    throw std::runtime_error("rawlen: table or string expected");
}

// -------------------------------------------------------------------------
// getmetatable
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::getMetatable(const LibraryContext&  context,
                                             std::span<const Value> args)
{
    const Value& value = detail::argument(args, 0, "getmetatable");

    const runtime::TablePtr metatable = context.interpreter().metatableFor(value);

    if (!metatable) {
        return {Value::nil()};
    }

    const Value protection = metatable->rawGet(Value("__metatable"));

    return {protection.isNil() ? Value(metatable) : protection};
}

// -------------------------------------------------------------------------
// setmetatable
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::setMetatable(const LibraryContext&  context,
                                             std::span<const Value> args)
{
    runtime::TablePtr table = detail::requireTable(args, 0, "setmetatable");

    runtime::TablePtr metatable;

    const Value& newMetatable = detail::argument(args, 1, "setmetatable");

    if (!newMetatable.isNil()) {
        metatable = newMetatable.asTable();

        if (!metatable) {
            throw std::runtime_error("setmetatable: table or nil expected");
        }
    }

    if (table->metatable && !table->metatable->rawGet(Value("__metatable")).isNil()) {
        throw std::runtime_error("setmetatable: protected metatable");
    }

    table->setMetatable(std::move(metatable), context.version());

    return {Value(table)};
}

// -------------------------------------------------------------------------
// next
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::next(std::span<const Value> args)
{
    const runtime::TablePtr table = detail::requireTable(args, 0, "next");

    const Value previous = args.size() > 1U ? args[1] : Value::nil();

    return nextValues(table, previous);
}

// -------------------------------------------------------------------------
// pairs
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::pairs(const LibraryContext& context, const Value& nextFunction,
                                      std::span<const Value> args)
{
    const runtime::TablePtr table = detail::requireTable(args, 0, "pairs");

    if (runtime::isAtLeast(context.version(), LuaVersion::Lua52)) {
        const runtime::TablePtr metatable = table->metatable;

        if (metatable) {
            const Value handler = metatable->rawGet(Value("__pairs"));

            if (!handler.isNil()) {
                const vm::NativeCallResult result =
                    context.interpreter().call(handler, args.first(1));

                if (!result.succeeded()) {
                    throw std::runtime_error(result.error->message);
                }

                return result.values;
            }
        }
    }

    return {nextFunction, Value(table), Value::nil()};
}

// -------------------------------------------------------------------------
// ipairs
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::ipairs(const LibraryContext& context, std::span<const Value> args)
{
    runtime::TablePtr table = detail::requireTable(args, 0, "ipairs");

    Value iterator = context.makeFunction("ipairs iterator", &BaseLibrary::ipairsIterator);

    return {std::move(iterator), Value(std::move(table)), Value(std::int64_t{0})};
}

std::vector<Value> BaseLibrary::ipairsIterator(std::span<const Value> args)
{
    runtime::TablePtr state = detail::requireTable(args, 0, "ipairs iterator");

    const std::int64_t previous =
        args.size() > 1U ? detail::requireInteger(args, 1, LuaVersion::Lua55, "ipairs iterator")
                         : 0;

    const Value key(previous + 1);

    const Value value = state->rawGet(key);

    if (value.isNil()) {
        return {Value::nil()};
    }

    return {key, value};
}

// -------------------------------------------------------------------------
// pcall
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::protectedCall(const LibraryContext&  context,
                                              std::span<const Value> args)
{
    if (args.empty()) {
        throw std::runtime_error("pcall: function expected");
    }

    const vm::NativeCallResult result = context.interpreter().call(args[0], args.subspan(1));

    if (!result.succeeded()) {
        return {Value(false), Value(result.error->message)};
    }

    std::vector<Value> values{Value(true)};

    values.insert(values.end(), result.values.begin(), result.values.end());

    return values;
}

// -------------------------------------------------------------------------
// xpcall
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::protectedCallWithHandler(const LibraryContext&  context,
                                                         std::span<const Value> args)
{
    if (args.size() < 2U) {
        throw std::runtime_error("xpcall: function and message handler expected");
    }

    const vm::NativeCallResult result = context.interpreter().call(args[0], args.subspan(2));

    if (result.succeeded()) {
        std::vector<Value> values{Value(true)};

        values.insert(values.end(), result.values.begin(), result.values.end());

        return values;
    }

    const Value              errorValue(result.error->message);
    const std::vector<Value> handlerArguments{errorValue};

    const vm::NativeCallResult handled = context.interpreter().call(args[1], handlerArguments);

    return {Value(false),
            handled.succeeded() && !handled.values.empty() ? handled.values.front() : errorValue};
}

// -------------------------------------------------------------------------
// print
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::print(const LibraryContext& context, std::span<const Value> args)
{
    std::ostringstream stream;

    for (std::size_t index = 0; index < args.size(); ++index) {
        if (index != 0U) {
            stream << '\t';
        }

        stream << toLuaString(context, args[index]);
    }

    stream << '\n';

    const std::string output = stream.str();

    if (context.options().output) {
        context.options().output(output);
    } else {
        std::cout << output;
    }

    return {};
}

// -------------------------------------------------------------------------
// collectgarbage
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::collectGarbage(const LibraryContext&  context,
                                               std::span<const Value> args)
{
    const std::string mode = args.empty() || args[0].isNil()
                                 ? "collect"
                                 : detail::requireString(args, 0, "collectgarbage");

    if (mode == "collect") {
        context.interpreter().requestGarbageCollection();
        return {Value(std::int64_t{0})};
    }

    if (mode == "count") {
        const double estimate = static_cast<double>(context.interpreter().managedObjectCount()) *
                                static_cast<double>(sizeof(void*) * 4U) / 1024.0;

        return {Value(estimate)};
    }

    if (mode == "isrunning") {
        return {Value(true)};
    }

    if (mode == "step") {
        context.interpreter().requestGarbageCollection();
        return {Value(true)};
    }

    if (mode == "stop" || mode == "restart") {
        return {Value(true)};
    }

    throw std::runtime_error("collectgarbage: unsupported collection mode '" + mode + "'");
}

// -------------------------------------------------------------------------
// warn
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::warn(const LibraryContext& context, std::span<const Value> args)
{
    if (context.options().output) {
        std::ostringstream stream;

        for (const Value& value : args) {
            stream << detail::valueString(value, context.version());
        }

        context.options().output(stream.str());
    }

    return {};
}

// -------------------------------------------------------------------------
// unpack
// -------------------------------------------------------------------------

std::vector<Value> BaseLibrary::unpack(const LibraryContext& context, std::span<const Value> args)
{
    const runtime::TablePtr table = detail::requireTable(args, 0, "unpack");

    const std::size_t length = table->rawLength();

    const std::int64_t firstArg =
        args.size() > 1U ? detail::requireInteger(args, 1, context.version(), "unpack") : 1;

    const std::int64_t lastArg = args.size() > 2U
                                     ? detail::requireInteger(args, 2, context.version(), "unpack")
                                     : static_cast<std::int64_t>(length);

    const std::size_t first = detail::normalizeIndex(firstArg, length, true);

    const std::size_t last = detail::normalizeIndex(lastArg, length, true);

    if (last < first || first > length) {
        return {};
    }

    if (last - first > 100'000U) {
        throw std::runtime_error("unpack: too many results");
    }

    std::vector<Value> values;

    for (std::size_t index = first; index <= last; ++index) {
        values.push_back(table->rawGet(Value(static_cast<std::int64_t>(index))));
    }

    return values;
}
} // namespace lunara::libraries::internal

namespace lunara::libraries {
void installBaseLibrary(LibraryContext& context)
{
    internal::BaseLibrary::install(context);
}
} // namespace lunara::libraries
