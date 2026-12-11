#include <runtime/value.hpp>
#include <runtime/closure.hpp>


#include <cmath>
#include <functional>
#include <limits>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace lunara::runtime
{
    namespace
    {
        void traceTableKey(const TableKey& key, GCVisitor visitor, void* context)
        {
            std::visit(
                [visitor, context](const auto& value)
                {
                    using T = std::decay_t<decltype(value)>;
                    if constexpr (std::is_same_v<T, TablePtr>
                        || std::is_same_v<T, NativeFunctionPtr>)
                    {
                        if (value)
                        {
                            visitor(value.get(), context);
                        }
                    }
                    else if constexpr (std::is_same_v<T, ClosurePtr>)
                    {
                        if (value)
                        {
                            visitor(value.get(), context);
                        }
                    }
                },
                key.storage);
        }
    }
    Value::Value(bool value) noexcept
        : storage_(value)
    {
    }

    Value::Value(std::int64_t value) noexcept
        : storage_(value)
    {
    }

    Value::Value(double value) noexcept
        : storage_(value)
    {
    }

    Value::Value(std::string value)
        : storage_(std::move(value))
    {
    }

    Value::Value(const char* value)
    {
        if (value == nullptr)
        {
            throw std::invalid_argument("A string Value cannot be constructed from a null pointer.");
        }
        storage_ = std::string(value);
    }

    Value::Value(TablePtr value) noexcept
        : storage_(std::move(value))
    {
    }

    Value::Value(ClosurePtr value) noexcept
        : storage_(std::move(value))
    {
    }

    Value::Value(NativeFunctionPtr value) noexcept
        : storage_(std::move(value))
    {
    }

    Value Value::nil() noexcept
    {
        return Value{};
    }

    Value Value::string(std::string value)
    {
        return Value(std::move(value));
    }

    const Value::Storage& Value::storage() const noexcept
    {
        return storage_;
    }

    bool Value::isNil() const noexcept { return std::holds_alternative<NilValue>(storage_); }
    bool Value::isBoolean() const noexcept { return std::holds_alternative<bool>(storage_); }
    bool Value::isInteger() const noexcept { return std::holds_alternative<std::int64_t>(storage_); }
    bool Value::isFloat() const noexcept { return std::holds_alternative<double>(storage_); }
    bool Value::isNumber() const noexcept { return isInteger() || isFloat(); }
    bool Value::isString() const noexcept { return std::holds_alternative<std::string>(storage_); }
    bool Value::isTable() const noexcept { return std::holds_alternative<TablePtr>(storage_); }
    bool Value::isClosure() const noexcept { return std::holds_alternative<ClosurePtr>(storage_); }
    bool Value::isNativeFunction() const noexcept { return std::holds_alternative<NativeFunctionPtr>(storage_); }

    TablePtr Value::asTable() const noexcept
    {
        const TablePtr* value = std::get_if<TablePtr>(&storage_);
        return value == nullptr ? nullptr : *value;
    }

    ClosurePtr Value::asClosure() const noexcept
    {
        const ClosurePtr* value = std::get_if<ClosurePtr>(&storage_);
        return value == nullptr ? nullptr : *value;
    }

    NativeFunctionPtr Value::asNativeFunction() const noexcept
    {
        const NativeFunctionPtr* value = std::get_if<NativeFunctionPtr>(&storage_);
        return value == nullptr ? nullptr : *value;
    }

    std::optional<TableKey> TableKey::fromValue(const Value& value)
    {
        if (const bool* boolean = std::get_if<bool>(&value.storage()))
        {
            return TableKey{ *boolean };
        }
        if (const std::int64_t* integer = std::get_if<std::int64_t>(&value.storage()))
        {
            return TableKey{ *integer };
        }
        if (const double* number = std::get_if<double>(&value.storage()))
        {
            if (std::isnan(*number))
            {
                return std::nullopt;
            }
            if (std::isfinite(*number)
                && *number >= static_cast<double>(std::numeric_limits<std::int64_t>::min())
                && *number < -static_cast<double>(std::numeric_limits<std::int64_t>::min()))
            {
                const double integral = std::trunc(*number);
                if (integral == *number)
                {
                    return TableKey{ static_cast<std::int64_t>(integral) };
                }
            }
            return TableKey{ *number };
        }
        if (const std::string* text = std::get_if<std::string>(&value.storage()))
        {
            return TableKey{ *text };
        }
        if (const TablePtr* table = std::get_if<TablePtr>(&value.storage()))
        {
            return TableKey{ *table };
        }
        if (const ClosurePtr* closure = std::get_if<ClosurePtr>(&value.storage()))
        {
            return TableKey{ *closure };
        }
        if (const NativeFunctionPtr* native = std::get_if<NativeFunctionPtr>(&value.storage()))
        {
            return TableKey{ *native };
        }
        return std::nullopt;
    }

    std::size_t TableKeyHash::operator()(const TableKey& key) const noexcept
    {
        const std::size_t type = key.storage.index() + 1U;
        const std::size_t valueHash = std::visit(
            [](const auto& value) -> std::size_t
            {
                using T = std::decay_t<decltype(value)>;
                return std::hash<T>{}(value);
            },
            key.storage);
        return valueHash ^ (type + 0x9e3779b9U + (valueHash << 6U) + (valueHash >> 2U));
    }

    Value Table::rawGet(const Value& key) const
    {
        const std::optional<TableKey> canonical = TableKey::fromValue(key);
        if (!canonical.has_value())
        {
            return Value::nil();
        }
        const auto iterator = entries.find(*canonical);
        return iterator == entries.end() ? Value::nil() : iterator->second;
    }

    bool Table::rawSet(const Value& key, Value value)
    {
        const std::optional<TableKey> canonical = TableKey::fromValue(key);
        if (!canonical.has_value())
        {
            return false;
        }
        if (value.isNil())
        {
            entries.erase(*canonical);
        }
        else
        {
            entries.insert_or_assign(*canonical, std::move(value));
        }
        return true;
    }

    std::size_t Table::rawLength() const
    {
        std::size_t length = 0;
        for (;;)
        {
            if (length == std::numeric_limits<std::size_t>::max())
            {
                return length;
            }
            if (length >= static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max()))
            {
                return length;
            }
            const std::int64_t next = static_cast<std::int64_t>(length + 1U);
            const auto iterator = entries.find(TableKey{ next });
            if (iterator == entries.end() || iterator->second.isNil())
            {
                return length;
            }
            ++length;
        }
    }

    void Table::trace(GCVisitor visitor, void* context) const
    {
        if (visitor == nullptr)
        {
            return;
        }

        if (metatable)
        {
            visitor(metatable.get(), context);
        }

        for (const auto& [key, value] : entries)
        {
            traceTableKey(key, visitor, context);
            traceValueReferences(value, visitor, context);
        }
    }

    void Table::clearReferences() noexcept
    {
        entries.clear();
        metatable.reset();
    }

    void NativeFunction::trace(GCVisitor visitor, void* context) const
    {
        // std::function does not expose its captured object graph. Shared handles
        // retained by native callback captures therefore appear as external roots.
        (void)visitor;
        (void)context;
    }

    void NativeFunction::clearReferences() noexcept
    {
        callback = {};
        name.clear();
    }

    void traceValueReferences(const Value& value, GCVisitor visitor, void* context)
    {
        if (visitor == nullptr)
        {
            return;
        }

        if (const TablePtr* table = std::get_if<TablePtr>(&value.storage()))
        {
            if (*table) visitor(table->get(), context);
        }
        else if (const ClosurePtr* closure = std::get_if<ClosurePtr>(&value.storage()))
        {
            if (*closure) visitor(closure->get(), context);
        }
        else if (const NativeFunctionPtr* native = std::get_if<NativeFunctionPtr>(&value.storage()))
        {
            if (*native) visitor(native->get(), context);
        }
    }

    bool isTruthy(const Value& value) noexcept
    {
        if (value.isNil())
        {
            return false;
        }
        const bool* boolean = std::get_if<bool>(&value.storage());
        return boolean == nullptr || *boolean;
    }

    bool valueEquals(const Value& left, const Value& right) noexcept
    {
        if (left.isNumber() && right.isNumber())
        {
            const std::int64_t* leftInteger = std::get_if<std::int64_t>(&left.storage());
            const std::int64_t* rightInteger = std::get_if<std::int64_t>(&right.storage());
            if (leftInteger != nullptr && rightInteger != nullptr)
            {
                return *leftInteger == *rightInteger;
            }
            if (leftInteger != nullptr || rightInteger != nullptr)
            {
                const std::int64_t integer = leftInteger != nullptr ? *leftInteger : *rightInteger;
                const double number = leftInteger != nullptr
                    ? std::get<double>(right.storage()) : std::get<double>(left.storage());
                if (!std::isfinite(number) || std::trunc(number) != number
                    || number < static_cast<double>(std::numeric_limits<std::int64_t>::min())
                    || number >= -static_cast<double>(std::numeric_limits<std::int64_t>::min()))
                {
                    return false;
                }
                return static_cast<std::int64_t>(number) == integer;
            }
            return std::get<double>(left.storage()) == std::get<double>(right.storage());
        }

        if (left.storage().index() != right.storage().index())
        {
            return false;
        }

        return std::visit(
            [](const auto& first, const auto& second) -> bool
            {
                using First = std::decay_t<decltype(first)>;
                using Second = std::decay_t<decltype(second)>;
                if constexpr (!std::is_same_v<First, Second>)
                {
                    return false;
                }
                else if constexpr (std::is_same_v<First, NilValue>)
                {
                    return true;
                }
                else if constexpr (std::is_same_v<First, TablePtr>
                    || std::is_same_v<First, ClosurePtr>
                    || std::is_same_v<First, NativeFunctionPtr>)
                {
                    return first == second;
                }
                else
                {
                    return first == second;
                }
            },
            left.storage(), right.storage());
    }

    std::string valueToString(const Value& value)
    {
        if (value.isNil()) return "nil";
        if (const bool* boolean = std::get_if<bool>(&value.storage())) return *boolean ? "true" : "false";
        if (const std::int64_t* integer = std::get_if<std::int64_t>(&value.storage())) return std::to_string(*integer);
        if (const double* number = std::get_if<double>(&value.storage()))
        {
            std::ostringstream stream;
            stream << std::setprecision(std::numeric_limits<double>::max_digits10) << *number;
            return stream.str();
        }
        if (const std::string* text = std::get_if<std::string>(&value.storage())) return *text;
        if (value.isTable()) return "table";
        if (value.isClosure()) return "function";
        if (value.isNativeFunction()) return "function";
        return "unknown";
    }
}
