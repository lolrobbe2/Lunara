#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include <runtime/language_features.hpp>
#include <runtime/value.hpp>

namespace lunara::runtime
{
    /** @brief Arithmetic and bitwise operations supported by the Lua numeric model. */
    enum class NumericOperation : std::uint8_t
    {
        Add,
        Subtract,
        Multiply,
        Divide,
        FloorDivide,
        Modulo,
        Power,
        BitwiseAnd,
        BitwiseOr,
        BitwiseXor,
        ShiftLeft,
        ShiftRight,
        Negate,
        BitwiseNot
    };

    /** @brief Failure categories returned by numeric parsing and operations. */
    enum class NumericError : std::uint8_t
    {
        None,
        InvalidLiteral,
        InvalidOperand,
        IntegerConversionFailed,
        DivisionByZero,
        UnsupportedOperation
    };

    /** @brief Result of parsing or evaluating a numeric operation. */
    struct NumericResult final
    {
        Value value;
        NumericError error = NumericError::None;

        /** @brief Returns true when the operation produced a value. */
        [[nodiscard]] explicit operator bool() const noexcept
        {
            return error == NumericError::None;
        }
    };

    /**
     * @brief Implements version-selected Lua numeric representation and semantics.
     *
     * Lua 5.0 through 5.2 use one floating-point number representation. Lua 5.3
     * and later use signed 64-bit integers and double-precision floats. This
     * class centralizes numeral parsing, conversions, arithmetic, bitwise
     * operations, comparisons and deterministic number formatting.
     *
     * The runtime targets the standard Lua configuration: 64-bit integers and
     * IEEE-754 binary64 floating-point numbers. Lua builds configured with
     * LUA_32BITS or non-default floating-point formats are not modelled here.
     */
    class NumericSemantics final
    {
    public:
        /** @brief Creates numeric rules for the selected Lua language version. */
        explicit NumericSemantics(LuaVersion version) noexcept;

        /** @brief Gets the Lua version associated with this numeric model. */
        [[nodiscard]] LuaVersion version() const noexcept;

        /** @brief Returns true for Lua 5.3 and later, which have integer/float subtypes. */
        [[nodiscard]] bool hasIntegerSubtype() const noexcept;

        /**
         * @brief Converts host-created integer values to the legacy number representation.
         *
         * Lua 5.0–5.2 expose only floating-point numbers. This function should be
         * applied to values entering a legacy-version VM from host APIs.
         */
        [[nodiscard]] Value normalize(const Value& value) const;

        /**
         * @brief Parses a source numeral using the selected version's lexical rules.
         *
         * The input is expected to be the unsigned numeral token; unary signs are
         * separate Lua operators. Lua 5.0 accepts decimal numerals, 5.1 adds
         * hexadecimal integers, and 5.2 adds hexadecimal floating-point numerals.
         */
        [[nodiscard]] NumericResult parseLiteral(std::string_view text) const;

        /**
         * @brief Parses a number string using runtime conversion rules.
         *
         * Leading/trailing ASCII whitespace and an optional sign are accepted.
         * This is the numeric conversion used by `tonumber`-like operations.
         */
        [[nodiscard]] NumericResult parseString(std::string_view text) const;

        /** @brief Converts an integer or integral in-range float to a Lua integer. */
        [[nodiscard]] std::optional<std::int64_t> toInteger(const Value& value) const noexcept;

        /** @brief Converts an integer or float value to binary64. */
        [[nodiscard]] std::optional<double> toFloat(const Value& value) const noexcept;

        /**
         * @brief Applies a binary arithmetic or bitwise operation.
         *
         * String-to-number coercion is applied for core arithmetic in Lua 5.0–5.3.
         * Lua 5.4+ leaves that compatibility coercion to library metamethods.
         */
        [[nodiscard]] NumericResult binary(
            NumericOperation operation,
            const Value& left,
            const Value& right) const;

        /** @brief Applies unary negation or bitwise NOT. */
        [[nodiscard]] NumericResult unary(
            NumericOperation operation,
            const Value& operand) const;

        /**
         * @brief Compares two numeric values without lossy mixed int/float conversion.
         *
         * Returns -1, 0, or 1. Returns std::nullopt for non-numbers or unordered
         * comparisons involving NaN.
         */
        [[nodiscard]] std::optional<int> compare(
            const Value& left,
            const Value& right) const noexcept;

        /**
         * @brief Formats a numeric value for ordinary runtime string conversion.
         *
         * Float values that look integral receive a `.0` suffix in Lua 5.3+.
         * Lua does not specify a portable exact format, so this implementation
         * uses locale-independent, round-trippable formatting.
         */
        [[nodiscard]] std::string format(const Value& value) const;

        /** @brief Returns a human-readable description for a numeric error. */
        [[nodiscard]] static std::string_view errorMessage(NumericError error) noexcept;

    private:
        LuaVersion version_;

        [[nodiscard]] std::optional<Value> coerceArithmeticOperand(const Value& value) const;
        [[nodiscard]] std::optional<std::int64_t> coerceBitwiseOperand(const Value& value) const;
    };
}
