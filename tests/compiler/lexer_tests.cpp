#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>
#include <compiler/lexer.hpp>

using lunara::compiler::Lexer;
using lunara::compiler::LexError;
using lunara::compiler::TokenKind;
using lunara::runtime::LuaVersion;

TEST_CASE("Lua 5.0 keywords and original long brackets", "[lexer][lua-5.0]")
{
    const std::string source = "local goto global _ENV";
    const std::vector<lunara::compiler::Token> tokens = Lexer(source, LuaVersion::Lua50).tokenize();

    REQUIRE(tokens[0].kind == TokenKind::Keyword);
    REQUIRE(tokens[1].kind == TokenKind::Identifier);
    REQUIRE(tokens[2].kind == TokenKind::Identifier);
    REQUIRE(tokens[3].kind == TokenKind::Identifier);
    REQUIRE(tokens[4].kind == TokenKind::EndOfFile);

    const std::string nestedString = "[[outer [[inner]] tail]]";
    const std::vector<lunara::compiler::Token> longTokens = Lexer(nestedString, LuaVersion::Lua50).tokenize();
    REQUIRE(longTokens[0].kind == TokenKind::String);
    REQUIRE(longTokens[0].lexeme == nestedString);
}

TEST_CASE("Lua 5.0 rejects later lexical forms", "[lexer][lua-5.0]")
{
    const std::vector<lunara::compiler::Token> moduloTokens = Lexer("%", LuaVersion::Lua50).tokenize();
    REQUIRE(moduloTokens[0].kind == TokenKind::Invalid);
    REQUIRE(moduloTokens[0].error == LexError::UnsupportedFeature);

    const std::vector<lunara::compiler::Token> hexTokens = Lexer("0xff", LuaVersion::Lua50).tokenize();
    REQUIRE(hexTokens[0].kind == TokenKind::Invalid);
    REQUIRE(hexTokens[0].error == LexError::UnsupportedFeature);
}

TEST_CASE("Lua 5.1 supports modulo, length and hexadecimal integers", "[lexer][lua-5.1]")
{
    const std::string source = "% # 0xff";
    const std::vector<lunara::compiler::Token> tokens = Lexer(source, LuaVersion::Lua51).tokenize();

    REQUIRE(tokens[0].kind == TokenKind::Modulo);
    REQUIRE(tokens[1].kind == TokenKind::Length);
    REQUIRE(tokens[2].kind == TokenKind::Number);
    REQUIRE(tokens[2].lexeme == "0xff");
}

TEST_CASE("Lua 5.2 adds goto, labels, z and hex escapes", "[lexer][lua-5.2]")
{
    const std::string source = "goto ::label:: 0x1.fp4 \"\\x41\\z  text\"";
    const std::vector<lunara::compiler::Token> tokens = Lexer(source, LuaVersion::Lua52).tokenize();

    REQUIRE(tokens[0].kind == TokenKind::Keyword);
    REQUIRE(tokens[1].kind == TokenKind::DoubleColon);
    REQUIRE(tokens[2].kind == TokenKind::Identifier);
    REQUIRE(tokens[3].kind == TokenKind::DoubleColon);
    REQUIRE(tokens[4].kind == TokenKind::Number);
    REQUIRE(tokens[5].kind == TokenKind::String);
}

TEST_CASE("Lua 5.3 adds bitwise and floor-division operators", "[lexer][lua-5.3]")
{
    const std::string source = "// & ~ | << >>";
    const std::vector<lunara::compiler::Token> tokens = Lexer(source, LuaVersion::Lua53).tokenize();

    REQUIRE(tokens[0].kind == TokenKind::FloorDivide);
    REQUIRE(tokens[1].kind == TokenKind::BitwiseAnd);
    REQUIRE(tokens[2].kind == TokenKind::BitwiseNot);
    REQUIRE(tokens[3].kind == TokenKind::BitwiseOr);
    REQUIRE(tokens[4].kind == TokenKind::ShiftLeft);
    REQUIRE(tokens[5].kind == TokenKind::ShiftRight);
}

TEST_CASE("Lua 5.5 reserves global", "[lexer][lua-5.5]")
{
    const std::vector<lunara::compiler::Token> oldTokens = Lexer("global", LuaVersion::Lua54).tokenize();
    const std::vector<lunara::compiler::Token> newTokens = Lexer("global", LuaVersion::Lua55).tokenize();

    REQUIRE(oldTokens[0].kind == TokenKind::Identifier);
    REQUIRE(newTokens[0].kind == TokenKind::Keyword);
}

TEST_CASE("Lexer tracks source locations", "[lexer]")
{
    const std::string source = "local value\n= 42";
    const std::vector<lunara::compiler::Token> tokens = Lexer(source, LuaVersion::Lua55).tokenize();

    REQUIRE(tokens[2].location.line == 2);
    REQUIRE(tokens[2].location.column == 1);
}
