#include <runtime/numeric.hpp>

#include <bit>
#include <charconv>
#include <cmath>
#include <cctype>
#include <limits>
#include <system_error>
#include <type_traits>

namespace lunara::runtime
{
    namespace
    {
        constexpr std::int64_t MinimumInteger = std::numeric_limits<std::int64_t>::min();
        constexpr std::int64_t MaximumInteger = std::numeric_limits<std::int64_t>::max();
        constexpr std::uint64_t SignBit = std::uint64_t{ 1 } << 63U;

        [[nodiscard]] bool isAsciiSpace(char value) noexcept
        {
            return value == ' ' || value == '\t' || value == '\n'
                || value == '\r' || value == '\f' || value == '\v';
        }

        [[nodiscard]] bool isDecimalDigit(char value) noexcept
        {
            return value >= '0' && value <= '9';
        }

        [[nodiscard]] int hexValue(char value) noexcept
        {
            if (value >= '0' && value <= '9') return value - '0';
            if (value >= 'a' && value <= 'f') return value - 'a' + 10;
            if (value >= 'A' && value <= 'F') return value - 'A' + 10;
            return -1;
        }

        [[nodiscard]] std::string_view trimAscii(std::string_view text) noexcept
        {
            while (!text.empty() && isAsciiSpace(text.front())) text.remove_prefix(1);
            while (!text.empty() && isAsciiSpace(text.back())) text.remove_suffix(1);
            return text;
        }

        /** @brief Validates the decimal grammar without accepting trailing characters. */
        [[nodiscard]] bool isDecimalNumeral(std::string_view text, bool allowSign) noexcept
        {
            if (text.empty()) return false;
            if (allowSign && (text.front() == '+' || text.front() == '-'))
            {
                text.remove_prefix(1);
            }
            if (text.empty()) return false;

            std::size_t digits = 0;
            while (!text.empty() && isDecimalDigit(text.front()))
            {
                ++digits;
                text.remove_prefix(1);
            }

            if (!text.empty() && text.front() == '.')
            {
                text.remove_prefix(1);
                while (!text.empty() && isDecimalDigit(text.front()))
                {
                    ++digits;
                    text.remove_prefix(1);
                }
            }

            if (digits == 0) return false;
            if (!text.empty() && (text.front() == 'e' || text.front() == 'E'))
            {
                text.remove_prefix(1);
                if (!text.empty() && (text.front() == '+' || text.front() == '-'))
                {
                    text.remove_prefix(1);
                }
                const std::size_t exponentStart = text.size();
                while (!text.empty() && isDecimalDigit(text.front())) text.remove_prefix(1);
                if (exponentStart == text.size()) return false;
            }
            return text.empty();
        }

        /** @brief Validates hexadecimal integer and, when enabled, hexadecimal float syntax. */
        [[nodiscard]] bool isHexNumeral(
            std::string_view text,
            bool allowSign,
            bool allowHexFloat) noexcept
        {
            if (allowSign && !text.empty() && (text.front() == '+' || text.front() == '-'))
            {
                text.remove_prefix(1);
            }
            if (text.size() < 3 || text[0] != '0'
                || (text[1] != 'x' && text[1] != 'X'))
            {
                return false;
            }
            text.remove_prefix(2);

            std::size_t digits = 0;
            while (!text.empty() && hexValue(text.front()) >= 0)
            {
                ++digits;
                text.remove_prefix(1);
            }

            if (!text.empty() && text.front() == '.')
            {
                if (!allowHexFloat) return false;
                text.remove_prefix(1);
                while (!text.empty() && hexValue(text.front()) >= 0)
                {
                    ++digits;
                    text.remove_prefix(1);
                }
            }
            if (digits == 0) return false;

            if (!text.empty() && (text.front() == 'p' || text.front() == 'P'))
            {
                if (!allowHexFloat) return false;
                text.remove_prefix(1);
                if (!text.empty() && (text.front() == '+' || text.front() == '-'))
                {
                    text.remove_prefix(1);
                }
                const std::size_t exponentStart = text.size();
                while (!text.empty() && isDecimalDigit(text.front())) text.remove_prefix(1);
                if (exponentStart == text.size()) return false;
            }
            return text.empty();
        }

        /** @brief Parses a decimal integer magnitude with exact signed-range checking. */
        [[nodiscard]] std::optional<std::int64_t> parseDecimalInteger(
            std::string_view text,
            bool allowSign) noexcept
        {
            bool negative = false;
            if (allowSign && !text.empty() && (text.front() == '+' || text.front() == '-'))
            {
                negative = text.front() == '-';
                text.remove_prefix(1);
            }
            if (text.empty()) return std::nullopt;

            const std::uint64_t limit = negative
                ? SignBit
                : static_cast<std::uint64_t>(MaximumInteger);
            std::uint64_t magnitude = 0;
            for (const char digit : text)
            {
                if (!isDecimalDigit(digit)) return std::nullopt;
                const std::uint64_t value = static_cast<std::uint64_t>(digit - '0');
                if (magnitude > (limit - value) / 10U) return std::nullopt;
                magnitude = magnitude * 10U + value;
            }

            const std::uint64_t bits = negative ? (std::uint64_t{ 0 } - magnitude) : magnitude;
            return std::bit_cast<std::int64_t>(bits);
        }

        /** @brief Parses a hexadecimal integer with Lua's modulo-2^64 wrapping rule. */
        [[nodiscard]] std::optional<std::int64_t> parseHexInteger(
            std::string_view text,
            bool allowSign) noexcept
        {
            bool negative = false;
            if (allowSign && !text.empty() && (text.front() == '+' || text.front() == '-'))
            {
                negative = text.front() == '-';
                text.remove_prefix(1);
            }
            if (text.size() < 3 || text[0] != '0'
                || (text[1] != 'x' && text[1] != 'X'))
            {
                return std::nullopt;
            }
            text.remove_prefix(2);
            if (text.empty()) return std::nullopt;

            std::uint64_t magnitude = 0;
            for (const char digit : text)
            {
                const int value = hexValue(digit);
                if (value < 0) return std::nullopt;
                magnitude = magnitude * 16U + static_cast<std::uint64_t>(value);
            }
            const std::uint64_t bits = negative ? (std::uint64_t{ 0 } - magnitude) : magnitude;
            return std::bit_cast<std::int64_t>(bits);
        }

        /** @brief Converts a validated decimal or hexadecimal float to binary64. */
        [[nodiscard]] std::optional<double> parseFloating(std::string_view text) noexcept
        {
            if (text.empty()) return std::nullopt;

            if (text.front() == '+')
            {
                text.remove_prefix(1);
            }
            if (text.empty()) return std::nullopt;

            const bool negative = text.front() == '-';
            const std::size_t signLength = negative ? 1U : 0U;
            const bool hexadecimal = text.size() >= signLength + 2U
                && text[signLength] == '0'
                && (text[signLength + 1U] == 'x' || text[signLength + 1U] == 'X');

            std::string transformed;
            std::chars_format format = std::chars_format::general;
            if (hexadecimal)
            {
                transformed.reserve(text.size());
                if (negative) transformed.push_back('-');
                transformed.append(text.substr(signLength + 2U));
                text = transformed;
                format = std::chars_format::hex;
            }

            double value = 0.0;
            const char* first = text.data();
            const char* last = text.data() + text.size();
            const std::from_chars_result parsed = std::from_chars(first, last, value, format);
            if (parsed.ec == std::errc{} && parsed.ptr == last)
            {
                return value;
            }

            if (parsed.ec == std::errc::result_out_of_range && parsed.ptr == last)
            {
                // from_chars intentionally reports range errors instead of returning
                // infinity or a signed zero. Lua's strtod-based reader accepts those
                // IEEE-754 results, so preserve that observable numeric behaviour.
                long double wide = 0.0L;
                const std::from_chars_result wideParsed = std::from_chars(
                    first, last, wide, format);
                if (wideParsed.ec == std::errc{} && wideParsed.ptr == last)
                {
                    return static_cast<double>(wide);
                }

                // On platforms where long double has binary64 range, classify using
                // the explicit exponent as a conservative fallback.
                int exponent = 0;
                bool exponentFound = false;
                const char exponentMarker = hexadecimal ? 'p' : 'e';
                for (std::size_t index = 0; index < text.size(); ++index)
                {
                    if (text[index] == exponentMarker || text[index] == static_cast<char>(exponentMarker - 32))
                    {
                        const std::string_view exponentText = text.substr(index + 1U);
                        const std::from_chars_result exponentParsed = std::from_chars(
                            exponentText.data(), exponentText.data() + exponentText.size(), exponent);
                        exponentFound = exponentParsed.ec == std::errc{};
                        break;
                    }
                }
                if (!exponentFound) exponent = 0;
                const bool overflow = hexadecimal ? exponent > 1023 : exponent > 308;
                const bool underflow = hexadecimal ? exponent < -1075 : exponent < -324;
                if (overflow)
                {
                    return negative ? -std::numeric_limits<double>::infinity()
                                    : std::numeric_limits<double>::infinity();
                }
                if (underflow)
                {
                    return negative ? -0.0 : 0.0;
                }
            }
            return std::nullopt;
        }

        [[nodiscard]] std::int64_t wrapAdd(std::int64_t left, std::int64_t right) noexcept
        {
            return std::bit_cast<std::int64_t>(
                std::bit_cast<std::uint64_t>(left) + std::bit_cast<std::uint64_t>(right));
        }

        [[nodiscard]] std::int64_t wrapSubtract(std::int64_t left, std::int64_t right) noexcept
        {
            return std::bit_cast<std::int64_t>(
                std::bit_cast<std::uint64_t>(left) - std::bit_cast<std::uint64_t>(right));
        }

        [[nodiscard]] std::int64_t wrapMultiply(std::int64_t left, std::int64_t right) noexcept
        {
            return std::bit_cast<std::int64_t>(
                std::bit_cast<std::uint64_t>(left) * std::bit_cast<std::uint64_t>(right));
        }

        [[nodiscard]] std::int64_t wrapNegate(std::int64_t value) noexcept
        {
            return std::bit_cast<std::int64_t>(std::uint64_t{ 0 }
                - std::bit_cast<std::uint64_t>(value));
        }

        [[nodiscard]] std::int64_t floorDivideInteger(
            std::int64_t left,
            std::int64_t right) noexcept
        {
            if (left == MinimumInteger && right == -1) return MinimumInteger;
            std::int64_t quotient = left / right;
            const std::int64_t remainder = left % right;
            if (remainder != 0 && ((remainder < 0) != (right < 0))) --quotient;
            return quotient;
        }

        [[nodiscard]] std::int64_t moduloInteger(
            std::int64_t left,
            std::int64_t right) noexcept
        {
            if (left == MinimumInteger && right == -1) return 0;
            std::int64_t remainder = left % right;
            if (remainder != 0 && ((remainder < 0) != (right < 0))) remainder += right;
            return remainder;
        }

        [[nodiscard]] std::int64_t applyShift(
            std::int64_t value,
            std::int64_t displacement,
            bool leftShift) noexcept
        {
            const std::uint64_t bits = std::bit_cast<std::uint64_t>(value);
            const std::uint64_t shift = displacement < 0
                ? static_cast<std::uint64_t>(-(displacement + 1)) + 1U
                : static_cast<std::uint64_t>(displacement);
            const bool effectiveLeft = displacement < 0 ? !leftShift : leftShift;
            if (shift >= 64U) return 0;
            const std::uint64_t result = effectiveLeft ? (bits << shift) : (bits >> shift);
            return std::bit_cast<std::int64_t>(result);
        }

        [[nodiscard]] std::optional<int> compareIntegerAndFloat(
            std::int64_t integer,
            double number) noexcept
        {
            if (std::isnan(number)) return std::nullopt;
            if (number < static_cast<double>(MinimumInteger)) return 1;
            if (number >= -static_cast<double>(MinimumInteger)) return -1;

            const std::int64_t truncated = static_cast<std::int64_t>(number);
            if (integer < truncated) return -1;
            if (integer > truncated) return 1;

            const double truncatedAsFloat = static_cast<double>(truncated);
            if (number > truncatedAsFloat) return -1;
            if (number < truncatedAsFloat) return 1;
            return 0;
        }

    }

    NumericSemantics::NumericSemantics(LuaVersion version) noexcept
        : version_(version)
    {
    }

    LuaVersion NumericSemantics::version() const noexcept
    {
        return version_;
    }

    bool NumericSemantics::hasIntegerSubtype() const noexcept
    {
        return isAtLeast(version_, LuaVersion::Lua53);
    }

    Value NumericSemantics::normalize(const Value& value) const
    {
        if (!hasIntegerSubtype() && value.isInteger())
        {
            return Value(static_cast<double>(std::get<std::int64_t>(value.storage())));
        }
        return value;
    }

    NumericResult NumericSemantics::parseLiteral(std::string_view text) const
    {
        if (text.empty()) return { Value::nil(), NumericError::InvalidLiteral };

        const bool hexadecimal = text.size() >= 2U
            && text[0] == '0' && (text[1] == 'x' || text[1] == 'X');
        if (hexadecimal)
        {
            if (!isAtLeast(version_, LuaVersion::Lua51))
            {
                return { Value::nil(), NumericError::InvalidLiteral };
            }
            const bool hexFloatAllowed = isAtLeast(version_, LuaVersion::Lua52);
            if (!isHexNumeral(text, false, hexFloatAllowed))
            {
                return { Value::nil(), NumericError::InvalidLiteral };
            }

            const bool hasFloatSyntax = text.find('.') != std::string_view::npos
                || text.find('p') != std::string_view::npos
                || text.find('P') != std::string_view::npos;
            if (hasIntegerSubtype() && !hasFloatSyntax)
            {
                const std::optional<std::int64_t> integer = parseHexInteger(text, false);
                if (integer.has_value()) return { Value(*integer), NumericError::None };
            }
            const std::optional<double> number = parseFloating(text);
            if (number.has_value()) return { Value(*number), NumericError::None };
            return { Value::nil(), NumericError::InvalidLiteral };
        }

        if (!isDecimalNumeral(text, false))
        {
            return { Value::nil(), NumericError::InvalidLiteral };
        }

        const bool hasFloatSyntax = text.find('.') != std::string_view::npos
            || text.find('e') != std::string_view::npos
            || text.find('E') != std::string_view::npos;
        if (hasIntegerSubtype() && !hasFloatSyntax)
        {
            const std::optional<std::int64_t> integer = parseDecimalInteger(text, false);
            if (integer.has_value()) return { Value(*integer), NumericError::None };
            // Standard Lua 5.3.3+ and later read overflowing decimal integer
            // numerals as floats. Earlier 5.3 patch releases wrapped them.
        }

        const std::optional<double> number = parseFloating(text);
        if (number.has_value()) return { Value(*number), NumericError::None };
        return { Value::nil(), NumericError::InvalidLiteral };
    }

    NumericResult NumericSemantics::parseString(std::string_view text) const
    {
        text = trimAscii(text);
        if (text.empty()) return { Value::nil(), NumericError::InvalidLiteral };

        const bool hexadecimal = text.size() >= 3U
            && (text[0] == '+' || text[0] == '-' ? text.size() >= 4U : true)
            && text[(text[0] == '+' || text[0] == '-') ? 1U : 0U] == '0'
            && (text[(text[0] == '+' || text[0] == '-') ? 2U : 1U] == 'x'
                || text[(text[0] == '+' || text[0] == '-') ? 2U : 1U] == 'X');
        const bool hexFloatAllowed = isAtLeast(version_, LuaVersion::Lua52);

        if (hexadecimal)
        {
            if (!isAtLeast(version_, LuaVersion::Lua51)
                || !isHexNumeral(text, true, hexFloatAllowed))
            {
                return { Value::nil(), NumericError::InvalidLiteral };
            }
            const bool hasFloatSyntax = text.find('.') != std::string_view::npos
                || text.find('p') != std::string_view::npos
                || text.find('P') != std::string_view::npos;
            if (hasIntegerSubtype() && !hasFloatSyntax)
            {
                const std::optional<std::int64_t> integer = parseHexInteger(text, true);
                if (integer.has_value()) return { Value(*integer), NumericError::None };
            }
            const std::optional<double> number = parseFloating(text);
            if (number.has_value()) return { Value(*number), NumericError::None };
            return { Value::nil(), NumericError::InvalidLiteral };
        }

        if (!isDecimalNumeral(text, true))
        {
            return { Value::nil(), NumericError::InvalidLiteral };
        }

        const std::size_t signLength = (!text.empty() && (text.front() == '+' || text.front() == '-')) ? 1U : 0U;
        const std::string_view unsignedText = text.substr(signLength);
        const bool hasFloatSyntax = unsignedText.find('.') != std::string_view::npos
            || unsignedText.find('e') != std::string_view::npos
            || unsignedText.find('E') != std::string_view::npos;
        if (hasIntegerSubtype() && !hasFloatSyntax)
        {
            const std::optional<std::int64_t> integer = parseDecimalInteger(text, true);
            if (integer.has_value()) return { Value(*integer), NumericError::None };
        }

        const std::optional<double> number = parseFloating(text);
        if (number.has_value()) return { Value(*number), NumericError::None };
        return { Value::nil(), NumericError::InvalidLiteral };
    }

    std::optional<std::int64_t> NumericSemantics::toInteger(const Value& value) const noexcept
    {
        if (const std::int64_t* integer = std::get_if<std::int64_t>(&value.storage()))
        {
            return *integer;
        }
        if (const double* number = std::get_if<double>(&value.storage()))
        {
            if (!std::isfinite(*number) || std::trunc(*number) != *number
                || *number < static_cast<double>(MinimumInteger)
                || *number >= -static_cast<double>(MinimumInteger))
            {
                return std::nullopt;
            }
            return static_cast<std::int64_t>(*number);
        }
        return std::nullopt;
    }

    std::optional<double> NumericSemantics::toFloat(const Value& value) const noexcept
    {
        if (const std::int64_t* integer = std::get_if<std::int64_t>(&value.storage()))
        {
            return static_cast<double>(*integer);
        }
        if (const double* number = std::get_if<double>(&value.storage()))
        {
            return *number;
        }
        return std::nullopt;
    }

    std::optional<Value> NumericSemantics::coerceArithmeticOperand(const Value& value) const
    {
        if (value.isNumber()) return normalize(value);
        if (value.isString() && !isAtLeast(version_, LuaVersion::Lua54))
        {
            const NumericResult parsed = parseString(std::get<std::string>(value.storage()));
            if (parsed) return parsed.value;
        }
        return std::nullopt;
    }

    std::optional<std::int64_t> NumericSemantics::coerceBitwiseOperand(const Value& value) const
    {
        if (const std::optional<std::int64_t> integer = toInteger(value)) return integer;
        if (value.isString() && !isAtLeast(version_, LuaVersion::Lua54))
        {
            const NumericResult parsed = parseString(std::get<std::string>(value.storage()));
            if (parsed)
            {
                return toInteger(parsed.value);
            }
        }
        return std::nullopt;
    }

    NumericResult NumericSemantics::binary(
        NumericOperation operation,
        const Value& left,
        const Value& right) const
    {
        const bool bitwise = operation == NumericOperation::BitwiseAnd
            || operation == NumericOperation::BitwiseOr
            || operation == NumericOperation::BitwiseXor
            || operation == NumericOperation::ShiftLeft
            || operation == NumericOperation::ShiftRight;
        if (bitwise && !hasIntegerSubtype())
        {
            return { Value::nil(), NumericError::UnsupportedOperation };
        }
        if (operation == NumericOperation::FloorDivide && !hasIntegerSubtype())
        {
            return { Value::nil(), NumericError::UnsupportedOperation };
        }

        if (bitwise)
        {
            const std::optional<std::int64_t> a = coerceBitwiseOperand(left);
            const std::optional<std::int64_t> b = coerceBitwiseOperand(right);
            if (!a.has_value() || !b.has_value())
            {
                return { Value::nil(), NumericError::IntegerConversionFailed };
            }

            const std::uint64_t ua = std::bit_cast<std::uint64_t>(*a);
            const std::uint64_t ub = std::bit_cast<std::uint64_t>(*b);
            if (operation == NumericOperation::BitwiseAnd)
                return { Value(std::bit_cast<std::int64_t>(ua & ub)), NumericError::None };
            if (operation == NumericOperation::BitwiseOr)
                return { Value(std::bit_cast<std::int64_t>(ua | ub)), NumericError::None };
            if (operation == NumericOperation::BitwiseXor)
                return { Value(std::bit_cast<std::int64_t>(ua ^ ub)), NumericError::None };
            return { Value(applyShift(*a, *b, operation == NumericOperation::ShiftLeft)), NumericError::None };
        }

        const std::optional<Value> coercedLeft = coerceArithmeticOperand(left);
        const std::optional<Value> coercedRight = coerceArithmeticOperand(right);
        if (!coercedLeft.has_value() || !coercedRight.has_value())
        {
            return { Value::nil(), NumericError::InvalidOperand };
        }

        const bool integerMode = hasIntegerSubtype()
            && coercedLeft->isInteger() && coercedRight->isInteger();
        if (integerMode)
        {
            const std::int64_t a = std::get<std::int64_t>(coercedLeft->storage());
            const std::int64_t b = std::get<std::int64_t>(coercedRight->storage());
            switch (operation)
            {
                case NumericOperation::Add: return { Value(wrapAdd(a, b)), NumericError::None };
                case NumericOperation::Subtract: return { Value(wrapSubtract(a, b)), NumericError::None };
                case NumericOperation::Multiply: return { Value(wrapMultiply(a, b)), NumericError::None };
                case NumericOperation::FloorDivide:
                    if (b == 0) return { Value::nil(), NumericError::DivisionByZero };
                    return { Value(floorDivideInteger(a, b)), NumericError::None };
                case NumericOperation::Modulo:
                    if (b == 0) return { Value::nil(), NumericError::DivisionByZero };
                    return { Value(moduloInteger(a, b)), NumericError::None };
                default: break;
            }
        }

        const std::optional<double> leftFloat = toFloat(*coercedLeft);
        const std::optional<double> rightFloat = toFloat(*coercedRight);
        if (!leftFloat.has_value() || !rightFloat.has_value())
        {
            return { Value::nil(), NumericError::InvalidOperand };
        }
        const double a = *leftFloat;
        const double b = *rightFloat;
        switch (operation)
        {
            case NumericOperation::Add: return { Value(a + b), NumericError::None };
            case NumericOperation::Subtract: return { Value(a - b), NumericError::None };
            case NumericOperation::Multiply: return { Value(a * b), NumericError::None };
            case NumericOperation::Divide: return { Value(a / b), NumericError::None };
            case NumericOperation::FloorDivide: return { Value(std::floor(a / b)), NumericError::None };
            case NumericOperation::Modulo:
            {
                double remainder = std::fmod(a, b);
                if (remainder != 0.0 && std::signbit(remainder) != std::signbit(b))
                {
                    remainder += b;
                }
                return { Value(remainder), NumericError::None };
            }
            case NumericOperation::Power: return { Value(std::pow(a, b)), NumericError::None };
            default: return { Value::nil(), NumericError::UnsupportedOperation };
        }
    }

    NumericResult NumericSemantics::unary(
        NumericOperation operation,
        const Value& operand) const
    {
        if (operation == NumericOperation::Negate)
        {
            const std::optional<Value> value = coerceArithmeticOperand(operand);
            if (!value.has_value()) return { Value::nil(), NumericError::InvalidOperand };
            if (hasIntegerSubtype() && value->isInteger())
            {
                return { Value(wrapNegate(std::get<std::int64_t>(value->storage()))), NumericError::None };
            }
            const std::optional<double> number = toFloat(*value);
            if (!number.has_value()) return { Value::nil(), NumericError::InvalidOperand };
            return { Value(-*number), NumericError::None };
        }

        if (operation == NumericOperation::BitwiseNot)
        {
            if (!hasIntegerSubtype()) return { Value::nil(), NumericError::UnsupportedOperation };
            const std::optional<std::int64_t> integer = coerceBitwiseOperand(operand);
            if (!integer.has_value()) return { Value::nil(), NumericError::IntegerConversionFailed };
            return { Value(std::bit_cast<std::int64_t>(~std::bit_cast<std::uint64_t>(*integer))), NumericError::None };
        }
        return { Value::nil(), NumericError::UnsupportedOperation };
    }

    std::optional<int> NumericSemantics::compare(
        const Value& left,
        const Value& right) const noexcept
    {
        if (!left.isNumber() || !right.isNumber()) return std::nullopt;

        if (!hasIntegerSubtype())
        {
            const double a = left.isInteger()
                ? static_cast<double>(std::get<std::int64_t>(left.storage()))
                : std::get<double>(left.storage());
            const double b = right.isInteger()
                ? static_cast<double>(std::get<std::int64_t>(right.storage()))
                : std::get<double>(right.storage());
            if (std::isnan(a) || std::isnan(b)) return std::nullopt;
            return a < b ? -1 : (a > b ? 1 : 0);
        }

        const std::int64_t* leftInteger = std::get_if<std::int64_t>(&left.storage());
        const std::int64_t* rightInteger = std::get_if<std::int64_t>(&right.storage());
        if (leftInteger != nullptr && rightInteger != nullptr)
        {
            return *leftInteger < *rightInteger ? -1 : (*leftInteger > *rightInteger ? 1 : 0);
        }
        if (leftInteger == nullptr && rightInteger == nullptr)
        {
            const double a = std::get<double>(left.storage());
            const double b = std::get<double>(right.storage());
            if (std::isnan(a) || std::isnan(b)) return std::nullopt;
            return a < b ? -1 : (a > b ? 1 : 0);
        }

        if (leftInteger != nullptr)
        {
            return compareIntegerAndFloat(*leftInteger, std::get<double>(right.storage()));
        }
        const std::optional<int> reverse = compareIntegerAndFloat(
            *rightInteger, std::get<double>(left.storage()));
        return reverse.has_value() ? std::optional<int>(-*reverse) : std::nullopt;
    }

    std::string NumericSemantics::format(const Value& value) const
    {
        if (const std::int64_t* integer = std::get_if<std::int64_t>(&value.storage()))
        {
            if (hasIntegerSubtype()) return std::to_string(*integer);
            const double converted = static_cast<double>(*integer);
            return format(Value(converted));
        }
        const double* number = std::get_if<double>(&value.storage());
        if (number == nullptr) return {};

        char buffer[128]{};
        const std::to_chars_result converted = std::to_chars(
            std::begin(buffer), std::end(buffer), *number,
            std::chars_format::general, std::numeric_limits<double>::max_digits10);
        if (converted.ec != std::errc{}) return {};
        std::string result(buffer, converted.ptr);
        if (hasIntegerSubtype() && std::isfinite(*number) && std::trunc(*number) == *number
            && result.find_first_of(".eE") == std::string::npos)
        {
            result += ".0";
        }
        return result;
    }

    std::string_view NumericSemantics::errorMessage(NumericError error) noexcept
    {
        switch (error)
        {
            case NumericError::None: return {};
            case NumericError::InvalidLiteral: return "Invalid numeric literal.";
            case NumericError::InvalidOperand: return "Arithmetic operation requires numeric operands.";
            case NumericError::IntegerConversionFailed: return "Number has no exact integer representation.";
            case NumericError::DivisionByZero: return "Integer division by zero.";
            case NumericError::UnsupportedOperation: return "Numeric operation is unavailable in this Lua version.";
        }
        return "Unknown numeric error.";
    }
}
