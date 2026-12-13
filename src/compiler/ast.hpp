
#pragma once

#include <compiler/token.hpp>

#include <memory>
#include <memory_resource>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace lunara::compiler {

struct Expression;
struct Statement;
struct Block;

template <typename T>
struct AstDeleter final
{
    void operator()(T* pointer) const noexcept;
};

using ExpressionPtr = std::unique_ptr<Expression, AstDeleter<Expression>>;
using StatementPtr  = std::unique_ptr<Statement, AstDeleter<Statement>>;
using BlockPtr      = std::unique_ptr<Block, AstDeleter<Block>>;

/** @brief Represents the Lua nil literal. */
struct NilLiteral final
{};

/** @brief Represents a Lua boolean literal. */
struct BooleanLiteral final
{
    bool value = false;
};

/** @brief Represents a numeric literal using its original source spelling. */
struct NumberLiteral final
{
    Token token;
};

/** @brief Represents a string literal using its original source spelling. */
struct StringLiteral final
{
    Token token;
};

/** @brief Represents use of the variadic argument expression. */
struct VarargExpression final
{};

/** @brief Represents a reference to a named variable. */
struct NameExpression final
{
    Token name;
};

/** @brief Represents a unary operator expression. */
struct UnaryExpression final
{
    Token         operation;
    ExpressionPtr operand;
};

/** @brief Represents a binary operator expression. */
struct BinaryExpression final
{
    Token         operation;
    ExpressionPtr left;
    ExpressionPtr right;
};

/** @brief Represents an explicitly parenthesized expression. */
struct ParenthesizedExpression final
{
    ExpressionPtr expression;
};

/** @brief Represents indexed access such as `value[key]`. */
struct IndexExpression final
{
    ExpressionPtr object;
    ExpressionPtr index;
};

/** @brief Represents member access such as `value.name`. */
struct MemberExpression final
{
    ExpressionPtr object;
    Token         member;
};

/** @brief Represents a function call, including an optional method name. */
struct CallExpression final
{
    ExpressionPtr                   expression;
    std::optional<Token>            method;
    std::pmr::vector<ExpressionPtr> arguments;

    CallExpression(ExpressionPtr expression, std::optional<Token> method,
                   std::pmr::vector<ExpressionPtr> arguments)
        : expression(std::move(expression))
        , method(std::move(method))
        , arguments(std::move(arguments))
    {
    }
};

/** @brief Describes the syntactic form of a field in a table constructor. */
enum class TableFieldKind
{
    Array,
    Named,
    Keyed
};

/** @brief Represents one field in a table constructor. */
struct TableField final
{
    TableFieldKind kind = TableFieldKind::Array;
    Token          name;
    ExpressionPtr  key;
    ExpressionPtr  value;
};

/** @brief Represents a table constructor and its fields. */
struct TableConstructorExpression final
{
    explicit TableConstructorExpression(std::pmr::memory_resource* resource) : fields(resource) {}

    std::pmr::vector<TableField> fields;
};

/** @brief Represents a function's parameters, vararg marker, and body. */
struct FunctionDefinition final
{
    explicit FunctionDefinition(std::pmr::memory_resource* resource) : parameters(resource) {}

    std::pmr::vector<Token> parameters;
    bool                    isVararg = false;
    std::optional<Token>    varargName;
    BlockPtr                body;
};

/** @brief Represents an anonymous function expression. */
struct FunctionExpression final
{
    FunctionDefinition function;
};

/** @brief Represents a syntactically invalid expression retained for error recovery. */
struct InvalidExpression final
{};

/**
 * @brief A Lua expression node.
 *
 * Literal and identifier nodes retain their original tokens. Their lexeme
 * views remain valid because ParseResult retains the source text.
 */
struct Expression final
{
    using Node =
        std::variant<NilLiteral, BooleanLiteral, NumberLiteral, StringLiteral, VarargExpression,
                     NameExpression, UnaryExpression, BinaryExpression, ParenthesizedExpression,
                     IndexExpression, MemberExpression, CallExpression, TableConstructorExpression,
                     FunctionExpression, InvalidExpression>;

    SourceLocation location;
    Node           node;
};

/** @brief Describes the supported attributes on a variable declaration. */
enum class VariableAttribute
{
    None,
    Const,
    Close
};

/** @brief Represents a declared variable and its optional attribute. */
struct VariableDeclaration final
{
    Token             name;
    VariableAttribute attribute = VariableAttribute::None;
};

/** @brief Represents a local variable declaration. */
struct LocalDeclarationStatement final
{
    LocalDeclarationStatement(std::pmr::vector<VariableDeclaration> variables,
                              std::pmr::vector<ExpressionPtr>       initializers,
                              VariableAttribute                     prefixAttribute)
        : variables(std::move(variables))
        , initializers(std::move(initializers))
        , prefixAttribute(prefixAttribute)
    {
    }

    std::pmr::vector<VariableDeclaration> variables;
    std::pmr::vector<ExpressionPtr>       initializers;
    VariableAttribute                     prefixAttribute = VariableAttribute::None;
};

/** @brief Represents a Lua 5.5 global declaration. */
struct GlobalDeclarationStatement final
{
    explicit GlobalDeclarationStatement(std::pmr::memory_resource* resource)
        : variables(resource), initializers(resource)
    {
    }

    std::pmr::vector<VariableDeclaration> variables;
    std::pmr::vector<ExpressionPtr>       initializers;
    bool                                  declaresAll     = false;
    VariableAttribute                     prefixAttribute = VariableAttribute::None;
    VariableAttribute                     allAttribute    = VariableAttribute::None;
};

/** @brief Represents an assignment to one or more variables. */
struct AssignmentStatement final
{
    AssignmentStatement(std::pmr::vector<ExpressionPtr> targets,
                        std::pmr::vector<ExpressionPtr> values)
        : targets(std::move(targets)), values(std::move(values))
    {
    }

    std::pmr::vector<ExpressionPtr> targets;
    std::pmr::vector<ExpressionPtr> values;
};

/** @brief Represents a function call used as a statement. */
struct CallStatement final
{
    ExpressionPtr call;
};

/** @brief Represents an explicit `do ... end` block. */
struct DoStatement final
{
    BlockPtr body;
};

/** @brief Represents a `while` loop. */
struct WhileStatement final
{
    ExpressionPtr condition;
    BlockPtr      body;
};

/** @brief Represents a `repeat ... until` loop. */
struct RepeatStatement final
{
    BlockPtr      body;
    ExpressionPtr condition;
};

/** @brief Represents one condition/body pair in an if statement. */
struct IfBranch final
{
    ExpressionPtr condition;
    BlockPtr      body;
};

/** @brief Represents an if statement, including elseif and optional else branches. */
struct IfStatement final
{
    explicit IfStatement(std::pmr::memory_resource* resource) : branches(resource) {}

    std::pmr::vector<IfBranch> branches;
    BlockPtr                   elseBody;
};

/** @brief Represents a numeric `for` loop. */
struct NumericForStatement final
{
    Token         variable;
    ExpressionPtr initial;
    ExpressionPtr limit;
    ExpressionPtr step;
    BlockPtr      body;
};

/** @brief Represents a generic `for ... in` loop. */
struct GenericForStatement final
{
    explicit GenericForStatement(std::pmr::memory_resource* resource)
        : variables(resource), values(resource)
    {
    }

    std::pmr::vector<Token>         variables;
    std::pmr::vector<ExpressionPtr> values;
    BlockPtr                        body;
};

/** @brief Represents a named or method-style function declaration. */
struct FunctionDeclarationStatement final
{
    ExpressionPtr      target;
    bool               isMethod = false;
    FunctionDefinition function;
};

/** @brief Represents a `local function` declaration. */
struct LocalFunctionStatement final
{
    Token              name;
    FunctionDefinition function;
};

/** @brief Represents a Lua 5.5 `global function` declaration. */
struct GlobalFunctionStatement final
{
    Token              name;
    FunctionDefinition function;
};

/** @brief Represents a return statement. */
struct ReturnStatement final
{
    explicit ReturnStatement(std::pmr::vector<ExpressionPtr> values) : values(std::move(values)) {}

    std::pmr::vector<ExpressionPtr> values;
};

/** @brief Represents a break statement. */
struct BreakStatement final
{};

/** @brief Represents a Lua 5.2 or later goto statement. */
struct GotoStatement final
{
    Token label;
};

/** @brief Represents a Lua 5.2 or later label declaration. */
struct LabelStatement final
{
    Token label;
};

/** @brief Represents an empty statement (`;`) in Lua 5.1 and later. */
struct EmptyStatement final
{};

/** @brief Represents a statement rejected by the parser but retained during recovery. */
struct InvalidStatement final
{};

/** @brief A statement node containing one of the supported Lua statement forms. */
struct Statement final
{
    using Node =
        std::variant<EmptyStatement, AssignmentStatement, CallStatement, DoStatement,
                     WhileStatement, RepeatStatement, IfStatement, NumericForStatement,
                     GenericForStatement, FunctionDeclarationStatement, LocalFunctionStatement,
                     GlobalFunctionStatement, LocalDeclarationStatement, GlobalDeclarationStatement,
                     ReturnStatement, BreakStatement, GotoStatement, LabelStatement,
                     InvalidStatement>;

    SourceLocation location;
    Node           node;
};

/** @brief Represents a sequence of statements in a Lua chunk or nested block. */
struct Block final
{
    explicit Block(std::pmr::memory_resource* resource) : statements(resource) {}

    SourceLocation                 location;
    std::pmr::vector<StatementPtr> statements;
};

template <typename T>
void AstDeleter<T>::operator()(T* pointer) const noexcept
{
    if (pointer != nullptr) {
        pointer->~T();
    }
}

} // namespace lunara::compiler
