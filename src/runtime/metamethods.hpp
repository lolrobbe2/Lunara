#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string_view>
#include <vector>

#include <runtime/language_features.hpp>
#include <runtime/value.hpp>
#include <runtime/type_registry.hpp>

namespace lunara::runtime
{
    /**
     * @brief Dispatches Lua metamethods using per-object and type-wide metatables.
     *
     * The dispatcher resolves table/userdata metatables first and then falls
     * back to the interpreter's type registry for primitive values. It keeps
     * invocation outside the runtime layer: the VM supplies an invoker that can
     * execute bytecode closures, native functions, and callable tables while
     * preserving the current source location and call stack.
     *
     * Type-wide metatables for strings, numbers, booleans, and functions are not
     * part of this stage; they can be added when the runtime type registry is
     * introduced with the standard-library layer.
     */
    class MetamethodDispatcher final
    {
    public:
        /** @brief Invokes a callable and returns all of its results. */
        using Invoker = std::function<std::vector<Value>(
            const Value&, const std::vector<Value>&)>;

        /** @brief Constructs a dispatcher for the selected Lua language version. */
        explicit MetamethodDispatcher(
            LuaVersion version,
            std::size_t maximumChainDepth = 200,
            const RuntimeTypeRegistry* typeRegistry = nullptr) noexcept;

        /**
         * @brief Performs regular indexing, including `__index` dispatch.
         *
         * The lookup follows table-valued `__index` chains and calls function-
         * valued handlers. A non-table value without a supported metatable
         * raises a runtime error through std::runtime_error.
         *
         * @param object Value being indexed.
         * @param key Index key; nil and NaN are rejected.
         * @param invoke VM-provided callable invoker.
         * @return The indexed value, or nil when the chain ends without a field.
         */
        [[nodiscard]] Value get(
            const Value& object,
            const Value& key,
            const Invoker& invoke) const;

        /**
         * @brief Performs regular assignment, including `__newindex` dispatch.
         *
         * Existing table keys are assigned directly. Missing keys consult the
         * `__newindex` event; table-valued handlers continue the assignment chain
         * and callable handlers receive object, key, and value.
         *
         * @param object Value being indexed.
         * @param key Index key; nil and NaN are rejected.
         * @param value Value to assign.
         * @param invoke VM-provided callable invoker.
         */
        void set(
            const Value& object,
            const Value& key,
            Value value,
            const Invoker& invoke) const;

        /**
         * @brief Tries a binary metamethod, checking the left operand first.
         *
         * @param event Event name without the leading double underscore.
         * @param left Left operand.
         * @param right Right operand.
         * @param invoke VM-provided callable invoker.
         * @return The first result when a handler exists; otherwise std::nullopt.
         */
        [[nodiscard]] std::optional<Value> tryBinary(
            std::string_view event,
            const Value& left,
            const Value& right,
            const Invoker& invoke) const;

        /**
         * @brief Tries a unary metamethod.
         *
         * Lua passes the operand as the first argument. Lua 5.2 and later also
         * pass a duplicate second operand for unary metamethod events.
         *
         * @param event Event name without the leading double underscore.
         * @param operand Unary operand.
         * @param invoke VM-provided callable invoker.
         * @return The first result when a handler exists; otherwise std::nullopt.
         */
        [[nodiscard]] std::optional<Value> tryUnary(
            std::string_view event,
            const Value& operand,
            const Invoker& invoke) const;

        /**
         * @brief Tries the equality metamethod for two distinct table values.
         *
         * Lua 5.0–5.5 require both table or userdata operands to expose the same `__eq`
         * metamethod value. The handler result is converted using Lua truthiness.
         *
         * @return The comparison result, or std::nullopt when no handler applies.
         */
        [[nodiscard]] std::optional<bool> tryEqual(
            const Value& left,
            const Value& right,
            const Invoker& invoke) const;

        /**
         * @brief Tries the less-than comparison metamethod.
         *
         * @return The comparison result, or std::nullopt when no handler applies.
         */
        [[nodiscard]] std::optional<bool> tryLess(
            const Value& left,
            const Value& right,
            const Invoker& invoke) const;

        /**
         * @brief Tries less-or-equal, falling back to `not (right < left)`.
         *
         * @return The comparison result, or std::nullopt when no handler applies.
         */
        [[nodiscard]] std::optional<bool> tryLessEqual(
            const Value& left,
            const Value& right,
            const Invoker& invoke) const;

        /**
         * @brief Tries the length metamethod when enabled for the value/version.
         *
         * Lua 5.1 uses the primitive table length operation for tables. Lua 5.2
         * and later allow `__len` to override table length.
         *
         * @return The first handler result, or std::nullopt when no handler applies.
         */
        [[nodiscard]] std::optional<Value> tryLength(
            const Value& value,
            const Invoker& invoke) const;

    private:
        LuaVersion version_;
        std::size_t maximumChainDepth_;
        const RuntimeTypeRegistry* typeRegistry_;

        [[nodiscard]] Value metamethod(
            const Value& object,
            std::string_view event) const;

        [[nodiscard]] Value callFirst(
            const Value& handler,
            const std::vector<Value>& arguments,
            const Invoker& invoke) const;

        [[nodiscard]] Value comparisonHandler(
            std::string_view event,
            const Value& left,
            const Value& right) const;
    };
}
