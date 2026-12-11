#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

#include <runtime/managed_heap.hpp>

namespace lunara::runtime
{
    struct NilValue final
    {
        friend bool operator==(const NilValue&, const NilValue&) = default;
    };

    struct Table;
    struct Closure;
    struct NativeFunction;

    using TablePtr = std::shared_ptr<Table>;
    using ClosurePtr = std::shared_ptr<Closure>;
    using NativeFunctionPtr = std::shared_ptr<NativeFunction>;


    /**
     * @brief A runtime value used by the Lunara interpreter.
     *
     * Lua 5.0-5.2 use the floating-point number representation in this initial
     * runtime slice. Lua 5.3 and later can retain signed 64-bit integer values
     * separately from floating-point values.
     *
     * Tables, closures and native functions are reference types. Copying one of
     * those values copies its shared handle, not the referenced object.
     */
    class Value final
    {
    public:
        using Storage = std::variant<NilValue, bool, std::int64_t, double,
            std::string, TablePtr, ClosurePtr, NativeFunctionPtr>;

        /** @brief Constructs the nil value. */
        Value() noexcept = default;
        /** @brief Constructs a boolean value. */
        Value(bool value) noexcept;
        /** @brief Constructs an integer value. */
        Value(std::int64_t value) noexcept;
        /** @brief Constructs a floating-point value. */
        Value(double value) noexcept;
        /** @brief Constructs an owned byte string. */
        Value(std::string value);
        /** @brief Constructs an owned byte string from a non-null C string. */
        explicit Value(const char* value);
        /** @brief Constructs a table reference. */
        Value(TablePtr value) noexcept;
        /** @brief Constructs a closure reference. */
        Value(ClosurePtr value) noexcept;
        /** @brief Constructs a native-function reference. */
        Value(NativeFunctionPtr value) noexcept;

        /** @brief Creates a nil value. */
        [[nodiscard]] static Value nil() noexcept;
        /** @brief Creates an owned byte string. */
        [[nodiscard]] static Value string(std::string value);

        /** @brief Gets the underlying tagged storage. */
        [[nodiscard]] const Storage& storage() const noexcept;
        /** @brief Checks whether the value is nil. */
        [[nodiscard]] bool isNil() const noexcept;
        /** @brief Checks whether the value is a boolean. */
        [[nodiscard]] bool isBoolean() const noexcept;
        /** @brief Checks whether the value is an integer. */
        [[nodiscard]] bool isInteger() const noexcept;
        /** @brief Checks whether the value is a floating-point number. */
        [[nodiscard]] bool isFloat() const noexcept;
        /** @brief Checks whether the value is either numeric representation. */
        [[nodiscard]] bool isNumber() const noexcept;
        /** @brief Checks whether the value is a string. */
        [[nodiscard]] bool isString() const noexcept;
        /** @brief Checks whether the value is a table. */
        [[nodiscard]] bool isTable() const noexcept;
        /** @brief Checks whether the value is a bytecode closure. */
        [[nodiscard]] bool isClosure() const noexcept;
        /** @brief Checks whether the value is a native function. */
        [[nodiscard]] bool isNativeFunction() const noexcept;

        /** @brief Returns a pointer to the stored table, or null. */
        [[nodiscard]] TablePtr asTable() const noexcept;
        /** @brief Returns a pointer to the stored closure, or null. */
        [[nodiscard]] ClosurePtr asClosure() const noexcept;
        /** @brief Returns a pointer to the stored native function, or null. */
        [[nodiscard]] NativeFunctionPtr asNativeFunction() const noexcept;

    private:
        Storage storage_ = NilValue{};
    };

    /** @brief Hashable canonical representation of a valid Lua table key. */
    struct TableKey final
    {
        using Storage = std::variant<bool, std::int64_t, double, std::string,
            TablePtr, ClosurePtr, NativeFunctionPtr>;
        Storage storage;

        /**
         * @brief Converts a runtime value into a valid table key.
         *
         * Integral floating-point values are canonicalized to integer keys.
         * Nil and NaN are rejected.
         */
        [[nodiscard]] static std::optional<TableKey> fromValue(const Value& value);
        friend bool operator==(const TableKey&, const TableKey&) = default;
    };

    /** @brief Hash function for canonical table keys. */
    struct TableKeyHash final
    {
        [[nodiscard]] std::size_t operator()(const TableKey& key) const noexcept;
    };

    /**
     * @brief A basic hash-backed Lua table.
     *
     * Raw access is provided for implementation code that must bypass Lua
     * semantics. Regular indexing, assignment, operators, and calls are routed
     * through the runtime metamethod dispatcher in the VM.
     */
    struct Table final : GCObject
    {
        std::unordered_map<TableKey, Value, TableKeyHash> entries;
        TablePtr metatable;

        /** @brief Reads a field without invoking metamethods. Missing keys return nil. */
        [[nodiscard]] Value rawGet(const Value& key) const;
        /** @brief Writes a field without invoking metamethods; nil deletes the key. */
        [[nodiscard]] bool rawSet(const Value& key, Value value);
        /** @brief Returns the length of the contiguous one-based array prefix. */
        [[nodiscard]] std::size_t rawLength() const;

        /** @brief Reports table values, object keys and its metatable to the collector. */
        void trace(GCVisitor visitor, void* context) const override;
        /** @brief Releases all table entries and its metatable during sweeping. */
        void clearReferences() noexcept override;
    };

    using NativeCallback = std::function<std::vector<Value>(std::span<const Value>)>;

    /** @brief Host-provided function callable from Lunara bytecode. */
    struct NativeFunction final : GCObject
    {
        std::string name;
        NativeCallback callback;

        /** @brief Native callback captures are conservatively treated as external roots. */
        void trace(GCVisitor visitor, void* context) const override;
        /** @brief Releases the callback and name when the function is unreachable. */
        void clearReferences() noexcept override;
    };

    /** @brief Tests Lua truthiness: only nil and false are false. */
    [[nodiscard]] bool isTruthy(const Value& value) noexcept;

    /** @brief Compares primitive values and reference identity. */
    [[nodiscard]] bool valueEquals(const Value& left, const Value& right) noexcept;

    /** @brief Formats a value for diagnostics and basic native functions. */
    [[nodiscard]] std::string valueToString(const Value& value);

    /** @brief Reports any managed object referenced by a runtime value. */
    void traceValueReferences(const Value& value, GCVisitor visitor, void* context);
}
