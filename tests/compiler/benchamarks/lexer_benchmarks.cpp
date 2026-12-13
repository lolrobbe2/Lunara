
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>
#include <compiler/lexer.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace lunara::compiler {
namespace {

using runtime::LuaVersion;

std::string repeat(std::string_view pattern, std::size_t count)
{
    std::string result;
    result.reserve(pattern.size() * count);

    for (std::size_t index = 0; index < count; ++index) {
        result.append(pattern.data(), pattern.size());
    }

    return result;
}

} // namespace

// -----------------------------------------------------------------------------
// Identifiers and keywords
// -----------------------------------------------------------------------------

TEST_CASE("Lexer benchmarks - identifiers", "[benchmark][lexer]")
{
    const std::string source = repeat("local alpha_012345 = beta_67890 + gamma_12345\n"
                                      "function calculate_value(input_value, second_value)\n"
                                      "    local result_value = input_value + second_value\n"
                                      "    return result_value\n"
                                      "end\n",
                                      1000);

    BENCHMARK("Identifier and keyword heavy - Lua 5.5")
    {
        Lexer lexer(source, LuaVersion::Lua55);
        return lexer.tokenize();
    };

    BENCHMARK("Identifier and keyword heavy - Lua 5.0")
    {
        Lexer lexer(source, LuaVersion::Lua50);
        return lexer.tokenize();
    };
}

// -----------------------------------------------------------------------------
// Numeric literals
// -----------------------------------------------------------------------------

TEST_CASE("Lexer benchmarks - numbers", "[benchmark][lexer]")
{
    const std::string decimalSource = repeat("123456789 3.1415926535 1e+20 9.87654321e-10 "
                                             ".25 123. 1..2\n",
                                             3000);

    const std::string hexadecimalSource =
        repeat("0xDEADBEEF 0x12345678 0x1.8p+10 0xABC.DEF 0x1p-10\n", 3000);

    BENCHMARK("Decimal numbers - Lua 5.5")
    {
        Lexer lexer(decimalSource, LuaVersion::Lua55);
        return lexer.tokenize();
    };

    BENCHMARK("Decimal numbers - Lua 5.0")
    {
        Lexer lexer(decimalSource, LuaVersion::Lua50);
        return lexer.tokenize();
    };

    BENCHMARK("Hexadecimal numbers - Lua 5.5")
    {
        Lexer lexer(hexadecimalSource, LuaVersion::Lua55);
        return lexer.tokenize();
    };
}

// -----------------------------------------------------------------------------
// Strings
// -----------------------------------------------------------------------------

TEST_CASE("Lexer benchmarks - strings", "[benchmark][lexer]")
{
    const std::string shortStringSource =
        repeat("local text = \"plain string with some content\"\n"
               "local escaped = \"line\\n tab\\t hex\\x41 unicode\\u{1F642}\"\n"
               "local single = 'another string literal'\n",
               1500);

    const std::string longStringSource =
        repeat("local text = [=[long bracket string containing multiple words "
               "and some text across the source]=]\n"
               "local nested = [==[another long string with ]=] inside]==]\n",
               1500);

    BENCHMARK("Short strings and escape sequences - Lua 5.5")
    {
        Lexer lexer(shortStringSource, LuaVersion::Lua55);
        return lexer.tokenize();
    };

    BENCHMARK("Short strings and escape sequences - Lua 5.0")
    {
        Lexer lexer(shortStringSource, LuaVersion::Lua50);
        return lexer.tokenize();
    };

    BENCHMARK("Long bracket strings - Lua 5.5")
    {
        Lexer lexer(longStringSource, LuaVersion::Lua55);
        return lexer.tokenize();
    };

    BENCHMARK("Long bracket strings - Lua 5.0")
    {
        Lexer lexer(longStringSource, LuaVersion::Lua50);
        return lexer.tokenize();
    };
}

// -----------------------------------------------------------------------------
// Comments and whitespace
// -----------------------------------------------------------------------------

TEST_CASE("Lexer benchmarks - trivia", "[benchmark][lexer]")
{
    const std::string lineCommentSource =
        repeat("-- A line comment containing identifiers, numbers 12345 and some text.\n"
               "local visible_value = 42\n",
               2000);

    const std::string longCommentSource =
        repeat("--[=[A long comment containing a considerable amount of text, "
               "numbers 123456789 and identifiers alpha beta gamma.]=]\n"
               "local visible_value = 42\n",
               2000);

    const std::string whitespaceSource = repeat("                     \t\t\t\n"
                                                "        local       value       =       12345\n"
                                                "\n\n\n\n",
                                                2000);

    BENCHMARK("Line comments - Lua 5.5")
    {
        Lexer lexer(lineCommentSource, LuaVersion::Lua55);
        return lexer.tokenize();
    };

    BENCHMARK("Long comments - Lua 5.5")
    {
        Lexer lexer(longCommentSource, LuaVersion::Lua55);
        return lexer.tokenize();
    };

    BENCHMARK("Whitespace-heavy source - Lua 5.5")
    {
        Lexer lexer(whitespaceSource, LuaVersion::Lua55);
        return lexer.tokenize();
    };
}

// -----------------------------------------------------------------------------
// Operators and punctuation
// -----------------------------------------------------------------------------

TEST_CASE("Lexer benchmarks - symbols", "[benchmark][lexer]")
{
    const std::string source = repeat("+ - * / // % ^ # & | ~ "
                                      "== ~= < <= > >= << >> = "
                                      "( ) { } [ ] ; : :: , . .. ...\n",
                                      3000);

    BENCHMARK("Operators and punctuation - Lua 5.5")
    {
        Lexer lexer(source, LuaVersion::Lua55);
        return lexer.tokenize();
    };

    BENCHMARK("Operators and punctuation - Lua 5.0")
    {
        Lexer lexer(source, LuaVersion::Lua50);
        return lexer.tokenize();
    };
}

// -----------------------------------------------------------------------------
// Version-specific keyword classification
// -----------------------------------------------------------------------------

TEST_CASE("Lexer benchmarks - language versions", "[benchmark][lexer]")
{
    const std::string source =
        repeat("goto global local function return break if else elseif end "
               "while repeat until for in do then true false nil and or not\n",
               3000);

    BENCHMARK("Keyword classification - Lua 5.0")
    {
        Lexer lexer(source, LuaVersion::Lua50);
        return lexer.tokenize();
    };

    BENCHMARK("Keyword classification - Lua 5.2")
    {
        Lexer lexer(source, LuaVersion::Lua52);
        return lexer.tokenize();
    };

    BENCHMARK("Keyword classification - Lua 5.5")
    {
        Lexer lexer(source, LuaVersion::Lua55);
        return lexer.tokenize();
    };
}

// -----------------------------------------------------------------------------
// Mixed realistic Lua source
// -----------------------------------------------------------------------------

TEST_CASE("Lexer benchmarks - mixed source", "[benchmark][lexer]")
{
    constexpr std::string_view mixedPattern = R"lua(
-- A representative Lua source file.

local function calculate(value, multiplier)
    local result = value * multiplier + 0x1.fp+3

    if result >= 100 then
        result = result // 2
    elseif result ~= 0 then
        result = result .. " units"
    else
        result = nil
    end

    return result
end

local data = {
    name = "Lunara",
    version = 5.5,
    enabled = true,
    values = { 10, 20, 30, 40 }
}

for index, value in ipairs(data.values) do
    data.values[index] = calculate(value, 1.5)
end

local message = [=[
This is a long bracket string.
It contains multiple lines.
]=]

)lua";

    const std::string source = repeat(mixedPattern, 1000);

    BENCHMARK("Mixed Lua source - Lua 5.5")
    {
        Lexer lexer(source, LuaVersion::Lua55);
        return lexer.tokenize();
    };

    BENCHMARK("Mixed Lua source - Lua 5.0")
    {
        Lexer lexer(source, LuaVersion::Lua50);
        return lexer.tokenize();
    };
}

} // namespace lunara::compiler
