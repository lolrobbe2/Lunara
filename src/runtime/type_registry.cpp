#include <runtime/type_registry.hpp>

#include <utility>

namespace lunara::runtime
{
    bool RuntimeTypeRegistry::setTypeMetatable(ValueType type, TablePtr metatable) noexcept
    {
        const std::size_t index = static_cast<std::size_t>(type);
        if (index >= metatables_.size()
            || type == ValueType::Table
            || type == ValueType::Userdata)
        {
            return false;
        }
        metatables_[index] = std::move(metatable);
        return true;
    }

    TablePtr RuntimeTypeRegistry::typeMetatable(ValueType type) const noexcept
    {
        const std::size_t index = static_cast<std::size_t>(type);
        return index >= metatables_.size() ? nullptr : metatables_[index];
    }

    TablePtr RuntimeTypeRegistry::metatableFor(const Value& value) const noexcept
    {
        if (const TablePtr table = value.asTable())
        {
            return table->metatable;
        }
        if (const UserdataPtr userdata = value.asUserdata())
        {
            return userdata->metatable;
        }
        return typeMetatable(value.type());
    }

    void RuntimeTypeRegistry::clear() noexcept
    {
        for (TablePtr& metatable : metatables_)
        {
            metatable.reset();
        }
    }
}
