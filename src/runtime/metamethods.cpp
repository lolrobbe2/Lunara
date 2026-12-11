#include <runtime/metamethods.hpp>

#include <stdexcept>
#include <string>
#include <utility>

namespace lunara::runtime
{
    MetamethodDispatcher::MetamethodDispatcher(
        LuaVersion version,
        std::size_t maximumChainDepth,
        const RuntimeTypeRegistry* typeRegistry) noexcept
        : version_(version), maximumChainDepth_(maximumChainDepth),
          typeRegistry_(typeRegistry)
    {
    }

    Value MetamethodDispatcher::metamethod(
        const Value& object,
        std::string_view event) const
    {
        TablePtr metatable;
        if (typeRegistry_ != nullptr)
        {
            metatable = typeRegistry_->metatableFor(object);
        }
        else if (const TablePtr table = object.asTable())
        {
            metatable = table->metatable;
        }
        else if (const UserdataPtr userdata = object.asUserdata())
        {
            metatable = userdata->metatable;
        }

        if (!metatable)
        {
            return Value::nil();
        }
        return metatable->rawGet(Value("__" + std::string(event)));
    }

    Value MetamethodDispatcher::callFirst(
        const Value& handler,
        const std::vector<Value>& arguments,
        const Invoker& invoke) const
    {
        if (!invoke)
        {
            throw std::runtime_error("Metamethod dispatcher has no callable invoker.");
        }

        const std::vector<Value> results = invoke(handler, arguments);
        return results.empty() ? Value::nil() : results.front();
    }

    Value MetamethodDispatcher::get(
        const Value& object,
        const Value& key,
        const Invoker& invoke) const
    {
        if (!TableKey::fromValue(key).has_value())
        {
            throw std::runtime_error("Nil or NaN is not a valid table key.");
        }

        Value current = object;
        for (std::size_t depth = 0; depth < maximumChainDepth_; ++depth)
        {
            if (const TablePtr table = current.asTable())
            {
                const Value existing = table->rawGet(key);
                if (!existing.isNil())
                {
                    return existing;
                }
            }

            const Value handler = metamethod(current, "index");
            if (handler.isNil())
            {
                if (current.isTable())
                {
                    return Value::nil();
                }
                throw std::runtime_error("Attempt to index a non-table value without __index.");
            }

            if (handler.isTable())
            {
                current = handler;
                continue;
            }

            return callFirst(handler, { current, key }, invoke);
        }

        throw std::runtime_error("Metamethod chain too long while resolving __index.");
    }

    void MetamethodDispatcher::set(
        const Value& object,
        const Value& key,
        Value value,
        const Invoker& invoke) const
    {
        if (!TableKey::fromValue(key).has_value())
        {
            throw std::runtime_error("Nil or NaN is not a valid table key.");
        }

        Value current = object;
        for (std::size_t depth = 0; depth < maximumChainDepth_; ++depth)
        {
            if (const TablePtr table = current.asTable())
            {
                // __newindex is consulted only when the key is absent.
                if (!table->rawGet(key).isNil())
                {
                    if (!table->rawSet(key, std::move(value)))
                    {
                        throw std::runtime_error("Invalid table assignment key.");
                    }
                    return;
                }
            }

            const Value handler = metamethod(current, "newindex");
            if (handler.isNil())
            {
                const TablePtr table = current.asTable();
                if (!table)
                {
                    throw std::runtime_error("Attempt to index a non-table value without __newindex.");
                }
                if (!table->rawSet(key, std::move(value)))
                {
                    throw std::runtime_error("Invalid table assignment key.");
                }
                return;
            }

            if (handler.isTable())
            {
                current = handler;
                continue;
            }

            if (!invoke)
            {
                throw std::runtime_error("Metamethod dispatcher has no callable invoker.");
            }
            (void)invoke(handler, { current, key, std::move(value) });
            return;
        }

        throw std::runtime_error("Metamethod chain too long while resolving __newindex.");
    }

    std::optional<Value> MetamethodDispatcher::tryBinary(
        std::string_view event,
        const Value& left,
        const Value& right,
        const Invoker& invoke) const
    {
        Value handler = metamethod(left, event);
        if (handler.isNil())
        {
            handler = metamethod(right, event);
        }
        if (handler.isNil())
        {
            return std::nullopt;
        }
        return callFirst(handler, { left, right }, invoke);
    }

    std::optional<Value> MetamethodDispatcher::tryUnary(
        std::string_view event,
        const Value& operand,
        const Invoker& invoke) const
    {
        const Value handler = metamethod(operand, event);
        if (handler.isNil())
        {
            return std::nullopt;
        }
        std::vector<Value> arguments{ operand };
        if (runtime::isAtLeast(version_, LuaVersion::Lua52))
        {
            // Lua 5.2+ passes a duplicate second operand to unary metamethods.
            arguments.push_back(operand);
        }
        return callFirst(handler, arguments, invoke);
    }

    Value MetamethodDispatcher::comparisonHandler(
        std::string_view event,
        const Value& left,
        const Value& right) const
    {
        // Equality requires both operands to be tables (or userdata once that
        // value type exists) and to expose the exact same __eq value in every
        // supported Lua version. Ordered comparisons changed in Lua 5.2: they
        // can select a handler from either operand, while Lua 5.0/5.1 require
        // matching handlers on both operands.
        if (event == "eq" || !runtime::isAtLeast(version_, LuaVersion::Lua52))
        {
            const bool leftComparable = left.isTable() || left.isUserdata();
            const bool rightComparable = right.isTable() || right.isUserdata();
            if (!leftComparable || !rightComparable)
            {
                return Value::nil();
            }
            const Value leftHandler = metamethod(left, event);
            const Value rightHandler = metamethod(right, event);
            if (leftHandler.isNil() || !valueEquals(leftHandler, rightHandler))
            {
                return Value::nil();
            }
            return leftHandler;
        }

        Value handler = metamethod(left, event);
        return handler.isNil() ? metamethod(right, event) : handler;
    }

    std::optional<bool> MetamethodDispatcher::tryEqual(
        const Value& left,
        const Value& right,
        const Invoker& invoke) const
    {
        const bool leftComparable = left.isTable() || left.isUserdata();
        const bool rightComparable = right.isTable() || right.isUserdata();
        if (!leftComparable || !rightComparable || valueEquals(left, right))
        {
            return std::nullopt;
        }

        const Value handler = comparisonHandler("eq", left, right);
        if (handler.isNil())
        {
            return std::nullopt;
        }
        return isTruthy(callFirst(handler, { left, right }, invoke));
    }

    std::optional<bool> MetamethodDispatcher::tryLess(
        const Value& left,
        const Value& right,
        const Invoker& invoke) const
    {
        const Value handler = comparisonHandler("lt", left, right);
        if (handler.isNil())
        {
            return std::nullopt;
        }
        return isTruthy(callFirst(handler, { left, right }, invoke));
    }

    std::optional<bool> MetamethodDispatcher::tryLessEqual(
        const Value& left,
        const Value& right,
        const Invoker& invoke) const
    {
        const Value lessEqualHandler = comparisonHandler("le", left, right);
        if (!lessEqualHandler.isNil())
        {
            return isTruthy(callFirst(lessEqualHandler, { left, right }, invoke));
        }

        const Value lessHandler = comparisonHandler("lt", right, left);
        if (!lessHandler.isNil())
        {
            return !isTruthy(callFirst(lessHandler, { right, left }, invoke));
        }
        return std::nullopt;
    }

    std::optional<Value> MetamethodDispatcher::tryLength(
        const Value& value,
        const Invoker& invoke) const
    {
        // Lua's string length is always the byte length; even a type-wide
        // string metatable does not override the # operator. Table __len was
        // added in Lua 5.2. Userdata and other non-string types may use __len.
        if (value.isString()
            || (value.isTable() && !runtime::isAtLeast(version_, LuaVersion::Lua52)))
        {
            return std::nullopt;
        }

        const Value handler = metamethod(value, "len");
        if (handler.isNil())
        {
            return std::nullopt;
        }
        std::vector<Value> arguments{ value };
        if (runtime::isAtLeast(version_, LuaVersion::Lua52))
        {
            arguments.push_back(value);
        }
        return callFirst(handler, arguments, invoke);
    }
}
