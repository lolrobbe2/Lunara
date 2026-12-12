
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>
#include <compiler/parser.hpp>

#include <cstddef>
#include <string>
#include <string_view>

using namespace lunara::compiler;
using lunara::runtime::LuaVersion;

namespace {
[[nodiscard]] ParseResult parse(std::string_view source, LuaVersion version)
{
    Parser parser(source, version);
    return parser.parse();
}

[[nodiscard]] std::string makeLargeChunk(std::size_t statementCount)
{
    std::string source;
    source.reserve(statementCount * 80U);

    for (std::size_t index = 0; index < statementCount; ++index) {
        const std::string name   = "value_" + std::to_string(index);
        const std::string number = std::to_string(index);

        source += "local ";
        source += name;
        source += " = ";
        source += number;
        source += '\n';

        source += name;
        source += " = ";
        source += name;
        source += " + 1\n";
    }

    return source;
}

constexpr std::string_view expressionSource = R"lua(
        local value = -2 ^ 3 ^ 4
        local result = (value + 10) * 2 / 3
        local combined = result .. "result"

        local a = 10 + 20 * 30 - 40 / 5
        local b = (a ^ 2) % 7
        local c = not (a > b and b ~= 0)

        result = c and a or b
        return combined, result
    )lua";

constexpr std::string_view statementSource = R"lua(
        local values = { 10, name = "lunara", [3] = true }

        local function sum(items)
            local total = 0

            for index = 1, #items do
                total = total + items[index]
            end

            return total
        end

        if values[1] > 0 then
            while values[1] > 0 do
                values[1] = values[1] - 1
            end
        elseif false then
            do
                print("unused")
            end
        else
            repeat
                values[1] = values[1] + 1
            until values[1] > 0
        end

        return sum(values)
    )lua";

constexpr std::string_view versionSource = R"lua(
        local result = 0

        for index = 1, 100 do
            result = result + index * 2
        end

        if result > 100 then
            result = result - 50
        end

        return result
    )lua";
} // namespace

// -----------------------------------------------------------------------------
// Baseline
// -----------------------------------------------------------------------------

TEST_CASE("Parser benchmarks - baseline", "[benchmark][parser]")
{
    constexpr std::string_view emptySource = "";

    constexpr std::string_view simpleSource = "local value = 42";

    constexpr std::string_view assignmentSource = "local x, y = 10, 20\n"
                                                  "x = x + y\n"
                                                  "print(x)";

    REQUIRE(parse(emptySource, LuaVersion::Lua55).succeeded());
    REQUIRE(parse(simpleSource, LuaVersion::Lua55).succeeded());
    REQUIRE(parse(assignmentSource, LuaVersion::Lua55).succeeded());

    BENCHMARK("Empty chunk")
    {
        return parse(emptySource, LuaVersion::Lua55);
    };

    BENCHMARK("Single local declaration")
    {
        return parse(simpleSource, LuaVersion::Lua55);
    };

    BENCHMARK("Declarations, assignments and calls")
    {
        return parse(assignmentSource, LuaVersion::Lua55);
    };
}

// -----------------------------------------------------------------------------
// Expressions
// -----------------------------------------------------------------------------

TEST_CASE("Parser benchmarks - expressions", "[benchmark][parser]")
{
    REQUIRE(parse(expressionSource, LuaVersion::Lua55).succeeded());

    BENCHMARK("Expression-heavy chunk - Lua 5.5")
    {
        return parse(expressionSource, LuaVersion::Lua55);
    };

    BENCHMARK("Expression-heavy chunk - Lua 5.0")
    {
        return parse(expressionSource, LuaVersion::Lua50);
    };
}

// -----------------------------------------------------------------------------
// Statements and control flow
// -----------------------------------------------------------------------------

TEST_CASE("Parser benchmarks - statements", "[benchmark][parser]")
{
    REQUIRE(parse(statementSource, LuaVersion::Lua55).succeeded());

    BENCHMARK("Complex statements and control flow")
    {
        return parse(statementSource, LuaVersion::Lua55);
    };

    BENCHMARK("Complex statements and control flow - Lua 5.0")
    {
        return parse(statementSource, LuaVersion::Lua50);
    };
}

// -----------------------------------------------------------------------------
// Language versions
// -----------------------------------------------------------------------------

TEST_CASE("Parser benchmarks - language versions", "[benchmark][parser]")
{
    REQUIRE(parse(versionSource, LuaVersion::Lua50).succeeded());
    REQUIRE(parse(versionSource, LuaVersion::Lua51).succeeded());
    REQUIRE(parse(versionSource, LuaVersion::Lua52).succeeded());
    REQUIRE(parse(versionSource, LuaVersion::Lua53).succeeded());
    REQUIRE(parse(versionSource, LuaVersion::Lua54).succeeded());
    REQUIRE(parse(versionSource, LuaVersion::Lua55).succeeded());

    BENCHMARK("Lua 5.0")
    {
        return parse(versionSource, LuaVersion::Lua50);
    };

    BENCHMARK("Lua 5.1")
    {
        return parse(versionSource, LuaVersion::Lua51);
    };

    BENCHMARK("Lua 5.2")
    {
        return parse(versionSource, LuaVersion::Lua52);
    };

    BENCHMARK("Lua 5.3")
    {
        return parse(versionSource, LuaVersion::Lua53);
    };

    BENCHMARK("Lua 5.4")
    {
        return parse(versionSource, LuaVersion::Lua54);
    };

    BENCHMARK("Lua 5.5")
    {
        return parse(versionSource, LuaVersion::Lua55);
    };
}

// -----------------------------------------------------------------------------
// Scalability
// -----------------------------------------------------------------------------

TEST_CASE("Parser benchmarks - large chunks", "[benchmark][parser]")
{
    const std::string smallChunk  = makeLargeChunk(25);
    const std::string mediumChunk = makeLargeChunk(250);
    const std::string largeChunk  = makeLargeChunk(1000);

    REQUIRE(parse(smallChunk, LuaVersion::Lua55).succeeded());
    REQUIRE(parse(mediumChunk, LuaVersion::Lua55).succeeded());
    REQUIRE(parse(largeChunk, LuaVersion::Lua55).succeeded());

    BENCHMARK("25 declarations and assignments")
    {
        return parse(smallChunk, LuaVersion::Lua55);
    };

    BENCHMARK("250 declarations and assignments")
    {
        return parse(mediumChunk, LuaVersion::Lua55);
    };

    BENCHMARK("1000 declarations and assignments")
    {
        return parse(largeChunk, LuaVersion::Lua55);
    };
}
