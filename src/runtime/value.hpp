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
#include <runtime/language_features.hpp>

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

    /** @brief Identifies weak-key and weak-value behavior for a Lua table. */
    struct WeakTableMode final
    {
        bool weakKeys = false;
        bool weakValues = false;

        /** @brief Returns true when either side of an entry is weak. */
        [[nodiscard]] bool isWeak() const noexcept
        {
            return weakKeys || weakValues;
        }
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

        /**
         * @brief Assigns a metatable and applies version-specific GC registration.
         *
         * A table becomes eligible for `__gc` finalization in Lua 5.2 and later
         * only when this operation installs a metatable that already contains
         * a non-nil `__gc` field. Adding `__gc` to the metatable afterwards does
         * not retroactively register the table.
         *
         * @param value New metatable, or null to remove it.
         * @param version Lua language version governing finalizer/ephemeron rules.
         */
        void setMetatable(TablePtr value, LuaVersion version);

        /** @brief Reads the current `__mode` field into weak-key/value flags. */
        [[nodiscard]] WeakTableMode weakMode() const;

        /** @brief Reports strong table edges according to the current weak mode. */
        void trace(GCVisitor visitor, void* context) const override;
        /** @brief Reports all physically owned edges for shared-handle root accounting. */
        void traceAll(GCVisitor visitor, void* context) const override;
        /** @brief Releases all table entries and its metatable during sweeping. */
        void clearReferences() noexcept override;

        /** @brief Returns whether this table was registered for finalization. */
        [[nodiscard]] bool isFinalizerRegistered() const noexcept;
        /** @brief Returns whether its registered finalizer has already run. */
        [[nodiscard]] bool isFinalized() const noexcept;
        /** @brief Gets the monotonic registration order used for reverse finalization. */
        [[nodiscard]] std::uint64_t finalizerOrder() const noexcept;
        /** @brief Marks the registered finalizer as having run, even if it failed. */
        void markFinalized() noexcept;
        /** @brief Returns whether weak-key values use ephemeron semantics. */
        [[nodiscard]] bool usesEphemeronSemantics() const;

    private:
        LuaVersion languageVersion_ = LuaVersion::Lua55;
        std::uint64_t finalizerOrder_ = 0;
        bool finalizerRegistered_ = false;
        bool finalized_ = false;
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

    /** @brief Returns the managed object referenced by a table key, or null for primitive keys. */
    [[nodiscard]] const GCObject* managedObjectFromTableKey(const TableKey& key) noexcept;
    /** @brief Returns the managed object referenced by a value, or null for primitive values. */
    [[nodiscard]] const GCObject* managedObjectFromValue(const Value& value) noexcept;

    /** @brief Tests Lua truthiness: only nil and false are false. */
    [[nodiscard]] bool isTruthy(const Value& value) noexcept;

    /** @brief Compares primitive values and reference identity. */
    [[nodiscard]] bool valueEquals(const Value& left, const Value& right) noexcept;

    /** @brief Formats a value for diagnostics and basic native functions. */
    [[nodiscard]] std::string valueToString(const Value& value);

    /** @brief Reports any managed object referenced by a runtime value. */
    void traceValueReferences(const Value& value, GCVisitor visitor, void* context);
}
