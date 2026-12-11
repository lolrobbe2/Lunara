#include <libraries/table/table.hpp>

#include <algorithm>
#include <limits>
#include <sstream>

#include <libraries/library_internal.hpp>

namespace lunara::libraries
{
    namespace
    {
        using runtime::Value;

        [[nodiscard]] std::size_t tableLength(const runtime::TablePtr& table,
            runtime::LuaVersion version)
        {
            if (static_cast<std::uint16_t>(version) <= static_cast<std::uint16_t>(runtime::LuaVersion::Lua51))
            {
                const Value explicitLength = table->rawGet(Value("n"));
                if (explicitLength.isNumber())
                {
                    const std::optional<std::int64_t> integer =
                        runtime::NumericSemantics(version).toInteger(explicitLength);
                    if (integer.has_value() && *integer >= 0)
                    {
                        return static_cast<std::size_t>(*integer);
                    }
                }
                if (table->legacyArrayLength.has_value() && *table->legacyArrayLength >= 0)
                {
                    return static_cast<std::size_t>(*table->legacyArrayLength);
                }
            }
            return table->rawLength();
        }

        [[nodiscard]] Value keyValue(const runtime::TableKey& key)
        {
            return std::visit([](const auto& stored) -> Value
            {
                return Value(stored);
            }, key.storage);
        }

        [[nodiscard]] std::int64_t checkedIndex(std::span<const Value> args,
            std::size_t argumentIndex, runtime::LuaVersion version, std::string_view function)
        {
            return detail::requireInteger(args, argumentIndex, version, function);
        }

        [[nodiscard]] std::vector<Value> unpackValues(const runtime::TablePtr& table,
            std::int64_t firstArg, std::int64_t lastArg, runtime::LuaVersion version)
        {
            const std::size_t length = tableLength(table, version);
            const std::int64_t signedLength = static_cast<std::int64_t>(length);
            const auto resolveIndex = [signedLength](std::int64_t index)
            {
                return index < 0 ? signedLength + index + 1 : index;
            };
            const std::int64_t first = std::max<std::int64_t>(1, resolveIndex(firstArg));
            const std::int64_t last = resolveIndex(lastArg);
            if (last < first)
            {
                return {};
            }
            if (last - first > 100'000)
            {
                throw std::runtime_error("table.unpack: too many results");
            }
            std::vector<Value> values;
            values.reserve(static_cast<std::size_t>(last - first + 1));
            for (std::int64_t index = first; index <= last; ++index)
            {
                // Explicit positive bounds are not clamped to the table's length.
                // A missing key in the requested range contributes a nil result.
                values.push_back(table->rawGet(Value(index)));
            }
            return values;
        }
    }

    void installTableLibrary(LibraryContext& context)
    {
        const runtime::LuaVersion version = context.version();
        runtime::TablePtr table = context.createTable();

        context.addFunction(table, "concat", [context](std::span<const Value> args)
        {
            runtime::TablePtr list = detail::requireTable(args, 0, "table.concat");
            const std::string separator = args.size() > 1U && !args[1].isNil()
                ? detail::requireString(args, 1, "table.concat") : std::string{};
            const std::size_t length = tableLength(list, context.version());
            const std::int64_t firstArg = args.size() > 2U
                ? detail::requireInteger(args, 2, context.version(), "table.concat") : 1;
            const std::int64_t lastArg = args.size() > 3U
                ? detail::requireInteger(args, 3, context.version(), "table.concat")
                : static_cast<std::int64_t>(length);
            const std::size_t first = detail::normalizeIndex(firstArg, length, true);
            const std::size_t last = detail::normalizeIndex(lastArg, length, true);
            if (last < first || first > length)
            {
                return std::vector<Value>{ Value(std::string{}) };
            }
            std::string result;
            for (std::size_t index = first; index <= last; ++index)
            {
                const Value item = list->rawGet(Value(static_cast<std::int64_t>(index)));
                if (!item.isString() && !item.isNumber())
                {
                    throw std::runtime_error("table.concat: string or number expected");
                }
                if (index != first)
                {
                    result += separator;
                }
                result += detail::valueString(item, context.version());
                detail::checkResultSize(result.size(), context.options(), "table.concat");
            }
            return std::vector<Value>{ Value(std::move(result)) };
        });

        context.addFunction(table, "insert", [context](std::span<const Value> args)
        {
            runtime::TablePtr list = detail::requireTable(args, 0, "table.insert");
            if (args.size() == 2U)
            {
                const std::size_t length = tableLength(list, context.version());
                (void)list->rawSet(Value(static_cast<std::int64_t>(length + 1U)), args[1]);
                if (context.version() == runtime::LuaVersion::Lua50)
                {
                    list->legacyArrayLength = static_cast<std::int64_t>(length + 1U);
                }
                return std::vector<Value>{};
            }
            if (args.size() < 3U)
            {
                throw std::runtime_error("table.insert: value expected");
            }
            const std::size_t length = tableLength(list, context.version());
            const std::int64_t positionArg = checkedIndex(args, 1, context.version(), "table.insert");
            const std::size_t position = detail::normalizeIndex(positionArg, length, true);
            if (position == 0U || position > length + 1U)
            {
                throw std::runtime_error("table.insert: position out of bounds");
            }
            for (std::size_t index = length + 1U; index > position; --index)
            {
                (void)list->rawSet(Value(static_cast<std::int64_t>(index)),
                    list->rawGet(Value(static_cast<std::int64_t>(index - 1U))));
            }
            (void)list->rawSet(Value(static_cast<std::int64_t>(position)), args[2]);
            if (context.version() == runtime::LuaVersion::Lua50)
            {
                list->legacyArrayLength = static_cast<std::int64_t>(length + 1U);
            }
            return std::vector<Value>{};
        });

        context.addFunction(table, "remove", [context](std::span<const Value> args)
        {
            runtime::TablePtr list = detail::requireTable(args, 0, "table.remove");
            const std::size_t length = tableLength(list, context.version());
            const std::int64_t positionArg = args.size() > 1U
                ? checkedIndex(args, 1, context.version(), "table.remove")
                : static_cast<std::int64_t>(length);
            if (length == 0U && positionArg == 0)
            {
                return std::vector<Value>{ Value::nil() };
            }
            const std::size_t position = detail::normalizeIndex(positionArg, length);
            if (position == 0U || position > length)
            {
                throw std::runtime_error("table.remove: position out of bounds");
            }
            const Value removed = list->rawGet(Value(static_cast<std::int64_t>(position)));
            for (std::size_t index = position; index < length; ++index)
            {
                (void)list->rawSet(Value(static_cast<std::int64_t>(index)),
                    list->rawGet(Value(static_cast<std::int64_t>(index + 1U))));
            }
            (void)list->rawSet(Value(static_cast<std::int64_t>(length)), Value::nil());
            if (context.version() == runtime::LuaVersion::Lua50)
            {
                list->legacyArrayLength = static_cast<std::int64_t>(length - 1U);
            }
            return std::vector<Value>{ removed };
        });

        context.addFunction(table, "sort", [context](std::span<const Value> args)
        {
            runtime::TablePtr list = detail::requireTable(args, 0, "table.sort");
            const std::size_t length = tableLength(list, context.version());
            std::vector<Value> values;
            values.reserve(length);
            for (std::size_t index = 1U; index <= length; ++index)
            {
                values.push_back(list->rawGet(Value(static_cast<std::int64_t>(index))));
            }
            const bool hasComparator = args.size() > 1U && !args[1].isNil();
            const Value comparator = hasComparator ? args[1] : Value::nil();
            const auto less = [context, hasComparator, comparator](const Value& left, const Value& right)
            {
                if (hasComparator)
                {
                    const std::vector<Value> compareArgs{ left, right };
                    const vm::NativeCallResult comparison = context.interpreter().call(comparator, compareArgs);
                    if (!comparison.succeeded())
                    {
                        throw std::runtime_error(comparison.error->message);
                    }
                    return !comparison.values.empty() && runtime::isTruthy(comparison.values.front());
                }
                if (left.isNumber() && right.isNumber())
                {
                    const std::optional<int> comparison = runtime::NumericSemantics(context.version())
                        .compare(left, right);
                    return comparison.has_value() && *comparison < 0;
                }
                const std::string* leftString = std::get_if<std::string>(&left.storage());
                const std::string* rightString = std::get_if<std::string>(&right.storage());
                if (leftString != nullptr && rightString != nullptr)
                {
                    return *leftString < *rightString;
                }
                throw std::runtime_error("table.sort: values are not mutually comparable");
            };
            std::sort(values.begin(), values.end(), less);
            for (std::size_t index = 0; index < values.size(); ++index)
            {
                (void)list->rawSet(Value(static_cast<std::int64_t>(index + 1U)), std::move(values[index]));
            }
            return std::vector<Value>{};
        });

        if (version == runtime::LuaVersion::Lua50)
        {
            context.addFunction(table, "getn", [context](std::span<const Value> args)
            {
                const runtime::TablePtr list = detail::requireTable(args, 0, "table.getn");
                return std::vector<Value>{ Value(static_cast<std::int64_t>(
                    tableLength(list, context.version()))) };
            });

            context.addFunction(table, "setn", [context](std::span<const Value> args)
            {
                const runtime::TablePtr list = detail::requireTable(args, 0, "table.setn");
                const std::int64_t length = detail::requireInteger(args, 1,
                    context.version(), "table.setn");
                if (length < 0)
                {
                    throw std::runtime_error("table.setn: non-negative length expected");
                }
                const Value explicitLength = list->rawGet(Value("n"));
                if (!explicitLength.isNil())
                {
                    (void)list->rawSet(Value("n"), Value(length));
                }
                else
                {
                    list->legacyArrayLength = length;
                }
                return std::vector<Value>{};
            });

            context.addFunction(table, "foreach", [context](std::span<const Value> args)
            {
                const runtime::TablePtr list = detail::requireTable(args, 0, "table.foreach");
                const Value callback = detail::argument(args, 1, "table.foreach");
                const std::vector<std::pair<runtime::TableKey, Value>> snapshot(
                    list->entries.begin(), list->entries.end());
                for (const auto& entry : snapshot)
                {
                    const std::vector<Value> callbackArguments{ keyValue(entry.first), entry.second };
                    const vm::NativeCallResult result = context.interpreter().call(callback, callbackArguments);
                    if (!result.succeeded()) throw std::runtime_error(result.error->message);
                    if (!result.values.empty() && !result.values.front().isNil())
                    {
                        return std::vector<Value>{ result.values.front() };
                    }
                }
                return std::vector<Value>{ Value::nil() };
            });

            context.addFunction(table, "foreachi", [context](std::span<const Value> args)
            {
                const runtime::TablePtr list = detail::requireTable(args, 0, "table.foreachi");
                const Value callback = detail::argument(args, 1, "table.foreachi");
                const std::size_t length = tableLength(list, context.version());
                for (std::size_t index = 1U; index <= length; ++index)
                {
                    const Value key(static_cast<std::int64_t>(index));
                    const std::vector<Value> callbackArguments{ key, list->rawGet(key) };
                    const vm::NativeCallResult result = context.interpreter().call(callback, callbackArguments);
                    if (!result.succeeded()) throw std::runtime_error(result.error->message);
                    if (!result.values.empty() && !result.values.front().isNil())
                    {
                        return std::vector<Value>{ result.values.front() };
                    }
                }
                return std::vector<Value>{ Value::nil() };
            });
        }

        context.addFunction(table, "pack", [interpreter = &context.interpreter()](std::span<const Value> args)
        {
            runtime::TablePtr packed = interpreter->createTable();
            for (std::size_t index = 0; index < args.size(); ++index)
            {
                (void)packed->rawSet(Value(static_cast<std::int64_t>(index + 1U)), args[index]);
            }
            (void)packed->rawSet(Value("n"), Value(static_cast<std::int64_t>(args.size())));
            return std::vector<Value>{ Value(std::move(packed)) };
        }, runtime::LuaVersion::Lua52);

        const auto unpack = [context](std::span<const Value> args)
        {
            const runtime::TablePtr list = detail::requireTable(args, 0, "table.unpack");
            const std::size_t length = tableLength(list, context.version());
            const std::int64_t first = args.size() > 1U
                ? detail::requireInteger(args, 1, context.version(), "table.unpack") : 1;
            const std::int64_t last = args.size() > 2U
                ? detail::requireInteger(args, 2, context.version(), "table.unpack")
                : static_cast<std::int64_t>(length);
            return unpackValues(list, first, last, context.version());
        };
        context.addFunction(table, "unpack", unpack, runtime::LuaVersion::Lua52);
        if (!runtime::isAtLeast(version, runtime::LuaVersion::Lua52))
        {
            context.addGlobalFunction("unpack", unpack);
        }

        context.addFunction(table, "move", [](std::span<const Value> args)
        {
            runtime::TablePtr source = detail::requireTable(args, 0, "table.move");
            const std::int64_t first = detail::requireInteger(args, 1, runtime::LuaVersion::Lua55, "table.move");
            const std::int64_t last = detail::requireInteger(args, 2, runtime::LuaVersion::Lua55, "table.move");
            const std::int64_t target = detail::requireInteger(args, 3, runtime::LuaVersion::Lua55, "table.move");
            runtime::TablePtr destination = args.size() > 4U && !args[4].isNil()
                ? args[4].asTable() : source;
            if (!destination)
            {
                throw std::runtime_error("table.move: destination table expected");
            }
            if (last < first)
            {
                return std::vector<Value>{ Value(destination) };
            }
            const std::uint64_t count = static_cast<std::uint64_t>(last - first) + 1U;
            if (count > 1'000'000U)
            {
                throw std::runtime_error("table.move: range too large");
            }
            std::vector<Value> values;
            values.reserve(static_cast<std::size_t>(count));
            for (std::uint64_t offset = 0; offset < count; ++offset)
            {
                values.push_back(source->rawGet(Value(first + static_cast<std::int64_t>(offset))));
            }
            for (std::uint64_t offset = 0; offset < count; ++offset)
            {
                (void)destination->rawSet(Value(target + static_cast<std::int64_t>(offset)),
                    std::move(values[static_cast<std::size_t>(offset)]));
            }
            return std::vector<Value>{ Value(destination) };
        }, runtime::LuaVersion::Lua53);

        context.addFunction(table, "create", [interpreter = &context.interpreter()](std::span<const Value> args)
        {
            const std::int64_t sequenceHint = detail::requireInteger(args, 0,
                runtime::LuaVersion::Lua55, "table.create");
            const std::int64_t recordHint = args.size() > 1U
                ? detail::requireInteger(args, 1, runtime::LuaVersion::Lua55, "table.create") : 0;
            if (sequenceHint < 0 || recordHint < 0
                || sequenceHint > 1'000'000 || recordHint > 1'000'000)
            {
                throw std::runtime_error("table.create: invalid size hint");
            }
            runtime::TablePtr created = interpreter->createTable();
            created->entries.reserve(static_cast<std::size_t>(sequenceHint + recordHint));
            return std::vector<Value>{ Value(std::move(created)) };
        }, runtime::LuaVersion::Lua55);

        if (version == runtime::LuaVersion::Lua51)
        {
            context.addFunction(table, "maxn", [](std::span<const Value> args)
            {
                const runtime::TablePtr list = detail::requireTable(args, 0, "table.maxn");
                double maximum = 0.0;
                for (const auto& [key, value] : list->entries)
                {
                    (void)value;
                    if (const std::int64_t* integer = std::get_if<std::int64_t>(&key.storage))
                    {
                        maximum = std::max(maximum, static_cast<double>(*integer));
                    }
                    else if (const double* number = std::get_if<double>(&key.storage))
                    {
                        maximum = std::max(maximum, *number);
                    }
                }
                return std::vector<Value>{ Value(maximum) };
            }, runtime::LuaVersion::Lua50, runtime::LuaVersion::Lua51);
        }

        context.installModule("table", table);
    }
}
