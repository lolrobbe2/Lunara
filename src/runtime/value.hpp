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
    struct Userdata;

    using TablePtr = std::shared_ptr<Table>;
    using ClosurePtr = std::shared_ptr<Closure>;
    using NativeFunctionPtr = std::shared_ptr<NativeFunction>;
    using UserdataPtr = std::shared_ptr<Userdata>;

    /** @brief Non-owning host pointer represented as Lua light userdata. */
    struct LightUserdata final
    {
        void* pointer = nullptr;
        friend bool operator==(const LightUserdata&, const LightUserdata&) = default;
    };

    /** @brief Lua-visible runtime type categories used by type-wide metatables. */
    enum class ValueType : std::uint8_t
    {
        Nil,
        Boolean,
        Number,
        String,
        Table,
        Function,
        Userdata,
        LightUserdata,
        Thread,
        Count
    };


    /**
     * @brief A runtime value used by the Lunara interpreter.
     *
     * Lua 5.0-5.2 use the floating-point number representation in this initial
     * runtime slice. Lua 5.3 and later can retain signed 64-bit integer values
     * separately from floating-point values.
     *
     * Tables, closures, native functions and full userdata are managed reference
     * types. Copying one of those values copies its shared handle, not the
     * referenced object. Light userdata is a non-owning host pointer value.
     */
    class Value final
    {
    public:
        using Storage = std::variant<NilValue, bool, std::int64_t, double,
            std::string, TablePtr, ClosurePtr, NativeFunctionPtr, UserdataPtr,
            LightUserdata>;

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
        /** @brief Constructs a full-userdata reference. */
        Value(UserdataPtr value) noexcept;
        /** @brief Constructs a non-owning light-userdata value. */
        Value(LightUserdata value) noexcept;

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
        /** @brief Checks whether the value is full userdata. */
        [[nodiscard]] bool isUserdata() const noexcept;
        /** @brief Checks whether the value is light userdata. */
        [[nodiscard]] bool isLightUserdata() const noexcept;
        /** @brief Returns the Lua-visible type category. */
        [[nodiscard]] ValueType type() const noexcept;

        /** @brief Returns a pointer to the stored table, or null. */
        [[nodiscard]] TablePtr asTable() const noexcept;
        /** @brief Returns a pointer to the stored closure, or null. */
        [[nodiscard]] ClosurePtr asClosure() const noexcept;
        /** @brief Returns a pointer to the stored native function, or null. */
        [[nodiscard]] NativeFunctionPtr asNativeFunction() const noexcept;
        /** @brief Returns a pointer to the stored full userdata, or null. */
        [[nodiscard]] UserdataPtr asUserdata() const noexcept;
        /** @brief Returns the stored light-userdata pointer, or nullopt for another type. */
        [[nodiscard]] std::optional<LightUserdata> asLightUserdata() const noexcept;

    private:
        Storage storage_ = NilValue{};
    };

    /** @brief Hashable canonical representation of a valid Lua table key. */
    struct TableKey final
    {
        using Storage = std::variant<bool, std::int64_t, double, std::string,
            TablePtr, ClosurePtr, NativeFunctionPtr, UserdataPtr, LightUserdata>;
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
     * @brief Common interface for managed objects that participate in __gc.
     *
     * The heap uses this interface to finalize tables and full userdata using
     * the same ordering and resurrection rules without depending on VM types.
     */
    class FinalizableObject
    {
    public:
        virtual ~FinalizableObject() = default;
        [[nodiscard]] virtual bool isFinalizerRegistered() const noexcept = 0;
        [[nodiscard]] virtual bool isFinalized() const noexcept = 0;
        [[nodiscard]] virtual std::uint64_t finalizerOrder() const noexcept = 0;
        virtual void markFinalized() noexcept = 0;
        [[nodiscard]] virtual Value finalizerHandler() const = 0;
    };

    /**
     * @brief A basic hash-backed Lua table.
     *
     * Raw access is provided for implementation code that must bypass Lua
     * semantics. Regular indexing, assignment, operators, and calls are routed
     * through the runtime metamethod dispatcher in the VM.
     */
    struct Table final : GCObject, FinalizableObject
    {
        std::unordered_map<TableKey, Value, TableKeyHash> entries;
        TablePtr metatable;
        /** @brief Lua 5.0/5.1 compatibility length stored by table.setn. */
        std::optional<std::int64_t> legacyArrayLength;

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
        [[nodiscard]] bool isFinalizerRegistered() const noexcept override;
        /** @brief Returns whether its registered finalizer has already run. */
        [[nodiscard]] bool isFinalized() const noexcept override;
        /** @brief Gets the monotonic registration order used for reverse finalization. */
        [[nodiscard]] std::uint64_t finalizerOrder() const noexcept override;
        /** @brief Marks the registered finalizer as having run, even if it failed. */
        void markFinalized() noexcept override;
        /** @brief Gets the current __gc value from the table's metatable. */
        [[nodiscard]] Value finalizerHandler() const override;
        /** @brief Returns whether weak-key values use ephemeron semantics. */
        [[nodiscard]] bool usesEphemeronSemantics() const;

    private:
        LuaVersion languageVersion_ = LuaVersion::Lua55;
        std::uint64_t finalizerOrder_ = 0;
        bool finalizerRegistered_ = false;
        bool finalized_ = false;
    };

    /** @brief Releases the aligned storage backing one full userdata allocation. */
    struct UserdataStorageDeleter final
    {
        void operator()(std::byte* pointer) const noexcept;
    };

    /**
     * @brief Opaque, GC-managed full userdata allocated by the runtime.
     *
     * The byte buffer is owned by Lunara. Hosts may attach a destructor callback
     * for resources represented by that buffer. The callback must not throw.
     * Userdata has per-object metatables and supports __gc in every Lua version
     * represented by this runtime model.
     */
    struct Userdata final : GCObject, FinalizableObject
    {
        using Destructor = std::function<void(void*)>;

        explicit Userdata(std::size_t size = 0, std::string typeName = {});
        ~Userdata() noexcept override;

        /** @brief Returns the userdata's owned storage. */
        [[nodiscard]] void* data() noexcept;
        /** @brief Returns the userdata's owned storage. */
        [[nodiscard]] const void* data() const noexcept;
        /** @brief Returns the allocated storage size in bytes. */
        [[nodiscard]] std::size_t size() const noexcept;
        /** @brief Returns the host-facing descriptive type name. */
        [[nodiscard]] const std::string& typeName() const noexcept;
        /** @brief Installs a host-resource destructor called once when storage is reclaimed. */
        void setDestructor(Destructor destructor);
        /**
         * @brief Assigns the userdata metatable and registers a present __gc field.
         *
         * Full-userdata finalizers are supported from Lua 5.0 onward. The version
         * parameter keeps the host API aligned with Table::setMetatable and is
         * reserved for later version-specific userdata lifecycle rules.
         */
        void setMetatable(TablePtr value, LuaVersion version);

        /** @brief Traces the metatable and userdata user-value references. */
        void trace(GCVisitor visitor, void* context) const override;
        /** @brief Includes all physical references for transitional root accounting. */
        void traceAll(GCVisitor visitor, void* context) const override;
        /** @brief Releases references and invokes the host-resource destructor once. */
        void clearReferences() noexcept override;

        [[nodiscard]] bool isFinalizerRegistered() const noexcept override;
        [[nodiscard]] bool isFinalized() const noexcept override;
        [[nodiscard]] std::uint64_t finalizerOrder() const noexcept override;
        void markFinalized() noexcept override;
        [[nodiscard]] Value finalizerHandler() const override;

        TablePtr metatable;
        std::vector<Value> userValues;

    private:
        std::unique_ptr<std::byte[], UserdataStorageDeleter> storage_;
        std::size_t storageSize_ = 0;
        std::string typeName_;
        Destructor destructor_;
        std::uint64_t finalizerOrder_ = 0;
        bool finalizerRegistered_ = false;
        bool finalized_ = false;
        bool resourceDestroyed_ = false;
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

    /** @brief Returns the canonical Lua type name for a runtime type. */
    [[nodiscard]] const char* valueTypeName(ValueType type) noexcept;
}
