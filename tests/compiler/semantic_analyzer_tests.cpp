#include <catch2/catch_test_macros.hpp>

#include <compiler/parser.hpp>
#include <compiler/semantic_analyzer.hpp>

#include <algorithm>
#include <string_view>

namespace
{
    using lunara::compiler::ParseResult;
    using lunara::compiler::Parser;
    using lunara::compiler::SemanticAnalyzer;
    using lunara::compiler::SemanticError;
    using lunara::compiler::SemanticResult;
    using lunara::runtime::LuaVersion;

    SemanticResult analyze(std::string_view source, LuaVersion version)
    {
        Parser parser(source, version);
        ParseResult parsed = parser.parse();
        SemanticAnalyzer analyzer(version);
        return analyzer.analyze(std::move(parsed));
    }

    std::size_t count(const SemanticResult& result, SemanticError error)
    {
        std::size_t total = 0;
        for (const auto& diagnostic : result.diagnostics)
        {
            if (diagnostic.error == error)
            {
                ++total;
            }
        }
        return total;
    }
}

TEST_CASE("Local names resolve through lexical scopes", "[semantic-analysis][names]")
{
    const SemanticResult result = analyze(
        "local value = 10; do local inner = value; print(inner) end; return value",
        LuaVersion::Lua54);

    REQUIRE(result.parseDiagnostics.empty());
    REQUIRE(result.diagnostics.empty());
    REQUIRE(!(result.nameResolutions.empty()));

    const auto outer = std::find_if(
        result.symbols.begin(), result.symbols.end(),
        [](const auto& symbol)
        {
            return symbol.kind == lunara::compiler::SymbolKind::Local
                && symbol.declaration.lexeme == "value";
        });
    REQUIRE(outer != result.symbols.end());
}

TEST_CASE("Local declaration initializers see the outer binding", "[semantic-analysis][names]")
{
    const SemanticResult result = analyze(
        "local value = 10; do local value = value; return value end",
        LuaVersion::Lua54);

    REQUIRE(result.diagnostics.empty());

    const auto valueResolutions = std::count_if(
        result.nameResolutions.begin(), result.nameResolutions.end(),
        [](const auto& reference)
        {
            return reference.token.lexeme == "value";
        });
    REQUIRE(valueResolutions == 2);
    REQUIRE(result.nameResolutions[0].symbolId != result.nameResolutions[1].symbolId);
}

TEST_CASE("Const and close locals cannot be reassigned", "[semantic-analysis][attributes]")
{
    const SemanticResult result = analyze(
        "local fixed<const> = 1; local resource<close> = open(); fixed = 2; resource = nil",
        LuaVersion::Lua54);

    REQUIRE(count(result, SemanticError::ReadOnlyAssignment) == 2);
}

TEST_CASE("Parser rejects attributes before Lua 5.4", "[semantic-analysis][attributes]")
{
    const SemanticResult result = analyze(
        "local fixed<const> = 1",
        LuaVersion::Lua53);

    REQUIRE(!result.parseDiagnostics.empty());
}

TEST_CASE("A declaration can contain at most one close local", "[semantic-analysis][attributes]")
{
    const SemanticResult result = analyze(
        "local first<close>, second<close> = open(), open()",
        LuaVersion::Lua54);

    REQUIRE(count(result, SemanticError::MultipleCloseVariables) == 1);
}

TEST_CASE("Break requires an enclosing loop", "[semantic-analysis][control-flow]")
{
    const SemanticResult outside = analyze("break", LuaVersion::Lua55);
    REQUIRE(count(outside, SemanticError::BreakOutsideLoop) == 1);

    const SemanticResult inside = analyze("while true do break end", LuaVersion::Lua55);
    REQUIRE(count(inside, SemanticError::BreakOutsideLoop) == 0);
}

TEST_CASE("A nested function does not inherit an outer loop context", "[semantic-analysis][control-flow]")
{
    const SemanticResult result = analyze(
        "while true do local function nested() break end end",
        LuaVersion::Lua55);

    REQUIRE(count(result, SemanticError::BreakOutsideLoop) == 1);
}

TEST_CASE("Vararg expressions require a vararg function", "[semantic-analysis][functions]")
{
    const SemanticResult invalid = analyze(
        "local function ordinary() return ... end",
        LuaVersion::Lua55);
    REQUIRE(count(invalid, SemanticError::VarargOutsideFunction) == 1);

    const SemanticResult valid = analyze(
        "local function variadic(...) return ... end",
        LuaVersion::Lua55);
    REQUIRE(count(valid, SemanticError::VarargOutsideFunction) == 0);
}

TEST_CASE("Goto labels resolve within the current function", "[semantic-analysis][control-flow]")
{
    const SemanticResult missing = analyze("goto missing", LuaVersion::Lua52);
    REQUIRE(count(missing, SemanticError::UnknownLabel) == 1);

    const SemanticResult nested = analyze(
        "::done:: do goto done end",
        LuaVersion::Lua52);
    REQUIRE(count(nested, SemanticError::UnknownLabel) == 0);
}

TEST_CASE("Goto cannot jump into the scope of a local", "[semantic-analysis][control-flow]")
{
    const SemanticResult result = analyze(
        "goto target; local value = 1; ::target::",
        LuaVersion::Lua52);

    REQUIRE(count(result, SemanticError::JumpIntoLocalScope) == 1);
}

TEST_CASE("Goto may jump out of a local scope", "[semantic-analysis][control-flow]")
{
    const SemanticResult result = analyze(
        "local value = 1; goto target; ::target::",
        LuaVersion::Lua52);

    REQUIRE(count(result, SemanticError::JumpIntoLocalScope) == 0);
    REQUIRE(count(result, SemanticError::UnknownLabel) == 0);
}

TEST_CASE("Lua 5.5 requires explicit global declarations after the first declaration", "[semantic-analysis][globals]")
{
    const SemanticResult result = analyze(
        "global allowed; allowed = 1; denied = 2",
        LuaVersion::Lua55);

    REQUIRE(count(result, SemanticError::UndeclaredGlobal) == 1);
}

TEST_CASE("Lua 5.5 global const-all preserves explicit writable declarations", "[semantic-analysis][globals]")
{
    const SemanticResult result = analyze(
        "global writable; global<const> *; writable = 1; readonly = 2",
        LuaVersion::Lua55);

    REQUIRE(count(result, SemanticError::ReadOnlyAssignment) == 1);
    REQUIRE(count(result, SemanticError::UndeclaredGlobal) == 0);
}

TEST_CASE("Global declarations are scoped to their lexical block", "[semantic-analysis][globals]")
{
    const SemanticResult result = analyze(
        "do global inside; inside = 1; outside = 2 end; outside = 3",
        LuaVersion::Lua55);

    REQUIRE(count(result, SemanticError::UndeclaredGlobal) == 1);
}

TEST_CASE("Lua 5.5 for-loop control variables are read-only", "[semantic-analysis][loops]")
{
    const SemanticResult numeric = analyze(
        "for index = 1, 3 do index = 2 end",
        LuaVersion::Lua55);
    REQUIRE(count(numeric, SemanticError::ReadOnlyAssignment) == 1);

    const SemanticResult generic = analyze(
        "for key, value in pairs(items) do key = 2; value = 3 end",
        LuaVersion::Lua55);
    REQUIRE(count(generic, SemanticError::ReadOnlyAssignment) == 1);
}

TEST_CASE("Earlier Lua for-loop control variables remain assignable by this semantic rule set", "[semantic-analysis][loops]")
{
    const SemanticResult result = analyze(
        "for index = 1, 3 do index = 2 end",
        LuaVersion::Lua54);

    REQUIRE(count(result, SemanticError::ReadOnlyAssignment) == 0);
}

TEST_CASE("Repeat condition can resolve locals declared in the body", "[semantic-analysis][loops]")
{
    const SemanticResult result = analyze(
        "repeat local ready = true until ready",
        LuaVersion::Lua55);

    REQUIRE(result.diagnostics.empty());
    REQUIRE(result.nameResolutions.size() == 1);
}

TEST_CASE("Duplicate labels cannot shadow visible enclosing labels", "[semantic-analysis][control-flow]")
{
    const SemanticResult result = analyze(
        "::shared:: do ::shared:: end",
        LuaVersion::Lua52);

    REQUIRE(count(result, SemanticError::DuplicateLabel) == 1);
}

TEST_CASE("Labels with the same name in sibling blocks are independent", "[semantic-analysis][control-flow]")
{
    const SemanticResult result = analyze(
        "do ::shared:: end; do ::shared:: end",
        LuaVersion::Lua52);

    REQUIRE(count(result, SemanticError::DuplicateLabel) == 0);
}

TEST_CASE("Nested functions cannot jump to labels in their enclosing function", "[semantic-analysis][control-flow]")
{
    const SemanticResult result = analyze(
        "::outer:: local function nested() goto outer end",
        LuaVersion::Lua52);

    REQUIRE(count(result, SemanticError::UnknownLabel) == 1);
}

TEST_CASE("Captured local references retain the outer symbol identity", "[semantic-analysis][functions]")
{
    const SemanticResult result = analyze(
        "local captured = 1; local function read() return captured end",
        LuaVersion::Lua55);

    REQUIRE(result.diagnostics.empty());

    const auto capturedReferences = std::count_if(
        result.nameResolutions.begin(), result.nameResolutions.end(),
        [](const auto& reference)
        {
            return reference.token.lexeme == "captured";
        });
    REQUIRE(capturedReferences == 1);

    const auto outerSymbol = std::find_if(
        result.symbols.begin(), result.symbols.end(),
        [](const auto& symbol)
        {
            return symbol.kind == lunara::compiler::SymbolKind::Local
                && symbol.declaration.lexeme == "captured";
        });
    REQUIRE(outerSymbol != result.symbols.end());
    REQUIRE(result.nameResolutions.front().symbolId == outerSymbol->id);
}

TEST_CASE("Implicit globals keep the same symbol identity across nested blocks", "[semantic-analysis][globals]")
{
    const SemanticResult result = analyze(
        "global<const> *; do print() end; print()",
        LuaVersion::Lua55);

    REQUIRE(result.diagnostics.empty());
    REQUIRE(result.nameResolutions.size() == 2);
    REQUIRE(result.nameResolutions[0].symbolId == result.nameResolutions[1].symbolId);
}

TEST_CASE("Lua 5.0 vararg functions expose the legacy arg table", "[semantic-analysis][functions][lua-5.0]")
{
    const SemanticResult result = analyze(
        "local function legacy(...) return arg end",
        LuaVersion::Lua50);

    REQUIRE(result.diagnostics.empty());
    REQUIRE(result.nameResolutions.size() == 1);
    REQUIRE(result.nameResolutions.front().token.lexeme == "arg");
    REQUIRE(result.symbols[result.nameResolutions.front().symbolId].kind
        == lunara::compiler::SymbolKind::VarargTable);
}

TEST_CASE("Lua 5.0 does not support a vararg expression", "[semantic-analysis][functions][lua-5.0]")
{
    const SemanticResult result = analyze(
        "local function legacy(...) return ... end",
        LuaVersion::Lua50);

    REQUIRE(!result.parseDiagnostics.empty());
}

TEST_CASE("Lua 5.5 named vararg tables are read-only", "[semantic-analysis][functions][lua-5.5]")
{
    const SemanticResult result = analyze(
        "local function named(...arguments) arguments = {} end",
        LuaVersion::Lua55);

    REQUIRE(count(result, SemanticError::ReadOnlyAssignment) == 1);
}

TEST_CASE("Lua 5.2 and later provide an implicit lexical _ENV binding", "[semantic-analysis][environment]")
{
    const SemanticResult result = analyze("return _ENV", LuaVersion::Lua52);

    REQUIRE(result.diagnostics.empty());
    REQUIRE(result.nameResolutions.size() == 1);
    const auto& resolution = result.nameResolutions.front();
    REQUIRE(result.symbols[resolution.symbolId].kind
        == lunara::compiler::SymbolKind::Environment);
    REQUIRE(result.symbols[resolution.symbolId].isImplicit);
}

TEST_CASE("Global name references retain their lexical _ENV binding", "[semantic-analysis][environment]")
{
    const SemanticResult result = analyze("print()", LuaVersion::Lua54);

    REQUIRE(result.diagnostics.empty());
    REQUIRE(result.nameResolutions.size() == 1);
    REQUIRE(result.nameResolutions.front().environmentSymbolId.has_value());
    REQUIRE(result.symbols[*result.nameResolutions.front().environmentSymbolId].kind
        == lunara::compiler::SymbolKind::Environment);
}

TEST_CASE("A local _ENV shadows the implicit environment for global accesses", "[semantic-analysis][environment]")
{
    const SemanticResult result = analyze(
        "local _ENV = _ENV; print()",
        LuaVersion::Lua55);

    REQUIRE(result.diagnostics.empty());
    REQUIRE(result.nameResolutions.size() == 2);

    const auto environmentReference = std::find_if(
        result.nameResolutions.begin(), result.nameResolutions.end(),
        [](const auto& reference)
        {
            return reference.token.lexeme == "print";
        });
    REQUIRE(environmentReference != result.nameResolutions.end());
    REQUIRE(environmentReference->environmentSymbolId.has_value());
    REQUIRE(result.symbols[*environmentReference->environmentSymbolId].kind
        == lunara::compiler::SymbolKind::Local);
}

TEST_CASE("Lua 5.1 does not have the implicit _ENV local", "[semantic-analysis][environment]")
{
    const SemanticResult result = analyze("return _ENV", LuaVersion::Lua51);

    REQUIRE(result.diagnostics.empty());
    REQUIRE(result.nameResolutions.size() == 1);
    REQUIRE(result.symbols[result.nameResolutions.front().symbolId].kind
        == lunara::compiler::SymbolKind::Global);
    REQUIRE(!result.nameResolutions.front().environmentSymbolId.has_value());
}
