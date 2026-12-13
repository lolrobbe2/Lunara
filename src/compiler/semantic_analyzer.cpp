#include <compiler/semantic_analyzer.hpp>

#include <algorithm>
#include <cstdint>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace lunara::compiler
{
    namespace
    {
        constexpr std::size_t InvalidId = static_cast<std::size_t>(-1);

        std::string toString(std::string_view value)
        {
            return std::string(value.data(), value.size());
        }

    }

    struct SemanticAnalyzer::Implementation final
    {
        struct GlobalPolicy final
        {
            bool explicitDeclarationsStarted = false;
            bool declaresAll = true;
            VariableAttribute defaultAttribute = VariableAttribute::None;
            std::size_t implicitPolicyId = 0;
            std::unordered_map<std::string, std::size_t> declared;
        };

        struct Scope final
        {
            std::unordered_map<std::string, std::size_t> locals;
            std::vector<std::size_t> localSymbols;
            GlobalPolicy globals;
        };

        struct Label final
        {
            Token token;
            std::size_t blockId = InvalidId;
            std::vector<std::size_t> activeLocals;
        };

        struct Goto final
        {
            Token token;
            std::size_t blockId = InvalidId;
            std::vector<std::size_t> activeLocals;
        };

        struct FunctionFrame final
        {
            std::size_t nextBlockId = 0;
            std::unordered_map<std::size_t, std::size_t> parentBlocks;
            std::vector<std::size_t> blockStack;
            std::vector<Label> labels;
            std::vector<Goto> gotos;
            std::size_t loopDepth = 0;
            bool isVararg = false;
        };

        enum class Access
        {
            Read,
            Write
        };

        explicit Implementation(runtime::LuaVersion selectedVersion)
            : version(selectedVersion)
        {
        }

        runtime::LuaVersion version;
        SemanticResult result;
        std::vector<Scope> scopes;
        std::vector<FunctionFrame> functions;
        std::unordered_map<std::string, std::size_t> implicitGlobalSymbols;
        std::size_t nextImplicitPolicyId = 1;

        void reset()
        {
            result.chunk.reset();
            result.astStorage.reset();
            result.source.reset();

            result = {};

            scopes.clear();
            functions.clear();
            implicitGlobalSymbols.clear();

            nextImplicitPolicyId = 1;
        }

        void report(SemanticError error, SourceLocation location, std::string message)
        {
            result.diagnostics.push_back({ error, location, std::move(message) });
        }

        [[nodiscard]] bool atLeast(runtime::LuaVersion minimum) const noexcept
        {
            return runtime::isAtLeast(version, minimum);
        }

        GlobalPolicy initialGlobalPolicy() const
        {
            GlobalPolicy policy;
            // Before Lua 5.5, and in the implicit preamble of a 5.5 chunk,
            // unresolved names are treated as writable globals.
            policy.declaresAll = true;
            return policy;
        }

        void pushScope(bool inheritGlobalPolicy = true)
        {
            Scope scope;
            if (!scopes.empty() && inheritGlobalPolicy)
            {
                scope.globals = scopes.back().globals;
            }
            else
            {
                scope.globals = initialGlobalPolicy();
            }
            scopes.push_back(std::move(scope));
        }

        void popScope()
        {
            if (!scopes.empty())
            {
                scopes.pop_back();
            }
        }

        [[nodiscard]] std::vector<std::size_t> activeLocals() const
        {
            std::vector<std::size_t> active;
            for (const Scope& scope : scopes)
            {
                active.insert(active.end(), scope.localSymbols.begin(), scope.localSymbols.end());
            }
            return active;
        }

        [[nodiscard]] std::size_t addSymbol(
            SymbolKind kind,
            const Token& token,
            bool readOnly,
            bool toBeClosed,
            bool implicit)
        {
            const std::size_t id = result.symbols.size();
            result.symbols.push_back({ id, kind, token, readOnly, toBeClosed, implicit, std::nullopt });
            return id;
        }

        std::size_t declareLocal(
            const Token& token,
            SymbolKind kind = SymbolKind::Local,
            VariableAttribute attribute = VariableAttribute::None)
        {
            const bool readOnly = attribute == VariableAttribute::Const
                || attribute == VariableAttribute::Close;
            const bool toBeClosed = attribute == VariableAttribute::Close;
            const std::size_t id = addSymbol(kind, token, readOnly, toBeClosed, false);
            if (!scopes.empty())
            {
                scopes.back().locals[toString(token.lexeme)] = id;
                scopes.back().localSymbols.push_back(id);
            }
            return id;
        }

        [[nodiscard]] std::size_t findLocal(std::string_view name) const
        {
            const std::string key = toString(name);
            for (auto scope = scopes.rbegin(); scope != scopes.rend(); ++scope)
            {
                const auto found = scope->locals.find(key);
                if (found != scope->locals.end())
                {
                    return found->second;
                }
            }
            return InvalidId;
        }

        void declareGlobal(const Token& token, VariableAttribute attribute)
        {
            if (scopes.empty())
            {
                pushScope(false);
            }

            GlobalPolicy& policy = scopes.back().globals;
            const std::string name = toString(token.lexeme);
            const auto existing = policy.declared.find(name);
            if (existing != policy.declared.end())
            {
                return;
            }

            const std::size_t id = addSymbol(
                SymbolKind::Global,
                token,
                attribute == VariableAttribute::Const,
                false,
                false);
            if (atLeast(runtime::LuaVersion::Lua52))
            {
                const std::size_t environmentId = findLocal("_ENV");
                if (environmentId != InvalidId)
                {
                    result.symbols[id].environmentSymbolId = environmentId;
                }
            }
            policy.declared.emplace(name, id);
        }

        [[nodiscard]] std::size_t resolveGlobal(const Token& token)
        {
            if (scopes.empty())
            {
                pushScope(false);
            }

            const std::string name = toString(token.lexeme);
            GlobalPolicy& policy = scopes.back().globals;
            const auto declared = policy.declared.find(name);
            if (declared != policy.declared.end())
            {
                return declared->second;
            }

            if (atLeast(runtime::LuaVersion::Lua55) && !policy.declaresAll)
            {
                report(SemanticError::UndeclaredGlobal, token.location,
                    "Global name '" + name + "' has not been declared in this scope.");
                return InvalidId;
            }

            const VariableAttribute attribute = atLeast(runtime::LuaVersion::Lua55)
                ? policy.defaultAttribute
                : VariableAttribute::None;
            std::string cacheKey = std::to_string(policy.implicitPolicyId);
            cacheKey.push_back('\0');
            cacheKey.append(name);

            const auto cached = implicitGlobalSymbols.find(cacheKey);
            if (cached != implicitGlobalSymbols.end())
            {
                return cached->second;
            }

            const std::size_t id = addSymbol(
                SymbolKind::Global,
                token,
                attribute == VariableAttribute::Const,
                false,
                true);
            if (atLeast(runtime::LuaVersion::Lua52))
            {
                const std::size_t environmentId = findLocal("_ENV");
                if (environmentId != InvalidId)
                {
                    result.symbols[id].environmentSymbolId = environmentId;
                }
            }
            implicitGlobalSymbols.emplace(std::move(cacheKey), id);
            return id;
        }

        void resolveName(const Token& token, Access access)
        {
            std::size_t symbolId = findLocal(token.lexeme);
            if (symbolId == InvalidId)
            {
                symbolId = resolveGlobal(token);
            }

            if (symbolId == InvalidId)
            {
                return;
            }

            const SemanticSymbol& symbol = result.symbols[symbolId];
            const NameAccess publicAccess = access == Access::Write
                ? NameAccess::Write
                : NameAccess::Read;
            std::optional<std::size_t> environmentSymbolId;
            if (symbol.kind == SymbolKind::Global
                && atLeast(runtime::LuaVersion::Lua52))
            {
                const std::size_t environmentId = findLocal("_ENV");
                if (environmentId != InvalidId)
                {
                    environmentSymbolId = environmentId;
                }
            }
            result.nameResolutions.push_back({
                token,
                symbolId,
                publicAccess,
                environmentSymbolId
            });

            if (access == Access::Write && symbol.isReadOnly)
            {
                report(SemanticError::ReadOnlyAssignment, token.location,
                    "Cannot assign to read-only variable '" + toString(token.lexeme) + "'.");
            }
        }

        void validateAttribute(
            VariableAttribute attribute,
            SourceLocation location,
            bool isGlobal,
            bool isPrefix)
        {
            if (attribute == VariableAttribute::None)
            {
                return;
            }

            if (!atLeast(runtime::LuaVersion::Lua54))
            {
                report(SemanticError::InvalidAttribute, location,
                    "Variable attributes require Lua 5.4 or later.");
                return;
            }

            if (isPrefix && !atLeast(runtime::LuaVersion::Lua55))
            {
                report(SemanticError::InvalidAttribute, location,
                    "Prefixed variable attributes require Lua 5.5 or later.");
            }

            if (isGlobal && attribute == VariableAttribute::Close)
            {
                report(SemanticError::InvalidAttribute, location,
                    "The 'close' attribute can only be applied to local variables.");
            }
        }

        [[nodiscard]] VariableAttribute effectiveAttribute(
            VariableAttribute individual,
            VariableAttribute prefix) const noexcept
        {
            return individual != VariableAttribute::None ? individual : prefix;
        }

        void validateCloseCount(const std::pmr::vector<VariableDeclaration>& variables,
                                VariableAttribute prefixAttribute, SourceLocation location,
                                bool isGlobal)
        {
            std::size_t closeCount = 0;

            for (const VariableDeclaration& variable : variables) {
                const VariableAttribute attribute =
                    effectiveAttribute(variable.attribute, prefixAttribute);

                validateAttribute(attribute, variable.name.location, isGlobal, false);

                if (attribute == VariableAttribute::Close) {
                    ++closeCount;
                }
            }

            if (closeCount > 1) {
                report(SemanticError::MultipleCloseVariables, location,
                       "A declaration list can contain at most one '<close>' variable.");
            }
        }

        [[nodiscard]] bool isAncestorBlock(
            const FunctionFrame& frame,
            std::size_t ancestor,
            std::size_t descendant) const
        {
            std::size_t current = descendant;
            while (current != InvalidId)
            {
                if (current == ancestor)
                {
                    return true;
                }
                const auto parent = frame.parentBlocks.find(current);
                if (parent == frame.parentBlocks.end())
                {
                    break;
                }
                current = parent->second;
            }
            return false;
        }

        void resolveLabels(FunctionFrame& frame)
        {
            for (std::size_t left = 0; left < frame.labels.size(); ++left)
            {
                for (std::size_t right = left + 1; right < frame.labels.size(); ++right)
                {
                    const Label& first = frame.labels[left];
                    const Label& second = frame.labels[right];
                    if (first.token.lexeme != second.token.lexeme)
                    {
                        continue;
                    }

                    const bool firstContainsSecond =
                        isAncestorBlock(frame, first.blockId, second.blockId);
                    const bool secondContainsFirst =
                        isAncestorBlock(frame, second.blockId, first.blockId);
                    if (firstContainsSecond || secondContainsFirst)
                    {
                        const Label& duplicate = second.blockId == first.blockId
                            || firstContainsSecond
                                ? second
                                : first;
                        report(SemanticError::DuplicateLabel, duplicate.token.location,
                            "Label '" + toString(duplicate.token.lexeme)
                                + "' is already visible in an enclosing block.");
                    }
                }
            }

            for (const Goto& jump : frame.gotos)
            {
                const Label* target = nullptr;
                std::size_t targetDepth = InvalidId;
                std::size_t current = jump.blockId;
                std::size_t depth = 0;

                while (current != InvalidId)
                {
                    for (const Label& label : frame.labels)
                    {
                        if (label.blockId == current && label.token.lexeme == jump.token.lexeme)
                        {
                            if (target == nullptr || depth < targetDepth)
                            {
                                target = &label;
                                targetDepth = depth;
                            }
                        }
                    }

                    const auto parent = frame.parentBlocks.find(current);
                    if (parent == frame.parentBlocks.end())
                    {
                        break;
                    }
                    current = parent->second;
                    ++depth;
                }

                if (target == nullptr)
                {
                    report(SemanticError::UnknownLabel, jump.token.location,
                        "No visible label named '" + toString(jump.token.lexeme) + "' exists.");
                    continue;
                }

                for (const std::size_t targetLocal : target->activeLocals)
                {
                    if (std::find(jump.activeLocals.begin(), jump.activeLocals.end(), targetLocal)
                        == jump.activeLocals.end())
                    {
                        report(SemanticError::JumpIntoLocalScope, jump.token.location,
                            "Goto to label '" + toString(jump.token.lexeme)
                                + "' enters the scope of a local variable.");
                        break;
                    }
                }
            }
        }

        void analyzeBlock(const BlockPtr& block, const ExpressionPtr& trailingExpression = {})
        {
            if (!block)
            {
                return;
            }

            const std::size_t blockId = functions.back().nextBlockId++;
            const std::size_t parentId = functions.back().blockStack.empty()
                ? InvalidId
                : functions.back().blockStack.back();
            functions.back().parentBlocks.emplace(blockId, parentId);
            functions.back().blockStack.push_back(blockId);
            pushScope();

            for (const StatementPtr& statement : block->statements)
            {
                analyzeStatement(statement);
            }

            // Lua's repeat-until condition is inside the scope of the repeat body.
            if (trailingExpression)
            {
                analyzeExpression(trailingExpression);
            }

            popScope();
            functions.back().blockStack.pop_back();
        }

        void analyzeFunction(const FunctionDefinition& function, bool implicitSelf = false)
        {
            functions.emplace_back();
            functions.back().isVararg = function.isVararg;
            functions.back().loopDepth = 0;

            const GlobalPolicy inheritedPolicy = scopes.empty()
                ? initialGlobalPolicy()
                : scopes.back().globals;
            pushScope(false);
            scopes.back().globals = inheritedPolicy;

            if (implicitSelf)
            {
                Token selfToken{ TokenKind::Identifier, "self", function.body ? function.body->location : SourceLocation{}, LexError::None };
                declareLocal(selfToken, SymbolKind::Parameter);
            }

            for (const Token& parameter : function.parameters)
            {
                declareLocal(parameter, SymbolKind::Parameter);
            }

            if (function.isVararg && version == runtime::LuaVersion::Lua50)
            {
                // Lua 5.0 exposes extra arguments through an implicit local `arg` table.
                const SourceLocation location = function.body
                    ? function.body->location
                    : SourceLocation{};
                const Token argToken{
                    TokenKind::Identifier,
                    "arg",
                    location,
                    LexError::None
                };
                declareLocal(argToken, SymbolKind::VarargTable);
            }

            if (function.varargName)
            {
                if (!atLeast(runtime::LuaVersion::Lua55))
                {
                    report(SemanticError::UnsupportedFeature, function.varargName->location,
                        "Named vararg parameters require Lua 5.5.");
                }
                // Lua 5.5 named vararg tables are read-only local variables.
                declareLocal(*function.varargName, SymbolKind::VarargTable,
                    VariableAttribute::Const);
            }

            analyzeBlock(function.body);
            resolveLabels(functions.back());

            popScope();
            functions.pop_back();
        }

        void analyzeFunctionTarget(const ExpressionPtr& target)
        {
            if (!target)
            {
                return;
            }

            if (const auto* name = std::get_if<NameExpression>(&target->node))
            {
                resolveName(name->name, Access::Write);
                return;
            }

            // A member or indexed function target writes a table slot; only
            // the object and index expressions are variable reads.
            analyzeExpression(target);
        }

        void analyzeStatement(const StatementPtr& statement)
        {
            if (!statement)
            {
                return;
            }

            std::visit([this, &statement](const auto& node)
            {
                using T = std::decay_t<decltype(node)>;

                if constexpr (std::is_same_v<T, AssignmentStatement>)
                {
                    for (const ExpressionPtr& target : node.targets)
                    {
                        if (target)
                        {
                            if (const auto* name = std::get_if<NameExpression>(&target->node))
                            {
                                resolveName(name->name, Access::Write);
                            }
                            else
                            {
                                analyzeExpression(target);
                            }
                        }
                    }
                    for (const ExpressionPtr& value : node.values)
                    {
                        analyzeExpression(value);
                    }
                }
                else if constexpr (std::is_same_v<T, CallStatement>)
                {
                    analyzeExpression(node.call);
                }
                else if constexpr (std::is_same_v<T, DoStatement>)
                {
                    analyzeBlock(node.body);
                }
                else if constexpr (std::is_same_v<T, WhileStatement>)
                {
                    analyzeExpression(node.condition);
                    ++functions.back().loopDepth;
                    analyzeBlock(node.body);
                    --functions.back().loopDepth;
                }
                else if constexpr (std::is_same_v<T, RepeatStatement>)
                {
                    ++functions.back().loopDepth;
                    analyzeBlock(node.body, node.condition);
                    --functions.back().loopDepth;
                }
                else if constexpr (std::is_same_v<T, IfStatement>)
                {
                    for (const IfBranch& branch : node.branches)
                    {
                        analyzeExpression(branch.condition);
                        analyzeBlock(branch.body);
                    }
                    analyzeBlock(node.elseBody);
                }
                else if constexpr (std::is_same_v<T, NumericForStatement>)
                {
                    analyzeExpression(node.initial);
                    analyzeExpression(node.limit);
                    analyzeExpression(node.step);
                    pushScope();
                    const VariableAttribute loopAttribute = atLeast(runtime::LuaVersion::Lua55)
                        ? VariableAttribute::Const
                        : VariableAttribute::None;
                    declareLocal(node.variable, SymbolKind::LoopVariable, loopAttribute);
                    ++functions.back().loopDepth;
                    analyzeBlock(node.body);
                    --functions.back().loopDepth;
                    popScope();
                }
                else if constexpr (std::is_same_v<T, GenericForStatement>)
                {
                    for (const ExpressionPtr& value : node.values)
                    {
                        analyzeExpression(value);
                    }
                    pushScope();
                    for (std::size_t index = 0; index < node.variables.size(); ++index)
                    {
                        const VariableAttribute loopAttribute =
                            index == 0 && atLeast(runtime::LuaVersion::Lua55)
                                ? VariableAttribute::Const
                                : VariableAttribute::None;
                        declareLocal(node.variables[index], SymbolKind::LoopVariable, loopAttribute);
                    }
                    ++functions.back().loopDepth;
                    analyzeBlock(node.body);
                    --functions.back().loopDepth;
                    popScope();
                }
                else if constexpr (std::is_same_v<T, FunctionDeclarationStatement>)
                {
                    analyzeFunctionTarget(node.target);
                    analyzeFunction(node.function, node.isMethod);
                }
                else if constexpr (std::is_same_v<T, LocalFunctionStatement>)
                {
                    // Declare first so the function body can recursively refer to itself.
                    declareLocal(node.name);
                    analyzeFunction(node.function);
                }
                else if constexpr (std::is_same_v<T, GlobalFunctionStatement>)
                {
                    if (!atLeast(runtime::LuaVersion::Lua55))
                    {
                        report(SemanticError::UnsupportedFeature, node.name.location,
                            "Global function declarations require Lua 5.5.");
                    }
                    declareGlobal(node.name, VariableAttribute::None);
                    analyzeFunction(node.function);
                }
                else if constexpr (std::is_same_v<T, LocalDeclarationStatement>)
                {
                    validateAttribute(node.prefixAttribute, statement->location, false, true);
                    validateCloseCount(node.variables, node.prefixAttribute, statement->location, false);
                    for (const ExpressionPtr& initializer : node.initializers)
                    {
                        analyzeExpression(initializer);
                    }
                    for (const VariableDeclaration& variable : node.variables)
                    {
                        const VariableAttribute attribute = effectiveAttribute(
                            variable.attribute, node.prefixAttribute);
                        declareLocal(variable.name, SymbolKind::Local, attribute);
                    }
                }
                else if constexpr (std::is_same_v<T, GlobalDeclarationStatement>)
                {
                    if (!atLeast(runtime::LuaVersion::Lua55))
                    {
                        report(SemanticError::UnsupportedFeature, statement->location,
                            "Global declarations require Lua 5.5.");
                    }

                    validateAttribute(node.prefixAttribute, statement->location, true, true);
                    if (node.declaresAll)
                    {
                        GlobalPolicy& policy = scopes.back().globals;
                        policy.explicitDeclarationsStarted = true;
                        policy.declaresAll = true;
                        if (policy.defaultAttribute != node.allAttribute)
                        {
                            policy.implicitPolicyId = nextImplicitPolicyId++;
                        }
                        policy.defaultAttribute = node.allAttribute;
                        validateAttribute(node.allAttribute, statement->location, true, true);
                    }
                    else
                    {
                        for (const ExpressionPtr& initializer : node.initializers)
                        {
                            analyzeExpression(initializer);
                        }

                        GlobalPolicy& policy = scopes.back().globals;
                        if (!policy.explicitDeclarationsStarted)
                        {
                            policy.explicitDeclarationsStarted = true;
                            policy.declaresAll = false;
                        }

                        validateCloseCount(node.variables, node.prefixAttribute,
                            statement->location, true);
                        for (const VariableDeclaration& variable : node.variables)
                        {
                            const VariableAttribute attribute = effectiveAttribute(
                                variable.attribute, node.prefixAttribute);
                            declareGlobal(variable.name, attribute);
                        }
                    }
                }
                else if constexpr (std::is_same_v<T, ReturnStatement>)
                {
                    for (const ExpressionPtr& value : node.values)
                    {
                        analyzeExpression(value);
                    }
                }
                else if constexpr (std::is_same_v<T, BreakStatement>)
                {
                    if (functions.back().loopDepth == 0)
                    {
                        report(SemanticError::BreakOutsideLoop, statement->location,
                            "A break statement must be inside a loop.");
                    }
                }
                else if constexpr (std::is_same_v<T, GotoStatement>)
                {
                    if (!atLeast(runtime::LuaVersion::Lua52))
                    {
                        report(SemanticError::UnsupportedFeature, node.label.location,
                            "Goto statements require Lua 5.2 or later.");
                    }
                    if (!functions.back().blockStack.empty())
                    {
                        functions.back().gotos.push_back({
                            node.label,
                            functions.back().blockStack.back(),
                            activeLocals()
                        });
                    }
                }
                else if constexpr (std::is_same_v<T, LabelStatement>)
                {
                    if (!atLeast(runtime::LuaVersion::Lua52))
                    {
                        report(SemanticError::UnsupportedFeature, node.label.location,
                            "Labels require Lua 5.2 or later.");
                    }
                    if (!functions.back().blockStack.empty())
                    {
                        functions.back().labels.push_back({
                            node.label,
                            functions.back().blockStack.back(),
                            activeLocals()
                        });
                    }
                }
                else if constexpr (std::is_same_v<T, EmptyStatement>
                    || std::is_same_v<T, InvalidStatement>)
                {
                    // These nodes do not introduce names or affect control flow.
                }
            }, statement->node);
        }

        void analyzeExpression(const ExpressionPtr& expression, Access access = Access::Read)
        {
            if (!expression)
            {
                return;
            }

            std::visit([this, &expression, access](const auto& node)
            {
                using T = std::decay_t<decltype(node)>;

                if constexpr (std::is_same_v<T, NameExpression>)
                {
                    resolveName(node.name, access);
                }
                else if constexpr (std::is_same_v<T, UnaryExpression>)
                {
                    analyzeExpression(node.operand);
                }
                else if constexpr (std::is_same_v<T, BinaryExpression>)
                {
                    analyzeExpression(node.left);
                    analyzeExpression(node.right);
                }
                else if constexpr (std::is_same_v<T, ParenthesizedExpression>)
                {
                    analyzeExpression(node.expression, access);
                }
                else if constexpr (std::is_same_v<T, IndexExpression>)
                {
                    analyzeExpression(node.object);
                    analyzeExpression(node.index);
                }
                else if constexpr (std::is_same_v<T, MemberExpression>)
                {
                    analyzeExpression(node.object);
                }
                else if constexpr (std::is_same_v<T, CallExpression>)
                {
                    analyzeExpression(node.expression);
                    for (const ExpressionPtr& argument : node.arguments)
                    {
                        analyzeExpression(argument);
                    }
                }
                else if constexpr (std::is_same_v<T, TableConstructorExpression>)
                {
                    for (const TableField& field : node.fields)
                    {
                        if (field.kind == TableFieldKind::Keyed)
                        {
                            analyzeExpression(field.key);
                        }
                        analyzeExpression(field.value);
                    }
                }
                else if constexpr (std::is_same_v<T, FunctionExpression>)
                {
                    analyzeFunction(node.function);
                }
                else if constexpr (std::is_same_v<T, VarargExpression>)
                {
                    if (!atLeast(runtime::LuaVersion::Lua51))
                    {
                        report(SemanticError::UnsupportedFeature, expression->location,
                            "The '...' expression requires Lua 5.1 or later; Lua 5.0 uses the 'arg' table.");
                    }
                    else if (!functions.back().isVararg)
                    {
                        report(SemanticError::VarargOutsideFunction, expression->location,
                            "The '...' expression is only valid in a vararg function.");
                    }
                }
                else if constexpr (std::is_same_v<T, NilLiteral>
                    || std::is_same_v<T, BooleanLiteral>
                    || std::is_same_v<T, NumberLiteral>
                    || std::is_same_v<T, StringLiteral>
                    || std::is_same_v<T, InvalidExpression>)
                {
                    // Literals and parser recovery nodes do not reference names.
                }
            }, expression->node);
        }

        SemanticResult run(ParseResult&& parsed)
        {
            reset();

            // Transfer the arena and source before transferring the AST.
            result.source     = std::move(parsed.source);
            result.astStorage = std::move(parsed.astStorage);

            // Transfer exclusive AST ownership.
            result.chunk = std::move(parsed.chunk);

            // Transfer parser diagnostics.
            result.parseDiagnostics = std::move(parsed.diagnostics);

            if (!result.chunk) {
                return std::move(result);
            }

            functions.emplace_back();

            // A main chunk is vararg in Lua 5.1 and later.
            functions.back().isVararg = atLeast(runtime::LuaVersion::Lua51);

            // Lua 5.2+ compiles every chunk with an implicit external local `_ENV`.
            pushScope(false);

            if (atLeast(runtime::LuaVersion::Lua52)) {
                const Token environmentToken{TokenKind::Identifier, "_ENV", result.chunk->location,
                                             LexError::None};

                const std::size_t environmentId =
                    declareLocal(environmentToken, SymbolKind::Environment);

                result.symbols[environmentId].isImplicit = true;
            }

            analyzeBlock(result.chunk);
            resolveLabels(functions.back());

            popScope();

            functions.clear();
            scopes.clear();

            return std::move(result);
        }
    };

    SemanticAnalyzer::SemanticAnalyzer(runtime::LuaVersion version)
        : version_(version), implementation_(std::make_unique<Implementation>(version))
    {
    }

    SemanticAnalyzer::~SemanticAnalyzer() = default;

    SemanticResult SemanticAnalyzer::analyze(ParseResult&& parsed)
    {
        implementation_->version = version_;

        return implementation_->run(std::move(parsed));
    }
}
