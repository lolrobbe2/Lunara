#include <compiler/lexer.hpp>
#include <compiler/parser.hpp>

#include <algorithm>
#include <type_traits>
#include <utility>

namespace lunara::compiler {
namespace {


template <typename T, typename... Args>
std::unique_ptr<T, AstDeleter<T>> makeAstNode(detail::AstStorage& storage, Args&&... args)
{
    void* memory = storage.resource().allocate(sizeof(T), alignof(T));

    T* object = nullptr;

    if constexpr (std::is_constructible_v<T, std::pmr::memory_resource*, Args...>) {
        object = ::new (memory) T(&storage.resource(), std::forward<Args>(args)...);
    } else {
        object = ::new (memory) T{std::forward<Args>(args)...};
    }

    return std::unique_ptr<T, AstDeleter<T>>(object);
}

template <typename T>
bool holds(const ExpressionPtr& expression) noexcept
{
    return expression && std::holds_alternative<T>(expression->node);
}

bool isTerminatorKeyword(const Token& token) noexcept
{
    if (token.kind != TokenKind::Keyword) {
        return false;
    }

    return token.lexeme == "end" || token.lexeme == "else" || token.lexeme == "elseif" ||
           token.lexeme == "until";
}
} // namespace

Parser::Parser(std::string_view source, runtime::LuaVersion version)
    : source_(std::make_shared<const std::string>(source)), version_(version)
{
    Lexer lexer(*source_, version_);
    tokens_ = lexer.tokenize();
}

ParseResult Parser::parse()
{
    astResource_ = std::make_unique<detail::AstStorage>();

    current_ = 0;
    diagnostics_.clear();

    BlockPtr chunk = parseBlock();

    while (!atEnd()) {
        const Token token = advance();

        report(ParseError::UnexpectedToken, token, "Unexpected token after the end of the chunk.",
               token.error);
    }

    ParseResult result;

    result.source      = source_;
    result.astStorage  = std::move(astResource_);
    result.chunk       = std::move(chunk);
    result.diagnostics = std::move(diagnostics_);

    return result;
}

const Token& Parser::peek(std::size_t lookahead) const noexcept
{
    const std::size_t index = current_ + lookahead;
    if (index >= tokens_.size()) {
        return tokens_.back();
    }

    return tokens_[index];
}

const Token& Parser::previous() const noexcept
{
    return tokens_[current_ == 0 ? 0 : current_ - 1];
}

bool Parser::atEnd() const noexcept
{
    return peek().kind == TokenKind::EndOfFile;
}

Token Parser::advance() noexcept
{
    const Token& token = peek();

    if (token.kind == TokenKind::EndOfFile) {
        return previous();
    }

    ++current_;
    return token;
}

bool Parser::check(TokenKind kind) const noexcept
{
    return peek().kind == kind;
}

bool Parser::match(TokenKind kind) noexcept
{
    const Token& token = peek();

    if (token.kind != kind) {
        return false;
    }

    if (kind != TokenKind::EndOfFile) {
        ++current_;
    }

    return true;
}

bool Parser::checkKeyword(std::string_view keyword) const noexcept
{
    return peek().kind == TokenKind::Keyword && peek().lexeme == keyword;
}

bool Parser::matchKeyword(std::string_view keyword) noexcept
{
    const Token& token = peek();

    if (token.kind != TokenKind::Keyword || token.lexeme != keyword) {
        return false;
    }

    ++current_;
    return true;
}

Token Parser::consume(TokenKind kind, std::string_view expectation)
{
    if (check(kind)) {
        return advance();
    }

    const Token token = peek();
    report(ParseError::ExpectedToken, token, "Expected " + std::string(expectation) + ".",
           token.error);
    return {kind, {}, token.location, LexError::None};
}

Token Parser::consumeIdentifier(std::string_view expectation)
{
    return consume(TokenKind::Identifier, expectation);
}

void Parser::report(ParseError error, const Token& token, std::string message,
                    LexError lexicalError)
{
    diagnostics_.push_back({error, token.location, std::move(message), lexicalError});
}

bool Parser::isAtLeast(runtime::LuaVersion version) const noexcept
{
    return runtime::isAtLeast(version_, version);
}

bool Parser::isBlockTerminator() const noexcept
{
    return atEnd() || isTerminatorKeyword(peek());
}

void Parser::synchronizeStatement() noexcept
{
    while (!atEnd()) {
        if (current_ > 0 && previous().kind == TokenKind::Semicolon) {
            return;
        }

        if (isBlockTerminator()) {
            return;
        }

        if (peek().kind == TokenKind::Keyword &&
            (peek().lexeme == "local" || peek().lexeme == "function" || peek().lexeme == "if" ||
             peek().lexeme == "for" || peek().lexeme == "while" || peek().lexeme == "repeat" ||
             peek().lexeme == "do" || peek().lexeme == "return" || peek().lexeme == "break" ||
             peek().lexeme == "goto" || peek().lexeme == "global")) {
            return;
        }

        advance();
    }
}

BlockPtr Parser::parseBlock()
{
    BlockPtr block  = makeAstNode<Block>(*astResource_);
    block->location = peek().location;

    while (!isBlockTerminator()) {
        const std::size_t startIndex = current_;

        if (match(TokenKind::Semicolon)) {
            if (!isAtLeast(runtime::LuaVersion::Lua51)) {
                report(ParseError::UnexpectedToken, previous(),
                       "Standalone empty statements are not part of Lua 5.0 syntax.");
                block->statements.push_back(makeStatement(previous().location, InvalidStatement{}));
            } else {
                block->statements.push_back(makeStatement(previous().location, EmptyStatement{}));
            }

            continue;
        }

        if (check(TokenKind::Invalid)) {
            const Token invalid = advance();
            report(ParseError::UnexpectedToken, invalid, "The lexer produced an invalid token.",
                   invalid.error);
            block->statements.push_back(makeStatement(invalid.location, InvalidStatement{}));
            continue;
        }

        StatementPtr statement = parseStatement();
        if (statement) {
            const bool isLastStatement = std::holds_alternative<ReturnStatement>(statement->node) ||
                                         (version_ == runtime::LuaVersion::Lua51 &&
                                          std::holds_alternative<BreakStatement>(statement->node));
            block->statements.push_back(std::move(statement));

            match(TokenKind::Semicolon);

            if (isLastStatement && isAtLeast(runtime::LuaVersion::Lua51) && !isBlockTerminator()) {
                report(ParseError::ReturnMustBeLast, peek(),
                       "A return or break statement must be the last statement in its block.");
            }
        }

        if (current_ == startIndex) {
            const Token stuck = advance();
            report(ParseError::UnexpectedToken, stuck, "Unable to continue parsing this statement.",
                   stuck.error);
        }
    }

    return block;
}


StatementPtr Parser::parseStatement()
{
    const Token&         token = peek();
    const SourceLocation start = token.location;

    if (token.kind == TokenKind::Keyword) {
        const std::string_view keyword = token.lexeme;

        if (keyword == "if") {
            ++current_;
            return parseIfStatement(start);
        }

        if (keyword == "for") {
            ++current_;
            return parseForStatement(start);
        }

        if (keyword == "local") {
            ++current_;
            return parseLocalStatement(start);
        }

        if (keyword == "global") {
            ++current_;
            return parseGlobalStatement(start);
        }

        if (keyword == "function") {
            ++current_;
            return parseFunctionDeclaration(start);
        }

        if (keyword == "return") {
            ++current_;
            return parseReturnStatement(start);
        }

        if (keyword == "break") {
            ++current_;
            return parseBreakStatement(start);
        }

        if (keyword == "goto") {
            ++current_;
            return parseGotoStatement(start);
        }

        if (keyword == "do") {
            ++current_;

            BlockPtr body = parseBlock();

            const Token endToken = peek();

            if (!matchKeyword("end")) {
                report(ParseError::ExpectedToken, endToken,
                       "Expected 'end' to close the do block.");
            }

            return makeStatement(start, DoStatement{std::move(body)});
        }

        if (keyword == "while") {
            ++current_;

            ExpressionPtr condition = parseExpression();

            const Token doToken = peek();

            if (!matchKeyword("do")) {
                report(ParseError::ExpectedToken, doToken,
                       "Expected 'do' after the while condition.");
            }

            BlockPtr body = parseBlock();

            const Token endToken = peek();

            if (!matchKeyword("end")) {
                report(ParseError::ExpectedToken, endToken,
                       "Expected 'end' to close the while loop.");
            }

            return makeStatement(start, WhileStatement{std::move(condition), std::move(body)});
        }

        if (keyword == "repeat") {
            ++current_;

            BlockPtr body = parseBlock();

            const Token untilToken = peek();

            if (!matchKeyword("until")) {
                report(ParseError::ExpectedToken, untilToken,
                       "Expected 'until' after the repeat block.");
            }

            ExpressionPtr condition = parseExpression();

            return makeStatement(start, RepeatStatement{std::move(body), std::move(condition)});
        }
    }

    if (token.kind == TokenKind::DoubleColon) {
        ++current_;
        return parseLabelStatement(start);
    }

    if (token.kind == TokenKind::Identifier || token.kind == TokenKind::LeftParen) {
        return parsePrefixStatement(start);
    }

    const Token unexpected = advance();

    report(ParseError::InvalidStatement, unexpected, "Expected a Lua statement.", unexpected.error);

    return makeStatement(start, InvalidStatement{});
}


StatementPtr Parser::parseIfStatement(SourceLocation start)
{
    IfStatement statement{&astResource_->resource()};

    ExpressionPtr condition = parseExpression();
    const Token   thenToken = peek();
    if (!matchKeyword("then")) {
        report(ParseError::ExpectedToken, thenToken, "Expected 'then' after the if condition.");
    }
    statement.branches.push_back({std::move(condition), parseBlock()});

    while (matchKeyword("elseif")) {
        ExpressionPtr branchCondition = parseExpression();
        const Token   thenToken       = peek();
        if (!matchKeyword("then")) {
            report(ParseError::ExpectedToken, thenToken,
                   "Expected 'then' after the elseif condition.");
        }
        statement.branches.push_back({std::move(branchCondition), parseBlock()});
    }

    if (matchKeyword("else")) {
        statement.elseBody = parseBlock();
    }

    const Token endToken = peek();
    if (!matchKeyword("end")) {
        report(ParseError::ExpectedToken, endToken, "Expected 'end' to close the if statement.");
    }

    return makeStatement(start, std::move(statement));
}

StatementPtr Parser::parseForStatement(SourceLocation start)
{
    Token firstName = consumeIdentifier("a loop variable after 'for'");

    if (match(TokenKind::Assign)) {
        ExpressionPtr initial = parseExpression();
        consume(TokenKind::Comma, "',' after the initial numeric-for expression");
        ExpressionPtr limit = parseExpression();
        ExpressionPtr step;
        if (match(TokenKind::Comma)) {
            step = parseExpression();
        }

        const Token doToken = peek();
        if (!matchKeyword("do")) {
            report(ParseError::ExpectedToken, doToken,
                   "Expected 'do' after the numeric-for expressions.");
        }

        BlockPtr    body     = parseBlock();
        const Token endToken = peek();
        if (!matchKeyword("end")) {
            report(ParseError::ExpectedToken, endToken,
                   "Expected 'end' to close the numeric-for loop.");
        }

        return makeStatement(start,
                             NumericForStatement{firstName, std::move(initial), std::move(limit),
                                                 std::move(step), std::move(body)});
    }

    GenericForStatement statement{&astResource_->resource()};
    statement.variables.push_back(firstName);
    while (match(TokenKind::Comma)) {
        statement.variables.push_back(consumeIdentifier("a loop variable after ','"));
    }

    if (!matchKeyword("in")) {
        report(ParseError::ExpectedToken, peek(),
               "Expected '=' or 'in' after the for-loop variable list.");
    }

    statement.values    = parseExpressionList();
    const Token doToken = peek();
    if (!matchKeyword("do")) {
        report(ParseError::ExpectedToken, doToken,
               "Expected 'do' after the generic-for expression list.");
    }
    statement.body = parseBlock();

    const Token endToken = peek();
    if (!matchKeyword("end")) {
        report(ParseError::ExpectedToken, endToken,
               "Expected 'end' to close the generic-for loop.");
    }

    return makeStatement(start, std::move(statement));
}

StatementPtr Parser::parseLocalStatement(SourceLocation start)
{
    if (matchKeyword("function")) {
        Token name = consumeIdentifier("a function name after 'local function'");
        return makeStatement(start, LocalFunctionStatement{name, parseFunctionBody()});
    }

    VariableAttribute                prefixAttribute = VariableAttribute::None;
    const bool                       prefixAllowed   = isAtLeast(runtime::LuaVersion::Lua55);
    std::pmr::vector<VariableDeclaration> variables =
        parseVariableDeclarations(prefixAllowed, false, prefixAttribute);

    std::pmr::vector<ExpressionPtr> initializers{&astResource_->resource()};

    if (match(TokenKind::Assign)) {
        initializers = parseExpressionList();
    }

    return makeStatement(
        start,
        LocalDeclarationStatement{std::move(variables), std::move(initializers), prefixAttribute});
}

StatementPtr Parser::parseGlobalStatement(SourceLocation start)
{
    if (!isAtLeast(runtime::LuaVersion::Lua55)) {
        report(ParseError::UnsupportedFeature, previous(), "Global declarations require Lua 5.5.");
    }

    if (matchKeyword("function")) {
        Token name = consumeIdentifier("a function name after 'global function'");
        return makeStatement(start, GlobalFunctionStatement{name, parseFunctionBody()});
    }

    GlobalDeclarationStatement statement{&astResource_->resource()};
    statement.prefixAttribute = parseAttribute(true);

    if (match(TokenKind::Multiply)) {
        statement.declaresAll  = true;
        statement.allAttribute = statement.prefixAttribute;
        return makeStatement(start, std::move(statement));
    }

    VariableAttribute ignoredPrefix = statement.prefixAttribute;
    statement.variables             = parseVariableDeclarations(false, true, ignoredPrefix);
    if (match(TokenKind::Assign)) {
        statement.initializers = parseExpressionList();
    }

    return makeStatement(start, std::move(statement));
}

StatementPtr Parser::parseFunctionDeclaration(SourceLocation start)
{
    Token         firstName = consumeIdentifier("a function name after 'function'");
    ExpressionPtr target    = makeExpression(firstName.location, NameExpression{firstName});

    while (match(TokenKind::Dot)) {
        Token member = consumeIdentifier("a member name after '.'");
        target       = makeExpression(member.location, MemberExpression{std::move(target), member});
    }

    bool isMethod = false;
    if (match(TokenKind::Colon)) {
        isMethod     = true;
        Token member = consumeIdentifier("a method name after ':'");
        target       = makeExpression(member.location, MemberExpression{std::move(target), member});
    }

    return makeStatement(
        start, FunctionDeclarationStatement{std::move(target), isMethod, parseFunctionBody()});
}

StatementPtr Parser::parsePrefixStatement(SourceLocation start)
{
    std::pmr::vector<ExpressionPtr> targets;
    targets.push_back(parsePrefixExpression());

    while (match(TokenKind::Comma)) {
        targets.push_back(parsePrefixExpression());
    }

    if (match(TokenKind::Assign)) {
        for (const ExpressionPtr& target : targets) {
            if (!isAssignable(target)) {
                report(
                    ParseError::InvalidAssignmentTarget,
                    Token{TokenKind::Invalid, {}, target->location, LexError::None},
                    "The left side of an assignment must be a variable, indexed value, or member.");
            }
        }

        return makeStatement(start, AssignmentStatement{std::move(targets), parseExpressionList()});
    }

    if (targets.size() == 1 && isCallExpression(targets.front())) {
        return makeStatement(start, CallStatement{std::move(targets.front())});
    }

    report(ParseError::InvalidStatement, previous(),
           "An expression statement must be a function call or an assignment.");
    return makeStatement(start, InvalidStatement{});
}

StatementPtr Parser::parseReturnStatement(SourceLocation start)
{
    std::pmr::vector<ExpressionPtr> values{&astResource_->resource()};

    if (!isBlockTerminator() && !check(TokenKind::Semicolon)) {
        values = parseExpressionList();
    }

    return makeStatement(start, ReturnStatement{std::move(values)});
}

StatementPtr Parser::parseBreakStatement(SourceLocation start)
{
    return makeStatement(start, BreakStatement{});
}

StatementPtr Parser::parseGotoStatement(SourceLocation start)
{
    if (!isAtLeast(runtime::LuaVersion::Lua52)) {
        report(ParseError::UnsupportedFeature, previous(), "The goto statement requires Lua 5.2.");
    }

    return makeStatement(start, GotoStatement{consumeIdentifier("a label name after 'goto'")});
}

StatementPtr Parser::parseLabelStatement(SourceLocation start)
{
    if (!isAtLeast(runtime::LuaVersion::Lua52)) {
        report(ParseError::UnsupportedFeature, previous(), "Labels require Lua 5.2.");
    }

    Token       label   = consumeIdentifier("a label name after '::'");
    const Token closing = peek();
    if (!match(TokenKind::DoubleColon)) {
        report(ParseError::ExpectedToken, closing, "Expected closing '::' after the label name.");
    }

    return makeStatement(start, LabelStatement{label});
}

FunctionDefinition Parser::parseFunctionBody()
{
    FunctionDefinition function{&astResource_->resource()};
    consume(TokenKind::LeftParen, "'(' before function parameters");

    if (check(TokenKind::Identifier)) {
        function.parameters.push_back(advance());
        while (match(TokenKind::Comma)) {
            if (match(TokenKind::Vararg)) {
                function.isVararg = true;
                if (check(TokenKind::Identifier)) {
                    if (isAtLeast(runtime::LuaVersion::Lua55)) {
                        function.varargName = advance();
                    } else {
                        const Token name = advance();
                        report(ParseError::InvalidVararg, name,
                               "Named vararg parameters require Lua 5.5.");
                    }
                }
                break;
            }

            function.parameters.push_back(consumeIdentifier("a parameter name"));
        }
    } else if (match(TokenKind::Vararg)) {
        function.isVararg = true;
        if (check(TokenKind::Identifier)) {
            if (isAtLeast(runtime::LuaVersion::Lua55)) {
                function.varargName = advance();
            } else {
                const Token name = advance();
                report(ParseError::InvalidVararg, name, "Named vararg parameters require Lua 5.5.");
            }
        }
    }

    const Token closingParen = peek();
    if (!match(TokenKind::RightParen)) {
        report(ParseError::ExpectedToken, closingParen, "Expected ')' after function parameters.");
    }

    function.body        = parseBlock();
    const Token endToken = peek();
    if (!matchKeyword("end")) {
        report(ParseError::ExpectedToken, endToken, "Expected 'end' to close the function body.");
    }

    return function;
}

ExpressionPtr Parser::parseExpression(int minimumPrecedence)
{
    ExpressionPtr left;

    if (isUnaryOperator(peek())) {
        const Token   operation = advance();
        ExpressionPtr operand   = parseExpression(unaryPrecedence());
        left = makeExpression(operation.location, UnaryExpression{operation, std::move(operand)});
    } else {
        left = parseSimpleExpression();
    }

    while (true) {
        const int precedence = binaryPrecedence(peek());
        if (precedence < minimumPrecedence) {
            break;
        }

        const Token          operation       = advance();
        const SourceLocation expressionStart = left->location;
        const int            rightMinimum    = precedence + (isRightAssociative(operation) ? 0 : 1);
        ExpressionPtr        right           = parseExpression(rightMinimum);
        left = makeExpression(expressionStart,
                              BinaryExpression{operation, std::move(left), std::move(right)});
    }

    return left;
}

ExpressionPtr Parser::parseSimpleExpression()
{
    const Token token = peek();

    if (matchKeyword("nil")) {
        return makeExpression(token.location, NilLiteral{});
    }
    if (matchKeyword("true")) {
        return makeExpression(token.location, BooleanLiteral{true});
    }
    if (matchKeyword("false")) {
        return makeExpression(token.location, BooleanLiteral{false});
    }
    if (match(TokenKind::Number)) {
        return makeExpression(token.location, NumberLiteral{token});
    }
    if (match(TokenKind::String)) {
        return makeExpression(token.location, StringLiteral{token});
    }
    if (match(TokenKind::Vararg)) {
        if (!isAtLeast(runtime::LuaVersion::Lua51)) {
            report(ParseError::UnsupportedFeature, token,
                   "The vararg expression is not part of Lua 5.0 syntax.");
            return makeExpression(token.location, InvalidExpression{});
        }
        return makeExpression(token.location, VarargExpression{});
    }
    if (matchKeyword("function")) {
        return makeExpression(token.location, FunctionExpression{parseFunctionBody()});
    }
    if (check(TokenKind::Identifier) || check(TokenKind::LeftParen)) {
        return parsePrefixExpression();
    }
    if (check(TokenKind::LeftBrace)) {
        return parseTableConstructor();
    }

    if (check(TokenKind::Invalid)) {
        const Token invalid = advance();
        report(ParseError::UnexpectedToken, invalid,
               "The lexer produced an invalid token in an expression.", invalid.error);
    } else {
        report(ParseError::UnexpectedToken, token, "Expected an expression.", token.error);
    }

    return makeExpression(token.location, InvalidExpression{});
}

ExpressionPtr Parser::parsePrefixExpression()
{
    ExpressionPtr expression;
    const Token   start = peek();

    if (check(TokenKind::Identifier)) {
        const Token name = advance();
        expression       = makeExpression(name.location, NameExpression{name});
    } else if (match(TokenKind::LeftParen)) {
        ExpressionPtr inner   = parseExpression();
        const Token   closing = peek();
        if (!match(TokenKind::RightParen)) {
            report(ParseError::ExpectedToken, closing,
                   "Expected ')' after the parenthesized expression.");
        }
        expression = makeExpression(start.location, ParenthesizedExpression{std::move(inner)});
    } else {
        report(ParseError::UnexpectedToken, start, "Expected a name or parenthesized expression.",
               start.error);
        return makeExpression(start.location, InvalidExpression{});
    }

    while (true) {
        if (match(TokenKind::LeftBracket)) {
            ExpressionPtr index = parseExpression();
            consume(TokenKind::RightBracket, "']' after an index expression");
            expression = makeExpression(start.location,
                                        IndexExpression{std::move(expression), std::move(index)});
            continue;
        }

        if (match(TokenKind::Dot)) {
            Token member = consumeIdentifier("a member name after '.'");
            expression =
                makeExpression(start.location, MemberExpression{std::move(expression), member});
            continue;
        }

        if (match(TokenKind::Colon)) {
            Token                      method    = consumeIdentifier("a method name after ':'");
            std::pmr::vector<ExpressionPtr> arguments = parseArguments();
            expression =
                makeExpression(start.location,
                               CallExpression{std::move(expression), method, std::move(arguments)});
            continue;
        }

        if (check(TokenKind::LeftParen) || check(TokenKind::LeftBrace) ||
            check(TokenKind::String)) {
            std::pmr::vector<ExpressionPtr> arguments = parseArguments();
            expression =
                makeExpression(start.location, CallExpression{std::move(expression), std::nullopt,
                                                              std::move(arguments)});
            continue;
        }

        break;
    }

    return expression;
}

ExpressionPtr Parser::parseTableConstructor()
{
    const Token opening = consume(TokenKind::LeftBrace, "'{' to begin a table constructor");
    TableConstructorExpression table{&astResource_->resource()};

    while (!check(TokenKind::RightBrace) && !atEnd()) {
        TableField field;

        if (match(TokenKind::LeftBracket)) {
            field.kind = TableFieldKind::Keyed;
            field.key  = parseExpression();
            consume(TokenKind::RightBracket, "']' after a table field key");
            consume(TokenKind::Assign, "'=' after a table field key");
            field.value = parseExpression();
        } else if (check(TokenKind::Identifier) && peek(1).kind == TokenKind::Assign) {
            field.kind       = TableFieldKind::Named;
            const Token name = advance();
            advance();
            field.name  = name;
            field.value = parseExpression();
        } else {
            field.kind  = TableFieldKind::Array;
            field.value = parseExpression();
        }

        table.fields.push_back(std::move(field));

        if (!match(TokenKind::Comma) && !match(TokenKind::Semicolon)) {
            break;
        }
    }

    const Token closing = peek();
    if (!match(TokenKind::RightBrace)) {
        report(ParseError::ExpectedToken, closing, "Expected '}' to close the table constructor.");
    }

    return makeExpression(opening.location, std::move(table));
}

std::pmr::vector<ExpressionPtr> Parser::parseArguments()
{
    std::pmr::vector<ExpressionPtr> arguments{&astResource_->resource()};

    if (match(TokenKind::LeftParen)) {
        if (!check(TokenKind::RightParen)) {
            arguments.push_back(parseExpression());

            while (match(TokenKind::Comma)) {
                arguments.push_back(parseExpression());
            }
        }

        consume(TokenKind::RightParen, "')' after function arguments");
        return arguments;
    }

    if (check(TokenKind::LeftBrace)) {
        arguments.push_back(parseTableConstructor());
        return arguments;
    }

    if (check(TokenKind::String)) {
        const Token literal = advance();
        arguments.push_back(makeExpression(literal.location, StringLiteral{literal}));
        return arguments;
    }

    report(ParseError::ExpectedToken, peek(),
           "Expected a parenthesized argument list, table constructor, or string literal.");

    return arguments;
}

std::pmr::vector<ExpressionPtr> Parser::parseExpressionList()
{
    std::pmr::vector<ExpressionPtr> expressions;
    expressions.push_back(parseExpression());

    while (match(TokenKind::Comma)) {
        expressions.push_back(parseExpression());
    }

    return expressions;
}

std::pmr::vector<VariableDeclaration>
Parser::parseVariableDeclarations(bool allowPrefixAttribute, bool globalDeclaration,
                                  VariableAttribute& prefixAttribute)
{
    std::pmr::vector<VariableDeclaration> variables{&astResource_->resource()};

    if (allowPrefixAttribute) {
        prefixAttribute = parseAttribute(globalDeclaration);
    }

    do {
        Token name = consumeIdentifier("a variable name in the declaration");

        VariableAttribute attribute = VariableAttribute::None;

        if (isAtLeast(runtime::LuaVersion::Lua54)) {
            attribute = parseAttribute(globalDeclaration);
        }

        if (globalDeclaration && attribute == VariableAttribute::Close) {
            report(ParseError::InvalidAttribute, name,
                   "The 'close' attribute is only valid on local variables.");
            attribute = VariableAttribute::None;
        }

        variables.push_back({name, attribute});

    } while (match(TokenKind::Comma));

    return variables;
}

VariableAttribute Parser::parseAttribute(bool globalDeclaration)
{
    if (!match(TokenKind::Less)) {
        return VariableAttribute::None;
    }

    const Token name    = consumeIdentifier("an attribute name after '<'");
    const Token closing = peek();
    if (!match(TokenKind::Greater)) {
        report(ParseError::ExpectedToken, closing, "Expected '>' after the variable attribute.");
    }

    if (name.lexeme == "const") {
        return VariableAttribute::Const;
    }

    if (name.lexeme == "close" && !globalDeclaration) {
        return VariableAttribute::Close;
    }

    report(ParseError::InvalidAttribute, name,
           globalDeclaration ? "Only the 'const' attribute is valid for global declarations."
                             : "Unknown variable attribute; expected 'const' or 'close'.");
    return VariableAttribute::None;
}

int Parser::binaryPrecedence(const Token& token) const noexcept
{
    if (token.kind == TokenKind::Keyword) {
        if (token.lexeme == "or")
            return 1;
        if (token.lexeme == "and")
            return 2;
        return -1;
    }

    switch (token.kind) {
    case TokenKind::Equal:
    case TokenKind::NotEqual:
    case TokenKind::Less:
    case TokenKind::LessEqual:
    case TokenKind::Greater:
    case TokenKind::GreaterEqual:
        return 3;
    case TokenKind::BitwiseOr:
        return isAtLeast(runtime::LuaVersion::Lua53) ? 4 : -1;
    case TokenKind::BitwiseNot:
        return isAtLeast(runtime::LuaVersion::Lua53) ? 5 : -1;
    case TokenKind::BitwiseAnd:
        return isAtLeast(runtime::LuaVersion::Lua53) ? 6 : -1;
    case TokenKind::ShiftLeft:
    case TokenKind::ShiftRight:
        return isAtLeast(runtime::LuaVersion::Lua53) ? 7 : -1;
    case TokenKind::Concatenate:
        return isAtLeast(runtime::LuaVersion::Lua53) ? 8 : 4;
    case TokenKind::Plus:
    case TokenKind::Minus:
        return isAtLeast(runtime::LuaVersion::Lua53) ? 9 : 5;
    case TokenKind::Multiply:
    case TokenKind::Divide:
    case TokenKind::Modulo:
    case TokenKind::FloorDivide:
        if (token.kind == TokenKind::FloorDivide && !isAtLeast(runtime::LuaVersion::Lua53)) {
            return -1;
        }
        return isAtLeast(runtime::LuaVersion::Lua53) ? 10 : 6;
    case TokenKind::Power:
        return isAtLeast(runtime::LuaVersion::Lua53) ? 12 : 8;
    default:
        return -1;
    }
}

bool Parser::isRightAssociative(const Token& token) const noexcept
{
    return token.kind == TokenKind::Power || token.kind == TokenKind::Concatenate;
}

bool Parser::isUnaryOperator(const Token& token) const noexcept
{
    if (token.kind == TokenKind::Minus) {
        return true;
    }
    if (token.kind == TokenKind::Length) {
        return isAtLeast(runtime::LuaVersion::Lua51);
    }
    if (token.kind == TokenKind::BitwiseNot) {
        return isAtLeast(runtime::LuaVersion::Lua53);
    }
    return token.kind == TokenKind::Keyword && token.lexeme == "not";
}

int Parser::unaryPrecedence() const noexcept
{
    return isAtLeast(runtime::LuaVersion::Lua53) ? 11 : 7;
}

bool Parser::isAssignable(const ExpressionPtr& expression) const noexcept
{
    return holds<NameExpression>(expression) || holds<IndexExpression>(expression) ||
           holds<MemberExpression>(expression);
}

bool Parser::isCallExpression(const ExpressionPtr& expression) const noexcept
{
    return holds<CallExpression>(expression);
}

ExpressionPtr Parser::makeExpression(SourceLocation location, Expression::Node node)
{
    return makeAstNode<Expression>(*astResource_, location, std::move(node));
}

StatementPtr Parser::makeStatement(SourceLocation location, Statement::Node node)
{
    return makeAstNode<Statement>(*astResource_, location, std::move(node));
}
} // namespace lunara::compiler
