#include <catch2/catch_test_macros.hpp>
#include <runtime/language_features.hpp>

using namespace lunara::runtime;

TEST_CASE("Lua 5.1 language features", "[language-features][lua-5.1]")
{
    const LuaVersion version = LuaVersion::Lua51;

    REQUIRE_FALSE(supports(version, LanguageFeature::GotoAndLabels));

    REQUIRE_FALSE(supports(version, LanguageFeature::IntegerSubtype));

    REQUIRE_FALSE(supports(version, LanguageFeature::BitwiseOperators));

    REQUIRE_FALSE(supports(version, LanguageFeature::GlobalDeclarations));
}

TEST_CASE("Lua 5.2 language features", "[language-features][lua-5.2]")
{
    const LuaVersion version = LuaVersion::Lua52;

    REQUIRE(supports(version, LanguageFeature::GotoAndLabels));

    REQUIRE(supports(version, LanguageFeature::LexicalEnvironmentUpvalue));

    REQUIRE_FALSE(supports(version, LanguageFeature::IntegerSubtype));
}

TEST_CASE("Lua 5.3 language features", "[language-features][lua-5.3]")
{
    const LuaVersion version = LuaVersion::Lua53;

    REQUIRE(supports(version, LanguageFeature::IntegerSubtype));

    REQUIRE(supports(version, LanguageFeature::FloorDivisionOperator));

    REQUIRE(supports(version, LanguageFeature::BitwiseOperators));

    REQUIRE_FALSE(supports(version, LanguageFeature::LocalConstAttribute));
}

TEST_CASE("Lua 5.4 language features", "[language-features][lua-5.4]")
{
    const LuaVersion version = LuaVersion::Lua54;

    REQUIRE(supports(version, LanguageFeature::LocalConstAttribute));

    REQUIRE(supports(version, LanguageFeature::LocalCloseAttribute));

    REQUIRE(supports(version, LanguageFeature::GenericForClosingValue));

    REQUIRE_FALSE(supports(version, LanguageFeature::GlobalDeclarations));
}

TEST_CASE("Lua 5.5 language features", "[language-features][lua-5.5]")
{
    const LuaVersion version = LuaVersion::Lua55;

    REQUIRE(supports(version, LanguageFeature::GlobalDeclarations));

    REQUIRE(supports(version, LanguageFeature::NamedVarargTable));

    REQUIRE(supports(version, LanguageFeature::ReadOnlyForLoopVariables));
}
/*
TEST_CASE("Version-specific keywords")
{

    REQUIRE(isKeyword("local", LuaVersion::Lua51));

    REQUIRE_FALSE(isKeyword("goto", LuaVersion::Lua51));
    REQUIRE(isKeyword("goto", LuaVersion::Lua52));

    REQUIRE_FALSE(isKeyword("global", LuaVersion::Lua54));
    REQUIRE(isKeyword("global", LuaVersion::Lua55));

    REQUIRE_FALSE(isKeyword("_ENV", LuaVersion::Lua55));
}
*/
TEST_CASE("Feature information")
{
    const LanguageFeatureInfo* info = featureInfo(LanguageFeature::BitwiseOperators);

    REQUIRE(info != nullptr);

    REQUIRE(info->introducedIn == LuaVersion::Lua53);
    REQUIRE(info->name == "bitwise operators");

    REQUIRE(featureInfo(static_cast<LanguageFeature>(255)) == nullptr);
}