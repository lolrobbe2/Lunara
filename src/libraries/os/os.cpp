#include <libraries/os/os.hpp>

#include <chrono>
#include <ctime>
#include <fstream>
#include <filesystem>
#include <iomanip>
#include <sstream>

#include <libraries/library_internal.hpp>

namespace lunara::libraries
{
    namespace
    {
        using runtime::Value;

        [[nodiscard]] std::tm localTime(std::time_t value)
        {
            std::tm result{};
#if defined(_WIN32)
            localtime_s(&result, &value);
#else
            localtime_r(&value, &result);
#endif
            return result;
        }

        [[nodiscard]] std::tm utcTime(std::time_t value)
        {
            std::tm result{};
#if defined(_WIN32)
            gmtime_s(&result, &value);
#else
            gmtime_r(&value, &result);
#endif
            return result;
        }

        [[nodiscard]] std::filesystem::path safePath(
            const StandardLibraryOptions& options, std::string_view input)
        {
            std::error_code error;
            const std::filesystem::path root = std::filesystem::weakly_canonical(options.fileRoot, error);
            if (error) throw std::runtime_error("os: cannot resolve configured file root");
            std::filesystem::path path(input);
            if (path.is_relative()) path = root / path;
            path = std::filesystem::weakly_canonical(path, error);
            if (error) throw std::runtime_error("os: cannot resolve path");
            auto rootIt = root.begin();
            auto pathIt = path.begin();
            for (; rootIt != root.end(); ++rootIt, ++pathIt)
            {
                if (pathIt == path.end() || *rootIt != *pathIt)
                {
                    throw std::runtime_error("os: path escapes configured file root");
                }
            }
            return path;
        }
    }

    void installOsLibrary(LibraryContext& context)
    {
        runtime::TablePtr library = context.createTable();
        const auto start = std::chrono::steady_clock::now();

        context.addFunction(library, "clock", [start](std::span<const Value>)
        {
            const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
            return std::vector<Value>{ Value(elapsed.count()) };
        });

        context.addFunction(library, "difftime", [](std::span<const Value> args)
        {
            const double first = detail::requireNumber(args, 0, runtime::LuaVersion::Lua55, "os.difftime");
            const double second = detail::requireNumber(args, 1, runtime::LuaVersion::Lua55, "os.difftime");
            return std::vector<Value>{ Value(first - second) };
        });

        context.addFunction(library, "time", [](std::span<const Value> args)
        {
            std::time_t result = std::time(nullptr);
            if (!args.empty() && !args[0].isNil())
            {
                const runtime::TablePtr fields = detail::requireTable(args, 0, "os.time");
                const auto integerField = [&fields](const char* name, std::int64_t fallback)
                {
                    const Value value = fields->rawGet(Value(name));
                    return value.isNil() ? fallback
                        : detail::requireInteger(std::span<const Value>(&value, 1U), 0,
                            runtime::LuaVersion::Lua55, "os.time");
                };
                std::tm timeFields{};
                timeFields.tm_year = static_cast<int>(integerField("year", 1970) - 1900);
                timeFields.tm_mon = static_cast<int>(integerField("month", 1) - 1);
                timeFields.tm_mday = static_cast<int>(integerField("day", 1));
                timeFields.tm_hour = static_cast<int>(integerField("hour", 12));
                timeFields.tm_min = static_cast<int>(integerField("min", 0));
                timeFields.tm_sec = static_cast<int>(integerField("sec", 0));
                timeFields.tm_isdst = -1;
                result = std::mktime(&timeFields);
                if (result == static_cast<std::time_t>(-1)) return std::vector<Value>{ Value::nil() };
            }
            return std::vector<Value>{ Value(static_cast<std::int64_t>(result)) };
        });

        context.addFunction(library, "date", [context](std::span<const Value> args)
        {
            const std::string format = args.empty() || args[0].isNil()
                ? "%c" : detail::requireString(args, 0, "os.date");
            const std::time_t timestamp = args.size() > 1U && !args[1].isNil()
                ? static_cast<std::time_t>(detail::requireInteger(args, 1, context.version(), "os.date"))
                : std::time(nullptr);
            const bool utc = !format.empty() && format.front() == '!';
            const std::string actualFormat = utc ? format.substr(1U) : format;
            const std::tm fields = utc ? utcTime(timestamp) : localTime(timestamp);
            if (actualFormat == "*t")
            {
                runtime::TablePtr table = context.createTable();
                (void)table->rawSet(Value("year"), Value(static_cast<std::int64_t>(fields.tm_year + 1900)));
                (void)table->rawSet(Value("month"), Value(static_cast<std::int64_t>(fields.tm_mon + 1)));
                (void)table->rawSet(Value("day"), Value(static_cast<std::int64_t>(fields.tm_mday)));
                (void)table->rawSet(Value("hour"), Value(static_cast<std::int64_t>(fields.tm_hour)));
                (void)table->rawSet(Value("min"), Value(static_cast<std::int64_t>(fields.tm_min)));
                (void)table->rawSet(Value("sec"), Value(static_cast<std::int64_t>(fields.tm_sec)));
                (void)table->rawSet(Value("wday"), Value(static_cast<std::int64_t>(fields.tm_wday + 1)));
                (void)table->rawSet(Value("yday"), Value(static_cast<std::int64_t>(fields.tm_yday + 1)));
                (void)table->rawSet(Value("isdst"), Value(fields.tm_isdst > 0));
                return std::vector<Value>{ Value(std::move(table)) };
            }
            std::vector<char> buffer(256U);
            for (;;)
            {
                const std::size_t written = std::strftime(buffer.data(), buffer.size(),
                    actualFormat.c_str(), &fields);
                if (written != 0U || actualFormat.empty())
                {
                    return std::vector<Value>{ Value(std::string(buffer.data(), written)) };
                }
                if (buffer.size() >= context.options().maximumStringBytes)
                {
                    throw std::runtime_error("os.date: formatted date exceeds configured limit");
                }
                buffer.resize(buffer.size() * 2U);
            }
        });

        context.addFunction(library, "getenv", [context](std::span<const Value> args)
        {
            if (!context.has(HostCapability::EnvironmentRead))
            {
                throw std::runtime_error("os.getenv: host capability EnvironmentRead was not granted");
            }
            const std::string& name = detail::requireString(args, 0, "os.getenv");
            const char* value = std::getenv(name.c_str());
            return std::vector<Value>{ value == nullptr ? Value::nil() : Value(value) };
        });

        context.addFunction(library, "remove", [context](std::span<const Value> args)
        {
            if (!context.has(HostCapability::FileWrite))
            {
                throw std::runtime_error("os.remove: host capability FileWrite was not granted");
            }
            const std::filesystem::path path = safePath(context.options(),
                detail::requireString(args, 0, "os.remove"));
            std::error_code error;
            const bool removed = std::filesystem::remove(path, error);
            if (error || !removed)
            {
                return std::vector<Value>{ Value::nil(), Value(error ? error.message() : "file not found") };
            }
            return std::vector<Value>{ Value(true) };
        });

        context.addFunction(library, "rename", [context](std::span<const Value> args)
        {
            if (!context.has(HostCapability::FileWrite))
            {
                throw std::runtime_error("os.rename: host capability FileWrite was not granted");
            }
            const std::filesystem::path from = safePath(context.options(),
                detail::requireString(args, 0, "os.rename"));
            const std::filesystem::path to = safePath(context.options(),
                detail::requireString(args, 1, "os.rename"));
            std::error_code error;
            std::filesystem::rename(from, to, error);
            if (error) return std::vector<Value>{ Value::nil(), Value(error.message()) };
            return std::vector<Value>{ Value(true) };
        });

        context.addFunction(library, "execute", [context](std::span<const Value> args)
        {
            if (!context.has(HostCapability::ProcessExecution) || !context.options().processExecutor)
            {
                throw std::runtime_error("os.execute: process execution capability is unavailable");
            }
            const std::string command = args.empty() || args[0].isNil()
                ? std::string{} : detail::requireString(args, 0, "os.execute");
            const std::optional<int> status = context.options().processExecutor(command);
            if (!status.has_value()) return std::vector<Value>{ Value::nil(), Value("process launch failed") };
            return std::vector<Value>{ Value(true), Value("exit"), Value(static_cast<std::int64_t>(*status)) };
        });

        context.addFunction(library, "exit", [context](std::span<const Value> args)
        {
            const int code = args.empty() || args[0].isNil() || (args[0].isBoolean() && runtime::isTruthy(args[0]))
                ? 0 : static_cast<int>(detail::requireInteger(args, 0, context.version(), "os.exit"));
            if (!context.has(HostCapability::HostExit) || !context.options().exitHandler)
            {
                throw std::runtime_error("os.exit: host exit capability or handler is unavailable");
            }
            context.options().exitHandler(code);
            return std::vector<Value>{};
        });

        context.addFunction(library, "setlocale", [context](std::span<const Value> args)
        {
            if (!context.has(HostCapability::LocaleChange) || !context.options().localeHandler)
            {
                throw std::runtime_error("os.setlocale: host locale service is unavailable");
            }
            const std::string locale = args.empty() || args[0].isNil()
                ? std::string{} : detail::requireString(args, 0, "os.setlocale");
            const std::string category = args.size() > 1U && !args[1].isNil()
                ? detail::requireString(args, 1, "os.setlocale") : "all";
            const std::optional<std::string> result = context.options().localeHandler(locale, category);
            return std::vector<Value>{ result.has_value() ? Value(*result) : Value::nil() };
        });

        context.addFunction(library, "tmpname", [context](std::span<const Value>)
        {
            if (!context.has(HostCapability::FileWrite))
            {
                throw std::runtime_error("os.tmpname: host capability FileWrite was not granted");
            }
            const std::filesystem::path path = context.options().fileRoot
                / ("lunara-tmp-" + std::to_string(
                    std::chrono::steady_clock::now().time_since_epoch().count()) + ".tmp");
            std::ofstream file(path);
            if (!file) return std::vector<Value>{ Value::nil() };
            file.close();
            return std::vector<Value>{ Value(path.filename().string()) };
        });

        context.installModule("os", library);
    }
}
