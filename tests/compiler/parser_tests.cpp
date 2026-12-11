#include <catch2/catch_test_macros.hpp>

#include <compiler/parser.hpp>

#include <variant>

using namespace lunara::compiler;
using lunara::runtime::LuaVersion;

namespace
{
    /** @brief Parses a source fragment using the requested Lua language version. */
    ParseResult parse(std::string_view source, LuaVersion version)
    {
        Parser parser(source, version);
        return parser.parse();
    }
}

TEST_CASE("Parser accepts an empty chunk", "[parser][chunk]")
{
    const ParseResult result = parse("", LuaVersion::Lua50);

    REQUIRE(result.succeeded());
    REQUIRE(result.chunk != nullptr);
    REQUIRE(result.chunk->statements.empty());
}

TEST_CASE("Parser builds local declarations and assignments", "[parser][statements]")
{
    const ParseResult result = parse(
        "local x, y = 10, 20\nx = x + y\nprint(x)",
        LuaVersion::Lua55);

    REQUIRE(result.succeeded());
    REQUIRE(result.chunk->statements.size() == 3);
    REQUIRE(std::holds_alternative<LocalDeclarationStatement>(result.chunk->statements[0]->node));
    REQUIRE(std::holds_alternative<AssignmentStatement>(result.chunk->statements[1]->node));
    REQUIRE(std::holds_alternative<CallStatement>(result.chunk->statements[2]->node));
}

TEST_CASE("Parser respects Lua operator precedence and associativity", "[parser][expressions]")
{
    const ParseResult result = parse("local value = -2 ^ 3 ^ 4", LuaVersion::Lua55);

    REQUIRE(result.succeeded());
    const auto* declaration = std::get_if<LocalDeclarationStatement>(
        &result.chunk->statements[0]->node);
    REQUIRE(declaration != nullptr);
    REQUIRE(declaration->initializers.size() == 1);

    const auto* unary = std::get_if<UnaryExpression>(&declaration->initializers[0]->node);
    REQUIRE(unary != nullptr);

    const auto* power = std::get_if<BinaryExpression>(&unary->operand->node);
    REQUIRE(power != nullptr);
    REQUIRE(power->operation.kind == TokenKind::Power);

    const auto* rightPower = std::get_if<BinaryExpression>(&power->right->node);
    REQUIRE(rightPower != nullptr);
    REQUIRE(rightPower->operation.kind == TokenKind::Power);
}

TEST_CASE("Parser accepts blocks, branches, loops, functions, and tables", "[parser][statements]")
{
    constexpr std::string_view source = R"lua(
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

    const ParseResult result = parse(source, LuaVersion::Lua55);
    REQUIRE(result.succeeded());
    REQUIRE(result.chunk->statements.size() == 4);
}

TEST_CASE("Parser accepts goto and labels from Lua 5.2", "[parser][versions]")
{
    const std::string_view source = "::again:: goto again";

    const ParseResult lua51 = parse(source, LuaVersion::Lua51);
    const ParseResult lua52 = parse(source, LuaVersion::Lua52);

    REQUIRE_FALSE(lua51.succeeded());
    REQUIRE(lua52.succeeded());
    REQUIRE(std::holds_alternative<LabelStatement>(lua52.chunk->statements[0]->node));
    REQUIRE(std::holds_alternative<GotoStatement>(lua52.chunk->statements[1]->node));
}

TEST_CASE("Parser accepts bitwise operators from Lua 5.3", "[parser][versions]")
{
    const ParseResult lua52 = parse("local value = 1 & 2", LuaVersion::Lua52);
    const ParseResult lua53 = parse("local value = 1 & 2", LuaVersion::Lua53);

    REQUIRE_FALSE(lua52.succeeded());
    REQUIRE(lua53.succeeded());
}

TEST_CASE("Parser accepts local attributes from Lua 5.4", "[parser][versions]")
{
    const ParseResult lua53 = parse("local value<const> = 1", LuaVersion::Lua53);
    const ParseResult lua54 = parse("local value<const>, resource<close> = 1, open()", LuaVersion::Lua54);

    REQUIRE_FALSE(lua53.succeeded());
    REQUIRE(lua54.succeeded());

    const auto* declaration = std::get_if<LocalDeclarationStatement>(
        &lua54.chunk->statements[0]->node);
    REQUIRE(declaration != nullptr);
    REQUIRE(declaration->variables.size() == 2);
    REQUIRE(declaration->variables[0].attribute == VariableAttribute::Const);
    REQUIRE(declaration->variables[1].attribute == VariableAttribute::Close);
}

TEST_CASE("Parser accepts global declarations and named varargs from Lua 5.5", "[parser][versions]")
{
    const ParseResult lua54 = parse(
        "global<const> *\n global value = 1\n function collect(... values) return values end",
        LuaVersion::Lua54);
    const ParseResult lua55 = parse(
        "global<const> *\n global value = 1\n function collect(... values) return values end",
        LuaVersion::Lua55);

    REQUIRE_FALSE(lua54.succeeded());
    REQUIRE(lua55.succeeded());
    REQUIRE(std::holds_alternative<GlobalDeclarationStatement>(lua55.chunk->statements[0]->node));
    REQUIRE(std::holds_alternative<GlobalDeclarationStatement>(lua55.chunk->statements[1]->node));
}

TEST_CASE("Parser retains source text for AST token views", "[parser][lifetime]")
{
    ParseResult result;
    {
        Parser parser("local retained = 42", LuaVersion::Lua55);
        result = parser.parse();
    }

    REQUIRE(result.succeeded());
    const auto* declaration = std::get_if<LocalDeclarationStatement>(
        &result.chunk->statements[0]->node);
    REQUIRE(declaration != nullptr);
    REQUIRE(declaration->variables[0].name.lexeme == "retained");
    REQUIRE(declaration->initializers[0] != nullptr);
}


TEST_CASE("Lua 5.5 supports prefixed local attributes and global functions", "[parser][versions]")
{
    const ParseResult result = parse(
        "local<const> first, second = 1, 2\n"
        "global function initialize() return true end",
        LuaVersion::Lua55);

    REQUIRE(result.succeeded());
    REQUIRE(std::holds_alternative<LocalDeclarationStatement>(result.chunk->statements[0]->node));
    REQUIRE(std::holds_alternative<GlobalFunctionStatement>(result.chunk->statements[1]->node));

    const auto* declaration = std::get_if<LocalDeclarationStatement>(
        &result.chunk->statements[0]->node);
    REQUIRE(declaration != nullptr);
    REQUIRE(declaration->prefixAttribute == VariableAttribute::Const);
}

TEST_CASE("Parser reports a return statement that is not last in modern Lua", "[parser][diagnostics]")
{
    const ParseResult lua51 = parse("return 1; local value = 2", LuaVersion::Lua51);
    const ParseResult lua50 = parse("return 1; local value = 2", LuaVersion::Lua50);

    REQUIRE_FALSE(lua51.succeeded());
    REQUIRE(lua50.succeeded());
}


TEST_CASE("Break statement position follows the selected Lua grammar", "[parser][versions]")
{
    const ParseResult lua51 = parse("break; local value = 2", LuaVersion::Lua51);
    const ParseResult lua52 = parse("break; local value = 2", LuaVersion::Lua52);

    REQUIRE_FALSE(lua51.succeeded());
    REQUIRE(lua52.succeeded());
}

TEST_CASE("Parser distinguishes method calls from ordinary calls", "[parser][expressions]")
{
    const ParseResult result = parse("object:run(1, 2)", LuaVersion::Lua55);

    REQUIRE(result.succeeded());
    const auto* callStatement = std::get_if<CallStatement>(&result.chunk->statements[0]->node);
    REQUIRE(callStatement != nullptr);

    const auto* call = std::get_if<CallExpression>(&callStatement->call->node);
    REQUIRE(call != nullptr);
    REQUIRE(call->method.has_value());
    REQUIRE(call->method->lexeme == "run");
    REQUIRE(call->arguments.size() == 2);
}
