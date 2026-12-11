#pragma once

#include <array>
#include <cstddef>

#include <runtime/value.hpp>

namespace lunara::runtime
{
    /**
     * @brief Stores metatables associated with Lua's primitive runtime types.
     *
     * Tables and full userdata use per-object metatables. Primitive values and
     * light userdata use a per-type metatable. The registry belongs to one
     * interpreter state and is not shared globally.
     */
    class RuntimeTypeRegistry final
    {
    public:
        RuntimeTypeRegistry() = default;
        RuntimeTypeRegistry(const RuntimeTypeRegistry&) = delete;
        RuntimeTypeRegistry& operator=(const RuntimeTypeRegistry&) = delete;

        /**
         * @brief Installs or clears the metatable for one Lua type.
         *
         * @param type Lua-visible type category.
         * @param metatable Metatable to install, or null to clear it.
         * @return False when type is the Count sentinel; true otherwise.
         */
        [[nodiscard]] bool setTypeMetatable(ValueType type, TablePtr metatable) noexcept;

        /** @brief Returns a type-wide metatable, or null when none is installed. */
        [[nodiscard]] TablePtr typeMetatable(ValueType type) const noexcept;

        /**
         * @brief Resolves the effective metatable for a runtime value.
         *
         * Tables and full userdata return only their per-object metatable.
         * Primitive values and light userdata use the type-wide registry.
         */
        [[nodiscard]] TablePtr metatableFor(const Value& value) const noexcept;

        /** @brief Clears all type-wide metatables. */
        void clear() noexcept;

    private:
        static constexpr std::size_t TypeCount = static_cast<std::size_t>(ValueType::Count);
        std::array<TablePtr, TypeCount> metatables_{};
    };
}
