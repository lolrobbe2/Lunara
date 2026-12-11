#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

#include <compiler/lexer.hpp>
#include <compiler/string_decoder.hpp>

using lunara::compiler::Lexer;
using lunara::compiler::StringDecodeError;
using lunara::compiler::StringDecoder;
using lunara::runtime::LuaVersion;

TEST_CASE("Short strings decode common escapes", "[string-decoder]")
{
    const std::string_view source = R"lua("a\n\t\\\"\'")lua";
    const lunara::compiler::Token token = Lexer(source, LuaVersion::Lua55).next();
    const auto result = StringDecoder::decode(token, LuaVersion::Lua55);

    REQUIRE(result.succeeded());
    REQUIRE(result.value == std::string("a\n\t\\\"'"));
}

TEST_CASE("Decimal escapes decode bytes", "[string-decoder]")
{
    const auto result = StringDecoder::decode(R"lua("\097\0\255")lua", LuaVersion::Lua51);

    REQUIRE(result.succeeded());
    REQUIRE(result.value.size() == 3);
    REQUIRE(static_cast<unsigned char>(result.value[0]) == 97U);
    REQUIRE(static_cast<unsigned char>(result.value[1]) == 0U);
    REQUIRE(static_cast<unsigned char>(result.value[2]) == 255U);
}

TEST_CASE("Lua 5.0 bracket escapes and nested long strings", "[string-decoder][lua-5.0]")
{
    const auto shortResult = StringDecoder::decode(R"lua("\[text\]")lua", LuaVersion::Lua50);
    REQUIRE(shortResult.succeeded());
    REQUIRE(shortResult.value == "[text]");

    const auto nestedResult = StringDecoder::decode("[[outer [[inner]] tail]]", LuaVersion::Lua50);
    REQUIRE(nestedResult.succeeded());
    REQUIRE(nestedResult.value == "outer [[inner]] tail");
}

TEST_CASE("Lua 5.1 long strings strip the first newline", "[string-decoder][lua-5.1]")
{
    const auto result = StringDecoder::decode("[[\r\nfirst\rsecond\nthird]]", LuaVersion::Lua51);

    REQUIRE(result.succeeded());
    REQUIRE(result.value == "first\nsecond\nthird");
}

TEST_CASE("Lua 5.2 hexadecimal escapes and z whitespace escape", "[string-decoder][lua-5.2]")
{
    const auto hexResult = StringDecoder::decode(R"lua("\x41\x00\xFF")lua", LuaVersion::Lua52);
    REQUIRE(hexResult.succeeded());
    REQUIRE(hexResult.value.size() == 3);
    REQUIRE(hexResult.value[0] == 'A');
    REQUIRE(static_cast<unsigned char>(hexResult.value[1]) == 0U);
    REQUIRE(static_cast<unsigned char>(hexResult.value[2]) == 255U);

    const auto zResult = StringDecoder::decode("\"a\\z  \r\n  b\"", LuaVersion::Lua52);
    REQUIRE(zResult.succeeded());
    REQUIRE(zResult.value == "ab");
}

TEST_CASE("Lua 5.3 Unicode escapes use the original Lua UTF-8 range", "[string-decoder][lua-5.3]")
{
    const auto unicodeResult = StringDecoder::decode(R"lua("\u{1F600}")lua", LuaVersion::Lua53);
    REQUIRE(unicodeResult.succeeded());
    REQUIRE(unicodeResult.value == "\xF0\x9F\x98\x80");

    const auto extendedResult = StringDecoder::decode(R"lua("\u{7FFFFFFF}")lua", LuaVersion::Lua55);
    REQUIRE(extendedResult.succeeded());
    REQUIRE(extendedResult.value == std::string("\xFD\xBF\xBF\xBF\xBF\xBF", 6));
}

TEST_CASE("Unsupported and malformed escapes report errors", "[string-decoder][errors]")
{
    const auto oldHexResult = StringDecoder::decode(R"lua("\x41")lua", LuaVersion::Lua51);
    REQUIRE(oldHexResult.error == StringDecodeError::UnsupportedEscapeSequence);

    const auto malformedHexResult = StringDecoder::decode(R"lua("\x4")lua", LuaVersion::Lua52);
    REQUIRE(malformedHexResult.error == StringDecodeError::InvalidEscapeSequence);

    const auto largeDecimalResult = StringDecoder::decode(R"lua("\256")lua", LuaVersion::Lua55);
    REQUIRE(largeDecimalResult.error == StringDecodeError::DecimalEscapeOutOfRange);

    const auto malformedUnicodeResult = StringDecoder::decode(R"lua("\u{1100000000}")lua", LuaVersion::Lua55);
    REQUIRE(malformedUnicodeResult.error == StringDecodeError::InvalidUnicodeEscape);
}

TEST_CASE("Decoder rejects non-string tokens", "[string-decoder][errors]")
{
    const std::string_view source = "identifier";
    const lunara::compiler::Token token = Lexer(source, LuaVersion::Lua55).next();
    const auto result = StringDecoder::decode(token, LuaVersion::Lua55);

    REQUIRE(result.error == StringDecodeError::ExpectedStringToken);
}
