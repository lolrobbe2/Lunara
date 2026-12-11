#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <limits>
#include <string>

#include <runtime/numeric.hpp>

using namespace lunara::runtime;

TEST_CASE("Lua 5.0 parses decimal numerals as floats", "[numeric][lua-5.0]")
{
    const NumericSemantics numeric(LuaVersion::Lua50);

    const NumericResult integerSpelling = numeric.parseLiteral("42");
    REQUIRE(integerSpelling);
    REQUIRE(integerSpelling.value.isFloat());
    REQUIRE(std::get<double>(integerSpelling.value.storage()) == 42.0);

    const NumericResult fractional = numeric.parseLiteral(".125");
    REQUIRE(fractional);
    REQUIRE(std::get<double>(fractional.value.storage()) == 0.125);

    REQUIRE_FALSE(numeric.parseLiteral("0xff"));
}

TEST_CASE("Lua 5.1 adds hexadecimal integer numerals but keeps float representation", "[numeric][lua-5.1]")
{
    const NumericSemantics numeric(LuaVersion::Lua51);

    const NumericResult hexadecimal = numeric.parseLiteral("0xff");
    REQUIRE(hexadecimal);
    REQUIRE(hexadecimal.value.isFloat());
    REQUIRE(std::get<double>(hexadecimal.value.storage()) == 255.0);

    REQUIRE_FALSE(numeric.parseLiteral("0x1.fp2"));
}

TEST_CASE("Lua 5.2 accepts hexadecimal floating-point numerals", "[numeric][lua-5.2]")
{
    const NumericSemantics numeric(LuaVersion::Lua52);

    const NumericResult hexadecimalFloat = numeric.parseLiteral("0x1.fp2");
    REQUIRE(hexadecimalFloat);
    REQUIRE(hexadecimalFloat.value.isFloat());
    REQUIRE(std::get<double>(hexadecimalFloat.value.storage()) == 7.75);
}

TEST_CASE("Lua 5.0 to 5.2 normalize host integers to floating-point numbers", "[numeric][legacy]")
{
    for (const LuaVersion version : { LuaVersion::Lua50, LuaVersion::Lua51, LuaVersion::Lua52 })
    {
        const NumericSemantics numeric(version);
        const Value normalized = numeric.normalize(Value(std::int64_t{ 7 }));
        REQUIRE(normalized.isFloat());
        REQUIRE(std::get<double>(normalized.storage()) == 7.0);
    }
}

TEST_CASE("Lua 5.3 parses integer and float subtypes", "[numeric][lua-5.3]")
{
    const NumericSemantics numeric(LuaVersion::Lua53);

    const NumericResult integer = numeric.parseLiteral("42");
    REQUIRE(integer);
    REQUIRE(integer.value.isInteger());
    REQUIRE(std::get<std::int64_t>(integer.value.storage()) == 42);

    const NumericResult floatValue = numeric.parseLiteral("42.0");
    REQUIRE(floatValue);
    REQUIRE(floatValue.value.isFloat());
}

TEST_CASE("Lua 5.3 and later wraps overflowing hexadecimal integer literals", "[numeric][overflow]")
{
    const NumericSemantics numeric(LuaVersion::Lua53);

    const NumericResult maximumBits = numeric.parseLiteral("0xffffffffffffffff");
    REQUIRE(maximumBits);
    REQUIRE(maximumBits.value.isInteger());
    REQUIRE(std::get<std::int64_t>(maximumBits.value.storage()) == -1);

    const NumericResult signBit = numeric.parseLiteral("0x8000000000000000");
    REQUIRE(signBit);
    REQUIRE(std::get<std::int64_t>(signBit.value.storage())
        == std::numeric_limits<std::int64_t>::min());
}

TEST_CASE("Overflowing decimal integer literals become floats", "[numeric][overflow]")
{
    const NumericSemantics numeric(LuaVersion::Lua55);
    const NumericResult result = numeric.parseLiteral("9223372036854775808");

    REQUIRE(result);
    REQUIRE(result.value.isFloat());
    REQUIRE(std::get<double>(result.value.storage()) == 9223372036854775808.0);
}

TEST_CASE("Signed numeric strings preserve integer subtypes when supported", "[numeric][conversion]")
{
    const NumericSemantics numeric(LuaVersion::Lua55);

    const NumericResult positive = numeric.parseString("  +42  ");
    const NumericResult negative = numeric.parseString("-42");

    REQUIRE(positive);
    REQUIRE(positive.value.isInteger());
    REQUIRE(std::get<std::int64_t>(positive.value.storage()) == 42);
    REQUIRE(negative);
    REQUIRE(std::get<std::int64_t>(negative.value.storage()) == -42);
}

TEST_CASE("Numeric string conversion follows hexadecimal version gates", "[numeric][conversion]")
{
    REQUIRE_FALSE(NumericSemantics(LuaVersion::Lua50).parseString("0x20"));
    REQUIRE(NumericSemantics(LuaVersion::Lua51).parseString("0x20"));
    REQUIRE_FALSE(NumericSemantics(LuaVersion::Lua51).parseString("0x1.fp2"));
    REQUIRE(NumericSemantics(LuaVersion::Lua52).parseString("0x1.fp2"));
}

TEST_CASE("Lua 5.0 to 5.3 arithmetic coerces numeric strings", "[numeric][conversion]")
{
    for (const LuaVersion version : { LuaVersion::Lua50, LuaVersion::Lua51,
        LuaVersion::Lua52, LuaVersion::Lua53 })
    {
        const NumericResult result = NumericSemantics(version).binary(
            NumericOperation::Add, Value("2"), Value("3"));
        REQUIRE(result);
        REQUIRE(result.value.isNumber());
    }
}

TEST_CASE("Lua 5.4 and 5.5 core arithmetic does not coerce strings", "[numeric][conversion]")
{
    for (const LuaVersion version : { LuaVersion::Lua54, LuaVersion::Lua55 })
    {
        const NumericResult result = NumericSemantics(version).binary(
            NumericOperation::Add, Value("2"), Value("3"));
        REQUIRE_FALSE(result);
        REQUIRE(result.error == NumericError::InvalidOperand);
    }
}

TEST_CASE("Integer addition wraps at the signed 64-bit boundary", "[numeric][integer]")
{
    const NumericSemantics numeric(LuaVersion::Lua55);
    const NumericResult result = numeric.binary(NumericOperation::Add,
        Value(std::numeric_limits<std::int64_t>::max()), Value(std::int64_t{ 1 }));

    REQUIRE(result);
    REQUIRE(std::get<std::int64_t>(result.value.storage())
        == std::numeric_limits<std::int64_t>::min());
}

TEST_CASE("Integer subtraction and multiplication wrap", "[numeric][integer]")
{
    const NumericSemantics numeric(LuaVersion::Lua55);

    const NumericResult subtraction = numeric.binary(NumericOperation::Subtract,
        Value(std::numeric_limits<std::int64_t>::min()), Value(std::int64_t{ 1 }));
    const NumericResult multiplication = numeric.binary(NumericOperation::Multiply,
        Value(std::numeric_limits<std::int64_t>::max()), Value(std::int64_t{ 2 }));

    REQUIRE(subtraction);
    REQUIRE(std::get<std::int64_t>(subtraction.value.storage())
        == std::numeric_limits<std::int64_t>::max());
    REQUIRE(multiplication);
    REQUIRE(std::get<std::int64_t>(multiplication.value.storage()) == -2);
}

TEST_CASE("Mixed integer and float arithmetic produces a float", "[numeric][integer]")
{
    const NumericResult result = NumericSemantics(LuaVersion::Lua55).binary(
        NumericOperation::Add, Value(std::int64_t{ 1 }), Value(0.5));

    REQUIRE(result);
    REQUIRE(result.value.isFloat());
    REQUIRE(std::get<double>(result.value.storage()) == 1.5);
}

TEST_CASE("Float division always produces a float", "[numeric][arithmetic]")
{
    const NumericResult result = NumericSemantics(LuaVersion::Lua55).binary(
        NumericOperation::Divide, Value(std::int64_t{ 6 }), Value(std::int64_t{ 3 }));

    REQUIRE(result);
    REQUIRE(result.value.isFloat());
    REQUIRE(std::get<double>(result.value.storage()) == 2.0);
}

TEST_CASE("Integer floor division rounds toward negative infinity", "[numeric][arithmetic]")
{
    const NumericSemantics numeric(LuaVersion::Lua55);
    const NumericResult negative = numeric.binary(NumericOperation::FloorDivide,
        Value(std::int64_t{ -3 }), Value(std::int64_t{ 2 }));
    const NumericResult positive = numeric.binary(NumericOperation::FloorDivide,
        Value(std::int64_t{ 3 }), Value(std::int64_t{ -2 }));

    REQUIRE(negative);
    REQUIRE(std::get<std::int64_t>(negative.value.storage()) == -2);
    REQUIRE(positive);
    REQUIRE(std::get<std::int64_t>(positive.value.storage()) == -2);
}

TEST_CASE("Integer modulo has the sign of the divisor", "[numeric][arithmetic]")
{
    const NumericSemantics numeric(LuaVersion::Lua55);
    const NumericResult positiveDivisor = numeric.binary(NumericOperation::Modulo,
        Value(std::int64_t{ -3 }), Value(std::int64_t{ 2 }));
    const NumericResult negativeDivisor = numeric.binary(NumericOperation::Modulo,
        Value(std::int64_t{ 3 }), Value(std::int64_t{ -2 }));

    REQUIRE(positiveDivisor);
    REQUIRE(std::get<std::int64_t>(positiveDivisor.value.storage()) == 1);
    REQUIRE(negativeDivisor);
    REQUIRE(std::get<std::int64_t>(negativeDivisor.value.storage()) == -1);
}

TEST_CASE("Integer floor division and modulo handle minimum divided by negative one", "[numeric][overflow]")
{
    const NumericSemantics numeric(LuaVersion::Lua55);
    const Value minimum(std::numeric_limits<std::int64_t>::min());
    const Value negativeOne(std::int64_t{ -1 });

    const NumericResult quotient = numeric.binary(NumericOperation::FloorDivide, minimum, negativeOne);
    const NumericResult remainder = numeric.binary(NumericOperation::Modulo, minimum, negativeOne);

    REQUIRE(quotient);
    REQUIRE(std::get<std::int64_t>(quotient.value.storage())
        == std::numeric_limits<std::int64_t>::min());
    REQUIRE(remainder);
    REQUIRE(std::get<std::int64_t>(remainder.value.storage()) == 0);
}

TEST_CASE("Integer division by zero reports a numeric error", "[numeric][errors]")
{
    const NumericSemantics numeric(LuaVersion::Lua55);
    const NumericResult division = numeric.binary(NumericOperation::FloorDivide,
        Value(std::int64_t{ 5 }), Value(std::int64_t{ 0 }));
    const NumericResult modulo = numeric.binary(NumericOperation::Modulo,
        Value(std::int64_t{ 5 }), Value(std::int64_t{ 0 }));

    REQUIRE_FALSE(division);
    REQUIRE(division.error == NumericError::DivisionByZero);
    REQUIRE_FALSE(modulo);
    REQUIRE(modulo.error == NumericError::DivisionByZero);
}

TEST_CASE("Floor division and bitwise operations are unavailable before Lua 5.3", "[numeric][version]")
{
    const NumericSemantics numeric(LuaVersion::Lua52);
    const NumericResult floor = numeric.binary(NumericOperation::FloorDivide,
        Value(5.0), Value(2.0));
    const NumericResult bitwise = numeric.binary(NumericOperation::BitwiseAnd,
        Value(5.0), Value(3.0));
    const NumericResult bitwiseNot = numeric.unary(NumericOperation::BitwiseNot, Value(5.0));

    REQUIRE(floor.error == NumericError::UnsupportedOperation);
    REQUIRE(bitwise.error == NumericError::UnsupportedOperation);
    REQUIRE(bitwiseNot.error == NumericError::UnsupportedOperation);
}

TEST_CASE("Bitwise operations convert integral floats and reject fractional floats", "[numeric][bitwise]")
{
    const NumericSemantics numeric(LuaVersion::Lua55);
    const NumericResult valid = numeric.binary(NumericOperation::BitwiseAnd,
        Value(7.0), Value(std::int64_t{ 3 }));
    const NumericResult invalid = numeric.binary(NumericOperation::BitwiseAnd,
        Value(7.5), Value(std::int64_t{ 3 }));

    REQUIRE(valid);
    REQUIRE(std::get<std::int64_t>(valid.value.storage()) == 3);
    REQUIRE_FALSE(invalid);
    REQUIRE(invalid.error == NumericError::IntegerConversionFailed);
}

TEST_CASE("Bitwise shifts fill with zeros and reverse for negative displacements", "[numeric][bitwise]")
{
    const NumericSemantics numeric(LuaVersion::Lua55);
    const NumericResult right = numeric.binary(NumericOperation::ShiftRight,
        Value(std::int64_t{ -1 }), Value(std::int64_t{ 1 }));
    const NumericResult reverse = numeric.binary(NumericOperation::ShiftLeft,
        Value(std::int64_t{ 8 }), Value(std::int64_t{ -1 }));
    const NumericResult large = numeric.binary(NumericOperation::ShiftLeft,
        Value(std::int64_t{ 1 }), Value(std::int64_t{ 64 }));

    REQUIRE(std::get<std::int64_t>(right.value.storage()) == 0x7fffffffffffffffLL);
    REQUIRE(std::get<std::int64_t>(reverse.value.storage()) == 4);
    REQUIRE(std::get<std::int64_t>(large.value.storage()) == 0);
}

TEST_CASE("Float to integer conversion requires an exact in-range integer", "[numeric][conversion]")
{
    const NumericSemantics numeric(LuaVersion::Lua55);

    REQUIRE(numeric.toInteger(Value(4.0)).value() == 4);
    REQUIRE(numeric.toInteger(Value(-4.0)).value() == -4);
    REQUIRE_FALSE(numeric.toInteger(Value(4.5)).has_value());
    REQUIRE_FALSE(numeric.toInteger(Value(std::numeric_limits<double>::infinity())).has_value());
    REQUIRE_FALSE(numeric.toInteger(Value(std::numeric_limits<double>::quiet_NaN())).has_value());
    REQUIRE_FALSE(numeric.toInteger(Value(9223372036854775808.0)).has_value());
}

TEST_CASE("Mixed integer and float comparisons do not lose integer precision", "[numeric][comparison]")
{
    const NumericSemantics numeric(LuaVersion::Lua55);
    const Value preciseInteger(std::int64_t{ 9007199254740993LL });
    const Value roundedFloat(9007199254740992.0);

    REQUIRE(numeric.compare(preciseInteger, roundedFloat).value() == 1);
    REQUIRE(numeric.compare(roundedFloat, preciseInteger).value() == -1);
}

TEST_CASE("Legacy comparisons use the single floating-point representation", "[numeric][comparison]")
{
    const NumericSemantics numeric(LuaVersion::Lua52);
    const Value integer(std::int64_t{ 9007199254740993LL });
    const Value roundedFloat(9007199254740992.0);

    REQUIRE(numeric.compare(integer, roundedFloat).value() == 0);
}

TEST_CASE("NaN comparisons are unordered", "[numeric][comparison]")
{
    const NumericSemantics numeric(LuaVersion::Lua55);
    const Value nan(std::numeric_limits<double>::quiet_NaN());

    REQUIRE_FALSE(numeric.compare(nan, nan).has_value());
    REQUIRE_FALSE(numeric.compare(nan, Value(std::int64_t{ 1 })).has_value());
}


TEST_CASE("Numeric string conversion preserves signed zero", "[numeric][conversion][floating-point]")
{
    const NumericResult negativeZero = NumericSemantics(LuaVersion::Lua55).parseString("-0.0");

    REQUIRE(negativeZero);
    REQUIRE(negativeZero.value.isFloat());
    REQUIRE(std::signbit(std::get<double>(negativeZero.value.storage())));
}

TEST_CASE("Floating-point division by zero follows IEEE-754", "[numeric][arithmetic][floating-point]")
{
    const NumericSemantics numeric(LuaVersion::Lua55);

    const NumericResult positiveInfinity = numeric.binary(
        NumericOperation::Divide, Value(1.0), Value(0.0));
    const NumericResult negativeInfinity = numeric.binary(
        NumericOperation::Divide, Value(-1.0), Value(0.0));
    const NumericResult notANumber = numeric.binary(
        NumericOperation::Divide, Value(0.0), Value(0.0));

    REQUIRE(positiveInfinity);
    REQUIRE(std::isinf(std::get<double>(positiveInfinity.value.storage())));
    REQUIRE(std::get<double>(positiveInfinity.value.storage()) > 0.0);

    REQUIRE(negativeInfinity);
    REQUIRE(std::isinf(std::get<double>(negativeInfinity.value.storage())));
    REQUIRE(std::get<double>(negativeInfinity.value.storage()) < 0.0);

    REQUIRE(notANumber);
    REQUIRE(std::isnan(std::get<double>(notANumber.value.storage())));
}

TEST_CASE("Lua 5.3 and later preserve the float marker during string formatting", "[numeric][format]")
{
    const NumericSemantics numeric(LuaVersion::Lua55);

    REQUIRE(numeric.format(Value(2.0)) == "2.0");
    REQUIRE(numeric.format(Value(std::int64_t{ 2 })) == "2");
    REQUIRE(numeric.format(Value(-0.0)) == "-0.0");
}

TEST_CASE("Legacy string formatting does not expose an integer subtype", "[numeric][format]")
{
    const NumericSemantics numeric(LuaVersion::Lua52);
    REQUIRE(numeric.format(Value(std::int64_t{ 2 })) == "2");
}
