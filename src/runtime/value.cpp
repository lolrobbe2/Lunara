#include <runtime/value.hpp>
#include <runtime/closure.hpp>


#include <atomic>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>
#include <new>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace lunara::runtime
{
    namespace
    {
        std::atomic<std::uint64_t> nextFinalizerOrder{ 1 };

        void traceTableKey(const TableKey& key, GCVisitor visitor, void* context)
        {
            std::visit(
                [visitor, context](const auto& value)
                {
                    using T = std::decay_t<decltype(value)>;
                    if constexpr (std::is_same_v<T, TablePtr>
                        || std::is_same_v<T, NativeFunctionPtr>
                        || std::is_same_v<T, UserdataPtr>)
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

    Value::Value(UserdataPtr value) noexcept
        : storage_(std::move(value))
    {
    }

    Value::Value(LightUserdata value) noexcept
        : storage_(value)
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
    bool Value::isUserdata() const noexcept { return std::holds_alternative<UserdataPtr>(storage_); }
    bool Value::isLightUserdata() const noexcept { return std::holds_alternative<LightUserdata>(storage_); }

    ValueType Value::type() const noexcept
    {
        if (isNil()) return ValueType::Nil;
        if (isBoolean()) return ValueType::Boolean;
        if (isNumber()) return ValueType::Number;
        if (isString()) return ValueType::String;
        if (isTable()) return ValueType::Table;
        if (isClosure() || isNativeFunction()) return ValueType::Function;
        if (isUserdata()) return ValueType::Userdata;
        if (isLightUserdata()) return ValueType::LightUserdata;
        return ValueType::Nil;
    }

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

    UserdataPtr Value::asUserdata() const noexcept
    {
        const UserdataPtr* value = std::get_if<UserdataPtr>(&storage_);
        return value == nullptr ? nullptr : *value;
    }

    std::optional<LightUserdata> Value::asLightUserdata() const noexcept
    {
        const LightUserdata* value = std::get_if<LightUserdata>(&storage_);
        return value == nullptr ? std::nullopt : std::optional<LightUserdata>(*value);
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
        if (const UserdataPtr* userdata = std::get_if<UserdataPtr>(&value.storage()))
        {
            return TableKey{ *userdata };
        }
        if (const LightUserdata* light = std::get_if<LightUserdata>(&value.storage()))
        {
            return TableKey{ *light };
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
                if constexpr (std::is_same_v<T, LightUserdata>)
                {
                    return std::hash<void*>{}(value.pointer);
                }
                else
                {
                    return std::hash<T>{}(value);
                }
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

    void Table::setMetatable(TablePtr value, LuaVersion version)
    {
        languageVersion_ = version;
        metatable = std::move(value);

        // Lua 5.2 introduced table finalizers. The object is registered when
        // its metatable is assigned, not when __gc is added later.
        if (isAtLeast(version, LuaVersion::Lua52)
            && metatable
            && !metatable->rawGet(Value("__gc")).isNil()
            && (!finalizerRegistered_ || finalized_))
        {
            // Reinstalling a finalizable metatable after its previous finalizer
            // ran registers the object for another finalization cycle.
            finalizerRegistered_ = true;
            finalized_ = false;
            finalizerOrder_ = nextFinalizerOrder.fetch_add(1, std::memory_order_relaxed);
            pinForFinalization();
        }
    }

    Value Table::finalizerHandler() const
    {
        return metatable ? metatable->rawGet(Value("__gc")) : Value::nil();
    }

    WeakTableMode Table::weakMode() const
    {
        WeakTableMode mode;
        if (!metatable)
        {
            return mode;
        }

        const Value modeValue = metatable->rawGet(Value("__mode"));
        const std::string* modeText = std::get_if<std::string>(&modeValue.storage());
        if (modeText == nullptr)
        {
            return mode;
        }

        // Lua 5.0-5.3 define __mode by the presence of 'k'/'v'. Lua 5.4+
        // specifies exactly "k", "v", or "kv" as valid mode strings.
        if (isAtLeast(languageVersion_, LuaVersion::Lua54))
        {
            mode.weakKeys = *modeText == "k" || *modeText == "kv";
            mode.weakValues = *modeText == "v" || *modeText == "kv";
            return mode;
        }

        mode.weakKeys = modeText->find('k') != std::string::npos;
        mode.weakValues = modeText->find('v') != std::string::npos;
        return mode;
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

        const WeakTableMode mode = weakMode();
        const bool ephemeron = mode.weakKeys && !mode.weakValues
            && isAtLeast(languageVersion_, LuaVersion::Lua52);

        for (const auto& [key, value] : entries)
        {
            if (!mode.weakKeys)
            {
                traceTableKey(key, visitor, context);
            }

            // Before Lua 5.2, weak-key tables still kept their values alive.
            // Lua 5.2+ uses ephemeron semantics: values are visited separately
            // only after the collector proves the key is reachable.
            if (!mode.weakValues && !ephemeron)
            {
                traceValueReferences(value, visitor, context);
            }
        }
    }

    void Table::traceAll(GCVisitor visitor, void* context) const
    {
        if (visitor == nullptr)
        {
            return;
        }

        if (metatable)
        {
            visitor(metatable.get(), context);
        }

        // Count all shared handles, including weak fields. The collector uses
        // this pass only to distinguish externally held roots from internal
        // shared_ptr ownership; weak edges are excluded from the mark pass.
        for (const auto& [key, value] : entries)
        {
            traceTableKey(key, visitor, context);
            traceValueReferences(value, visitor, context);
        }
    }

    bool Table::isFinalizerRegistered() const noexcept
    {
        return finalizerRegistered_;
    }

    bool Table::isFinalized() const noexcept
    {
        return finalized_;
    }

    std::uint64_t Table::finalizerOrder() const noexcept
    {
        return finalizerOrder_;
    }

    void Table::markFinalized() noexcept
    {
        finalized_ = true;
    }

    bool Table::usesEphemeronSemantics() const
    {
        const WeakTableMode mode = weakMode();
        return mode.weakKeys && !mode.weakValues
            && isAtLeast(languageVersion_, LuaVersion::Lua52);
    }

    void Table::clearReferences() noexcept
    {
        entries.clear();
        metatable.reset();
    }

    void UserdataStorageDeleter::operator()(std::byte* pointer) const noexcept
    {
        if (pointer != nullptr)
        {
            ::operator delete(pointer, std::align_val_t{ alignof(std::max_align_t) });
        }
    }

    Userdata::Userdata(std::size_t size, std::string typeName)
        : storageSize_(size), typeName_(std::move(typeName))
    {
        if (size != 0)
        {
            storage_.reset(static_cast<std::byte*>(::operator new(
                size, std::align_val_t{ alignof(std::max_align_t) })));
            std::memset(storage_.get(), 0, size);
        }
    }

    Userdata::~Userdata() noexcept
    {
        clearReferences();
    }

    void* Userdata::data() noexcept
    {
        return storage_.get();
    }

    const void* Userdata::data() const noexcept
    {
        return storage_.get();
    }

    std::size_t Userdata::size() const noexcept
    {
        return storageSize_;
    }

    const std::string& Userdata::typeName() const noexcept
    {
        return typeName_;
    }

    void Userdata::setDestructor(Destructor destructor)
    {
        if (resourceDestroyed_)
        {
            throw std::logic_error("Cannot set a destructor after userdata storage was reclaimed.");
        }
        destructor_ = std::move(destructor);
    }

    void Userdata::setMetatable(TablePtr value, LuaVersion version)
    {
        metatable = std::move(value);
        if (metatable && !metatable->rawGet(Value("__gc")).isNil()
            && (!finalizerRegistered_ || finalized_))
        {
            finalizerRegistered_ = true;
            finalized_ = false;
            finalizerOrder_ = nextFinalizerOrder.fetch_add(1, std::memory_order_relaxed);
            pinForFinalization();
        }
        (void)version;
    }

    void Userdata::trace(GCVisitor visitor, void* context) const
    {
        if (visitor == nullptr)
        {
            return;
        }
        if (metatable)
        {
            visitor(metatable.get(), context);
        }
        for (const Value& value : userValues)
        {
            traceValueReferences(value, visitor, context);
        }
    }

    void Userdata::traceAll(GCVisitor visitor, void* context) const
    {
        trace(visitor, context);
    }

    void Userdata::clearReferences() noexcept
    {
        if (!resourceDestroyed_)
        {
            resourceDestroyed_ = true;
            if (destructor_ && data() != nullptr)
            {
                try
                {
                    destructor_(data());
                }
                catch (...)
                {
                    // Host destructors are required not to throw; the runtime
                    // suppresses violations because GC sweeping is noexcept.
                }
            }
        }
        destructor_ = {};
        userValues.clear();
        metatable.reset();
        storage_.reset();
        storageSize_ = 0;
        typeName_.clear();
    }

    bool Userdata::isFinalizerRegistered() const noexcept
    {
        return finalizerRegistered_;
    }

    bool Userdata::isFinalized() const noexcept
    {
        return finalized_;
    }

    std::uint64_t Userdata::finalizerOrder() const noexcept
    {
        return finalizerOrder_;
    }

    void Userdata::markFinalized() noexcept
    {
        finalized_ = true;
    }

    Value Userdata::finalizerHandler() const
    {
        return metatable ? metatable->rawGet(Value("__gc")) : Value::nil();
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

    const GCObject* managedObjectFromTableKey(const TableKey& key) noexcept
    {
        return std::visit(
            [](const auto& value) -> const GCObject*
            {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, TablePtr>
                    || std::is_same_v<T, ClosurePtr>
                    || std::is_same_v<T, NativeFunctionPtr>
                    || std::is_same_v<T, UserdataPtr>)
                {
                    return value.get();
                }
                return nullptr;
            },
            key.storage);
    }

    const GCObject* managedObjectFromValue(const Value& value) noexcept
    {
        if (const TablePtr* table = std::get_if<TablePtr>(&value.storage()))
        {
            return table->get();
        }
        if (const ClosurePtr* closure = std::get_if<ClosurePtr>(&value.storage()))
        {
            return closure->get();
        }
        if (const NativeFunctionPtr* native = std::get_if<NativeFunctionPtr>(&value.storage()))
        {
            return native->get();
        }
        if (const UserdataPtr* userdata = std::get_if<UserdataPtr>(&value.storage()))
        {
            return userdata->get();
        }
        return nullptr;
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
        else if (const UserdataPtr* userdata = std::get_if<UserdataPtr>(&value.storage()))
        {
            if (*userdata) visitor(userdata->get(), context);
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
                    || std::is_same_v<First, NativeFunctionPtr>
                    || std::is_same_v<First, UserdataPtr>)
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
        if (const UserdataPtr userdata = value.asUserdata())
        {
            return userdata->typeName().empty() ? "userdata" : userdata->typeName();
        }
        if (value.isLightUserdata()) return "lightuserdata";
        return "unknown";
    }

    const char* valueTypeName(ValueType type) noexcept
    {
        switch (type)
        {
            case ValueType::Nil: return "nil";
            case ValueType::Boolean: return "boolean";
            case ValueType::Number: return "number";
            case ValueType::String: return "string";
            case ValueType::Table: return "table";
            case ValueType::Function: return "function";
            case ValueType::Userdata: return "userdata";
            case ValueType::LightUserdata: return "userdata";
            case ValueType::Thread: return "thread";
            case ValueType::Count: break;
        }
        return "unknown";
    }
}
