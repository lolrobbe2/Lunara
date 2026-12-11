#include <libraries/library_api.hpp>

#include <algorithm>
#include <array>
#include <stdexcept>

#include <libraries/base/base.hpp>
#include <libraries/debug/debug.hpp>
#include <libraries/io/io.hpp>
#include <libraries/math/math.hpp>
#include <libraries/os/os.hpp>
#include <libraries/package/package.hpp>
#include <libraries/string/string.hpp>
#include <libraries/table/table.hpp>
#include <libraries/utf8/utf8.hpp>

namespace lunara::libraries
{
    LibraryContext::LibraryContext(vm::BytecodeInterpreter& interpreter,
        runtime::LuaVersion version, StandardLibraryOptions options)
        : interpreter_(&interpreter), version_(version), options_(std::move(options))
    {
    }

    runtime::LuaVersion LibraryContext::version() const noexcept
    {
        return version_;
    }

    const StandardLibraryOptions& LibraryContext::options() const noexcept
    {
        return options_;
    }

    vm::BytecodeInterpreter& LibraryContext::interpreter() const noexcept
    {
        return *interpreter_;
    }

    bool LibraryContext::has(HostCapability capability) const noexcept
    {
        return capability == HostCapability::None
            || (static_cast<std::uint32_t>(options_.capabilities)
                & static_cast<std::uint32_t>(capability))
                == static_cast<std::uint32_t>(capability);
    }

    runtime::TablePtr LibraryContext::createTable() const
    {
        return interpreter_->createTable();
    }

    runtime::Value LibraryContext::makeFunction(std::string name,
        runtime::NativeCallback callback) const
    {
        return interpreter_->createNativeFunction(std::move(name), std::move(callback));
    }

    bool LibraryContext::addFunction(runtime::TablePtr table, std::string name,
        runtime::NativeCallback callback, runtime::LuaVersion introduced,
        runtime::LuaVersion removedAfter, HostCapability capability) const
    {
        if (!table || !supports(introduced, removedAfter) || !has(capability))
        {
            return false;
        }
        const std::string key = name;
        runtime::Value function = makeFunction(std::move(name), std::move(callback));
        return table->rawSet(runtime::Value(key), std::move(function));
    }

    bool LibraryContext::addGlobalFunction(std::string name,
        runtime::NativeCallback callback, runtime::LuaVersion introduced,
        runtime::LuaVersion removedAfter, HostCapability capability) const
    {
        if (!supports(introduced, removedAfter) || !has(capability))
        {
            return false;
        }
        interpreter_->registerNative(std::move(name), std::move(callback));
        return true;
    }

    void LibraryContext::installModule(std::string name, runtime::TablePtr table) const
    {
        (void)interpreter_->setGlobal(name, runtime::Value(std::move(table)));
    }

    bool LibraryContext::supports(runtime::LuaVersion introduced,
        runtime::LuaVersion removedAfter) const noexcept
    {
        return runtime::isAtLeast(version_, introduced)
            && !runtime::isAtLeast(version_, static_cast<runtime::LuaVersion>(
                static_cast<std::uint16_t>(removedAfter) + 1U));
    }

    const std::vector<ApiEntry>& apiCatalog()
    {
        using V = runtime::LuaVersion;
        using C = HostCapability;
        static const std::vector<ApiEntry> entries = {
            // Base library globals. Host requirements describe compile/file access,
            // not the language-version availability of the corresponding name.
            { "_G", "assert", V::Lua50, V::Lua55 },
            { "_G", "collectgarbage", V::Lua50, V::Lua55 },
            { "_G", "dofile", V::Lua50, V::Lua55, C::FileRead | C::ChunkCompilation },
            { "_G", "error", V::Lua50, V::Lua55 },
            { "_G", "getmetatable", V::Lua50, V::Lua55 },
            { "_G", "ipairs", V::Lua50, V::Lua55 },
            { "_G", "loadfile", V::Lua50, V::Lua55, C::FileRead | C::ChunkCompilation },
            { "_G", "loadstring", V::Lua50, V::Lua51, C::ChunkCompilation },
            { "_G", "load", V::Lua52, V::Lua55, C::ChunkCompilation },
            { "_G", "next", V::Lua50, V::Lua55 },
            { "_G", "pairs", V::Lua50, V::Lua55 },
            { "_G", "pcall", V::Lua50, V::Lua55 },
            { "_G", "print", V::Lua50, V::Lua55 },
            { "_G", "rawequal", V::Lua50, V::Lua55 },
            { "_G", "rawget", V::Lua50, V::Lua55 },
            { "_G", "rawlen", V::Lua52, V::Lua55 },
            { "_G", "rawset", V::Lua50, V::Lua55 },
            { "_G", "require", V::Lua50, V::Lua55 },
            { "_G", "select", V::Lua51, V::Lua55 },
            { "_G", "setmetatable", V::Lua50, V::Lua55 },
            { "_G", "tonumber", V::Lua50, V::Lua55 },
            { "_G", "tostring", V::Lua50, V::Lua55 },
            { "_G", "type", V::Lua50, V::Lua55 },
            { "_G", "unpack", V::Lua50, V::Lua51 },
            { "_G", "warn", V::Lua54, V::Lua55 },
            { "_G", "xpcall", V::Lua50, V::Lua55 },
            { "globals", "_G", V::Lua50, V::Lua55 },
            { "globals", "_VERSION", V::Lua50, V::Lua55 },
            { "globals", "_LOADED", V::Lua50, V::Lua50 },

            // Table library.
            { "table", "concat", V::Lua50, V::Lua55 },
            { "table", "create", V::Lua55, V::Lua55 },
            { "table", "foreach", V::Lua50, V::Lua50 },
            { "table", "foreachi", V::Lua50, V::Lua50 },
            { "table", "getn", V::Lua50, V::Lua50 },
            { "table", "insert", V::Lua50, V::Lua55 },
            { "table", "maxn", V::Lua51, V::Lua51 },
            { "table", "move", V::Lua53, V::Lua55 },
            { "table", "pack", V::Lua52, V::Lua55 },
            { "table", "remove", V::Lua50, V::Lua55 },
            { "table", "setn", V::Lua50, V::Lua50 },
            { "table", "sort", V::Lua50, V::Lua55 },
            { "table", "unpack", V::Lua52, V::Lua55 },

            // String manipulation.
            { "string", "byte", V::Lua50, V::Lua55 },
            { "string", "char", V::Lua50, V::Lua55 },
            { "string", "dump", V::Lua50, V::Lua55, C::BytecodeDump },
            { "string", "find", V::Lua50, V::Lua55 },
            { "string", "format", V::Lua50, V::Lua55 },
            { "string", "gfind", V::Lua50, V::Lua50 },
            { "string", "gmatch", V::Lua51, V::Lua55 },
            { "string", "gsub", V::Lua50, V::Lua55 },
            { "string", "len", V::Lua50, V::Lua55 },
            { "string", "lower", V::Lua50, V::Lua55 },
            { "string", "match", V::Lua50, V::Lua55 },
            { "string", "pack", V::Lua53, V::Lua55 },
            { "string", "packsize", V::Lua53, V::Lua55 },
            { "string", "rep", V::Lua50, V::Lua55 },
            { "string", "reverse", V::Lua50, V::Lua55 },
            { "string", "sub", V::Lua50, V::Lua55 },
            { "string", "unpack", V::Lua53, V::Lua55 },
            { "string", "upper", V::Lua50, V::Lua55 },

            // Math constants and functions.
            { "math", "abs", V::Lua50, V::Lua55 },
            { "math", "acos", V::Lua50, V::Lua55 },
            { "math", "asin", V::Lua50, V::Lua55 },
            { "math", "atan", V::Lua50, V::Lua55 },
            { "math", "atan2", V::Lua50, V::Lua52 },
            { "math", "ceil", V::Lua50, V::Lua55 },
            { "math", "cos", V::Lua50, V::Lua55 },
            { "math", "cosh", V::Lua50, V::Lua52 },
            { "math", "deg", V::Lua50, V::Lua55 },
            { "math", "exp", V::Lua50, V::Lua55 },
            { "math", "floor", V::Lua50, V::Lua55 },
            { "math", "fmod", V::Lua51, V::Lua55 },
            { "math", "frexp", V::Lua50, V::Lua52 },
            { "math", "huge", V::Lua50, V::Lua55 },
            { "math", "ldexp", V::Lua50, V::Lua52 },
            { "math", "log", V::Lua50, V::Lua55 },
            { "math", "log10", V::Lua50, V::Lua52 },
            { "math", "max", V::Lua50, V::Lua55 },
            { "math", "maxinteger", V::Lua53, V::Lua55 },
            { "math", "min", V::Lua50, V::Lua55 },
            { "math", "mininteger", V::Lua53, V::Lua55 },
            { "math", "mod", V::Lua50, V::Lua50 },
            { "math", "modf", V::Lua50, V::Lua55 },
            { "math", "pi", V::Lua50, V::Lua55 },
            { "math", "pow", V::Lua50, V::Lua52 },
            { "math", "rad", V::Lua50, V::Lua55 },
            { "math", "random", V::Lua50, V::Lua55 },
            { "math", "randomseed", V::Lua50, V::Lua55 },
            { "math", "sin", V::Lua50, V::Lua55 },
            { "math", "sinh", V::Lua50, V::Lua52 },
            { "math", "sqrt", V::Lua50, V::Lua55 },
            { "math", "tan", V::Lua50, V::Lua55 },
            { "math", "tanh", V::Lua50, V::Lua52 },
            { "math", "tointeger", V::Lua53, V::Lua55 },
            { "math", "type", V::Lua53, V::Lua55 },
            { "math", "ult", V::Lua53, V::Lua55 },

            // UTF-8 library, added in Lua 5.3.
            { "utf8", "char", V::Lua53, V::Lua55 },
            { "utf8", "charpattern", V::Lua53, V::Lua55 },
            { "utf8", "codes", V::Lua53, V::Lua55 },
            { "utf8", "codepoint", V::Lua53, V::Lua55 },
            { "utf8", "len", V::Lua53, V::Lua55 },
            { "utf8", "offset", V::Lua53, V::Lua55 },

            // Package fields are versioned separately from the global require function.
            { "package", "config", V::Lua51, V::Lua55 },
            { "package", "cpath", V::Lua51, V::Lua55 },
            { "package", "loaded", V::Lua51, V::Lua55 },
            { "package", "loaders", V::Lua51, V::Lua51 },
            { "package", "loadlib", V::Lua51, V::Lua55, C::DynamicLibraries },
            { "package", "path", V::Lua51, V::Lua55 },
            { "package", "preload", V::Lua51, V::Lua55 },
            { "package", "searchers", V::Lua52, V::Lua55 },
            { "package", "searchpath", V::Lua52, V::Lua55, C::FileRead },

            // I/O functions and userdata methods. File permissions are checked per operation.
            { "io", "lines", V::Lua50, V::Lua55 },
            { "io", "open", V::Lua50, V::Lua55 }, // Required permission depends on the requested mode.
            { "io", "read", V::Lua50, V::Lua55, C::FileRead },
            { "io", "type", V::Lua50, V::Lua55 },
            { "io", "write", V::Lua50, V::Lua55, C::FileWrite },
            { "file", "close", V::Lua50, V::Lua55 },
            { "file", "flush", V::Lua50, V::Lua55 },
            { "file", "lines", V::Lua50, V::Lua55 },
            { "file", "read", V::Lua50, V::Lua55 },
            { "file", "seek", V::Lua50, V::Lua55 },
            { "file", "write", V::Lua50, V::Lua55 },

            // Operating-system functions.
            { "os", "clock", V::Lua50, V::Lua55 },
            { "os", "date", V::Lua50, V::Lua55 },
            { "os", "difftime", V::Lua50, V::Lua55 },
            { "os", "execute", V::Lua50, V::Lua55, C::ProcessExecution },
            { "os", "exit", V::Lua50, V::Lua55, C::HostExit },
            { "os", "getenv", V::Lua50, V::Lua55, C::EnvironmentRead },
            { "os", "remove", V::Lua50, V::Lua55, C::FileWrite },
            { "os", "rename", V::Lua50, V::Lua55, C::FileWrite },
            { "os", "setlocale", V::Lua50, V::Lua55, C::LocaleChange },
            { "os", "time", V::Lua50, V::Lua55 },
            { "os", "tmpname", V::Lua50, V::Lua55, C::FileWrite },

            // The debug module is omitted unless DebugInspection is explicitly granted.
            { "debug", "getinfo", V::Lua50, V::Lua55, C::DebugInspection },
            { "debug", "getmetatable", V::Lua50, V::Lua55, C::DebugInspection },
            { "debug", "getregistry", V::Lua50, V::Lua55, C::DebugInspection },
            { "debug", "setmetatable", V::Lua50, V::Lua55, C::DebugInspection },
            { "debug", "traceback", V::Lua50, V::Lua55, C::DebugInspection },
            { "debug", "getuservalue", V::Lua52, V::Lua53, C::DebugInspection },
            { "debug", "setuservalue", V::Lua52, V::Lua53, C::DebugInspection },
            { "debug", "getiuservalue", V::Lua54, V::Lua55, C::DebugInspection },
            { "debug", "setiuservalue", V::Lua54, V::Lua55, C::DebugInspection }
        };
        return entries;
    }

    LuaApiProfile::LuaApiProfile(runtime::LuaVersion version, HostCapability capabilities) noexcept
        : version_(version), capabilities_(capabilities)
    {
    }

    runtime::LuaVersion LuaApiProfile::version() const noexcept
    {
        return version_;
    }

    HostCapability LuaApiProfile::capabilities() const noexcept
    {
        return capabilities_;
    }

    bool LuaApiProfile::has(std::string_view library, std::string_view name) const noexcept
    {
        for (const ApiEntry& entry : apiCatalog())
        {
            if (entry.library == library && entry.name == name)
            {
                return runtime::isAtLeast(version_, entry.introduced)
                    && static_cast<std::uint16_t>(version_)
                        <= static_cast<std::uint16_t>(entry.removedAfter);
            }
        }
        return false;
    }

    bool LuaApiProfile::enabled(std::string_view library, std::string_view name) const noexcept
    {
        for (const ApiEntry& entry : apiCatalog())
        {
            if (entry.library == library && entry.name == name)
            {
                const bool versionAvailable = runtime::isAtLeast(version_, entry.introduced)
                    && static_cast<std::uint16_t>(version_)
                        <= static_cast<std::uint16_t>(entry.removedAfter);
                const std::uint32_t required = static_cast<std::uint32_t>(entry.capability);
                const std::uint32_t granted = static_cast<std::uint32_t>(capabilities_);
                return versionAvailable && (granted & required) == required;
            }
        }
        return false;
    }

    std::vector<ApiEntry> LuaApiProfile::available() const
    {
        std::vector<ApiEntry> result;
        for (const ApiEntry& entry : apiCatalog())
        {
            if (has(entry.library, entry.name)) result.push_back(entry);
        }
        return result;
    }

    std::vector<ApiEntry> LuaApiProfile::enabledEntries() const
    {
        std::vector<ApiEntry> result;
        for (const ApiEntry& entry : apiCatalog())
        {
            if (enabled(entry.library, entry.name)) result.push_back(entry);
        }
        return result;
    }

    bool isApiAvailable(std::string_view library, std::string_view name,
        runtime::LuaVersion version) noexcept
    {
        return LuaApiProfile(version).has(library, name);
    }

    bool isApiEnabled(std::string_view library, std::string_view name,
        runtime::LuaVersion version, HostCapability capabilities) noexcept
    {
        return LuaApiProfile(version, capabilities).enabled(library, name);
    }

    LibraryInstallReport installStandardLibraries(vm::BytecodeInterpreter& interpreter,
        runtime::LuaVersion version, StandardLibraryOptions options)
    {
        if (interpreter.isClosed())
        {
            throw std::logic_error("Cannot install standard libraries on a closed interpreter.");
        }

        LibraryContext context(interpreter, version, std::move(options));
        LibraryInstallReport report;
        report.version = version;

        if (!interpreter.getGlobal("_LUNARA_LIBRARY_VERSION").isNil())
        {
            throw std::logic_error("Standard libraries are already installed in this interpreter.");
        }

        installBaseLibrary(context);
        report.installed.emplace_back("base");
        installTableLibrary(context);
        report.installed.emplace_back("table");
        installStringLibrary(context);
        report.installed.emplace_back("string");
        installMathLibrary(context);
        report.installed.emplace_back("math");

        if (runtime::isAtLeast(version, runtime::LuaVersion::Lua53))
        {
            installUtf8Library(context);
            report.installed.emplace_back("utf8");
        }
        else
        {
            report.unavailable.emplace_back("utf8 (introduced in Lua 5.3)");
        }

        installPackageLibrary(context);
        if (runtime::isAtLeast(version, runtime::LuaVersion::Lua51))
        {
            report.installed.emplace_back("package");
        }
        else
        {
            report.installed.emplace_back("require (Lua 5.0 legacy module loader)");
            report.unavailable.emplace_back("package table (introduced in Lua 5.1)");
        }

        installIoLibrary(context);
        report.installed.emplace_back("io");
        installOsLibrary(context);
        report.installed.emplace_back("os");

        if (context.has(HostCapability::DebugInspection))
        {
            installDebugLibrary(context);
            report.installed.emplace_back("debug");
        }
        else
        {
            report.unavailable.emplace_back("debug (host capability not granted)");
        }

        (void)interpreter.setGlobal("_G", runtime::Value(interpreter.globalEnvironment()));
        (void)interpreter.setGlobal("_VERSION", runtime::Value("Lua "
            + std::to_string(static_cast<std::uint16_t>(version) / 100U) + "."
            + std::to_string(static_cast<std::uint16_t>(version) % 100U)));
        (void)interpreter.setGlobal("_LUNARA_LIBRARY_VERSION",
            runtime::Value(static_cast<std::int64_t>(static_cast<std::uint16_t>(version))));

        return report;
    }
}
