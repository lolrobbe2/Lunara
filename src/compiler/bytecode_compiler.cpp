#include <compiler/bytecode_compiler.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>

#include <compiler/ast.hpp>
#include <compiler/bytecode_builder.hpp>
#include <compiler/string_decoder.hpp>

namespace lunara::compiler
{
    namespace
    {
        constexpr std::size_t InvalidId = std::numeric_limits<std::size_t>::max();

        [[nodiscard]] std::string owned(std::string_view value)
        {
            return std::string(value.data(), value.size());
        }

        struct Binding final
        {
            enum class Kind
            {
                Local,
                Upvalue
            };

            Kind kind = Kind::Local;
            RegisterIndex registerIndex = 0;
            UpvalueIndex upvalueIndex = 0;
            std::size_t scopeIndex = 0;
        };

        struct ScopeState final
        {
            std::size_t blockId = InvalidId;
            std::vector<RegisterIndex> capturedRegisters;
            std::vector<RegisterIndex> toBeClosedRegisters;
            std::vector<std::size_t> localSymbols;
        };

        struct ScopeExitInfo final
        {
            bool requiresClose = false;
            RegisterIndex firstRegister = 0;
        };

        struct LoopState final
        {
            std::size_t scopeDepth = 0;
            std::vector<std::size_t> breakJumps;
        };

        struct LabelState final
        {
            std::string name;
            std::vector<std::size_t> blockPath;
            std::size_t instructionIndex = 0;
            std::vector<std::size_t> activeSymbols;
            std::vector<RegisterIndex> activeToBeClosedRegisters;
        };

        struct PendingGoto final
        {
            std::string name;
            std::vector<std::size_t> blockPath;
            std::size_t instructionIndex = 0;
            SourceLocation location;
            std::vector<std::size_t> activeSymbols;
            std::vector<RegisterIndex> activeToBeClosedRegisters;
        };

        struct LValue final
        {
            enum class Kind
            {
                Local,
                Upvalue,
                Global,
                EnvironmentField,
                TableIndex,
                TableField
            };

            Kind kind = Kind::Local;
            std::size_t symbolId = InvalidId;
            RegisterIndex object = 0;
            RegisterIndex key = 0;
            ConstantIndex fieldName = 0;
            bool usesEnvironment = false;
            std::size_t environmentSymbolId = InvalidId;
            SourceLocation location;
        };

        class FunctionLowerer final
        {
        public:
            FunctionLowerer(
                runtime::LuaVersion version,
                const SemanticResult& semantic,
                std::vector<CompileDiagnostic>& diagnostics,
                FunctionLowerer* parent,
                std::string debugName)
                : version_(version),
                  semantic_(semantic),
                  diagnostics_(diagnostics),
                  parent_(parent),
                  builder_(version, std::move(debugName))
            {
                for (const NameResolution& resolution : semantic_.nameResolutions)
                {
                    resolutions_.emplace(resolution.token.location.offset, &resolution);
                }

                for (const SemanticSymbol& symbol : semantic_.symbols)
                {
                    declarations_.emplace(symbol.declaration.location.offset, symbol.id);
                }
            }

            [[nodiscard]] FunctionPrototype lowerChunk(const BlockPtr& chunk)
            {
                pushScope();

                // The VM entry convention supplies the initial _ENV as register 0
                // for Lua 5.2+. Nested functions capture this same semantic binding.
                if (runtime::isAtLeast(version_, runtime::LuaVersion::Lua52))
                {
                    for (const SemanticSymbol& symbol : semantic_.symbols)
                    {
                        if (symbol.kind == SymbolKind::Environment && symbol.isImplicit)
                        {
                            Binding binding;
                            binding.kind = Binding::Kind::Local;
                            binding.registerIndex = reserveRegister();
                            binding.scopeIndex = 0;
                            bindings_[symbol.id] = binding;
                            recordLocalSymbol(symbol.id);
                            break;
                        }
                    }
                }

                compileBlock(chunk, {});
                emitCloseUpvalues(0);
                emitImplicitReturn({});
                resolveGotos();
                popScope(false);
                return std::move(builder_).finish();
            }

            [[nodiscard]] FunctionPrototype lowerFunction(
                const FunctionDefinition& function,
                bool implicitSelf,
                SourceLocation location)
            {
                pushScope();

                std::uint32_t parameterCount = 0;
                if (implicitSelf)
                {
                    const std::size_t selfId = findSyntheticParameter("self", function.body);
                    if (selfId != InvalidId)
                    {
                        bindParameter(selfId, parameterCount++);
                    }
                }

                for (const Token& parameter : function.parameters)
                {
                    const std::size_t symbolId = findDeclaredSymbol(parameter);
                    if (symbolId == InvalidId)
                    {
                        report(CompileError::UnresolvedName, parameter.location,
                            "The semantic analyzer did not provide a symbol for parameter '"
                                + owned(parameter.lexeme) + "'.");
                        continue;
                    }
                    bindParameter(symbolId, parameterCount++);
                }

                builder_.setParameterCount(parameterCount);
                builder_.setVararg(function.isVararg);

                if (function.varargName)
                {
                    const std::size_t symbolId = findDeclaredSymbol(*function.varargName);
                    if (symbolId == InvalidId)
                    {
                        report(CompileError::UnresolvedName, function.varargName->location,
                            "The semantic analyzer did not provide a symbol for the named vararg table.");
                    }
                    else if (runtime::isAtLeast(version_, runtime::LuaVersion::Lua55))
                    {
                        initializeVarargTable(symbolId, function.varargName->location);
                    }
                }
                else if (function.isVararg && version_ == runtime::LuaVersion::Lua50)
                {
                    const std::size_t symbolId = findImplicitVarargTable(function.body);
                    if (symbolId == InvalidId)
                    {
                        report(CompileError::UnresolvedName,
                            function.body ? function.body->location : location,
                            "The semantic analyzer did not provide Lua 5.0's implicit vararg 'arg' symbol.");
                    }
                    else
                    {
                        initializeVarargTable(symbolId,
                            function.body ? function.body->location : location);
                    }
                }

                compileBlock(function.body, {});
                emitCloseUpvalues(0);
                emitImplicitReturn(location);
                resolveGotos();
                popScope(false);
                return std::move(builder_).finish();
            }

        private:
            runtime::LuaVersion version_;
            const SemanticResult& semantic_;
            std::vector<CompileDiagnostic>& diagnostics_;
            FunctionLowerer* parent_ = nullptr;
            BytecodeBuilder builder_;
            std::unordered_map<std::size_t, const NameResolution*> resolutions_;
            std::unordered_map<std::size_t, std::size_t> declarations_;
            std::unordered_map<std::size_t, Binding> bindings_;
            std::unordered_set<std::size_t> capturedSymbols_;
            std::vector<ScopeState> scopes_;
            std::vector<std::size_t> blockPath_;
            std::vector<LoopState> loops_;
            std::vector<LabelState> labels_;
            std::vector<PendingGoto> gotos_;
            std::unordered_map<std::size_t, ScopeExitInfo> scopeExitRequirements_;
            std::size_t nextBlockId_ = 1;
            std::uint32_t parameterRegisterCount_ = 0;

            void report(CompileError error, SourceLocation location, std::string message)
            {
                diagnostics_.push_back({ error, location, std::move(message) });
            }

            void pushScope(std::size_t blockId = InvalidId)
            {
                ScopeState scope;
                scope.blockId = blockId;
                scopes_.push_back(std::move(scope));
            }

            void recordLocalSymbol(std::size_t symbolId)
            {
                if (symbolId != InvalidId && !scopes_.empty())
                {
                    scopes_.back().localSymbols.push_back(symbolId);
                }
            }

            [[nodiscard]] std::vector<std::size_t> activeSymbols() const
            {
                std::vector<std::size_t> symbols;
                for (const ScopeState& scope : scopes_)
                {
                    symbols.insert(symbols.end(), scope.localSymbols.begin(), scope.localSymbols.end());
                }
                return symbols;
            }

            [[nodiscard]] std::vector<RegisterIndex> activeToBeClosedRegisters() const
            {
                std::vector<RegisterIndex> registers;
                for (const ScopeState& scope : scopes_)
                {
                    registers.insert(registers.end(), scope.toBeClosedRegisters.begin(),
                        scope.toBeClosedRegisters.end());
                }
                return registers;
            }

            void popScope(bool emitClose = true)
            {
                if (scopes_.empty())
                {
                    return;
                }
                ScopeState& scope = scopes_.back();
                if (scope.blockId != InvalidId)
                {
                    const ScopeExitInfo exitInfo = scopeExitInfo(scope);
                    scopeExitRequirements_[scope.blockId] = exitInfo;
                }
                if (emitClose)
                {
                    emitCloseForScope(scopes_.size() - 1);
                }
                scopes_.pop_back();
            }

            [[nodiscard]] RegisterIndex reserveRegister(SourceLocation location = {})
            {
                const std::optional<RegisterIndex> result = builder_.allocateRegisters();
                if (!result)
                {
                    report(CompileError::RegisterLimitExceeded, location,
                        "The function exceeded the configured virtual-register limit.");
                    return 0;
                }
                return *result;
            }

            [[nodiscard]] std::optional<RegisterIndex> reserveRegisters(
                RegisterIndex count,
                SourceLocation location = {})
            {
                const std::optional<RegisterIndex> result = builder_.allocateRegisters(count);
                if (!result)
                {
                    report(CompileError::RegisterLimitExceeded, location,
                        "Unable to allocate a contiguous virtual-register range.");
                }
                return result;
            }

            [[nodiscard]] std::optional<ConstantIndex> constant(Constant value, SourceLocation location)
            {
                const std::optional<ConstantIndex> result = builder_.addConstant(std::move(value));
                if (!result)
                {
                    report(CompileError::ConstantPoolExhausted, location,
                        "The function constant pool exhausted its index space.");
                }
                return result;
            }

            void emit(Opcode opcode, Operand a = {}, Operand b = {}, Operand c = {}, SourceLocation location = {})
            {
                Instruction instruction;
                instruction.opcode = opcode;
                instruction.a = std::move(a);
                instruction.b = std::move(b);
                instruction.c = std::move(c);
                instruction.location = location;
                (void)builder_.emit(std::move(instruction));
            }

            [[nodiscard]] std::size_t emitJump(
                Opcode opcode,
                SourceLocation location,
                std::optional<RegisterIndex> condition = std::nullopt)
            {
                const std::optional<std::size_t> index = builder_.emitJump(opcode, location, condition);
                if (!index)
                {
                    report(CompileError::InvalidControlFlow, location,
                        "Failed to emit a bytecode jump instruction.");
                    return builder_.instructionCount();
                }
                return *index;
            }

            void patchJump(std::size_t jump, std::size_t target, SourceLocation location)
            {
                if (!builder_.patchJump(jump, target))
                {
                    report(CompileError::InvalidControlFlow, location,
                        "Failed to patch a bytecode jump target.");
                }
            }

            [[nodiscard]] std::size_t findDeclaredSymbol(const Token& token) const
            {
                const auto found = declarations_.find(token.location.offset);
                if (found == declarations_.end() || found->second >= semantic_.symbols.size())
                {
                    return InvalidId;
                }
                const SemanticSymbol& symbol = semantic_.symbols[found->second];
                return symbol.declaration.lexeme == token.lexeme ? symbol.id : InvalidId;
            }

            [[nodiscard]] std::size_t findSyntheticParameter(
                std::string_view name,
                const BlockPtr& body) const
            {
                if (!body)
                {
                    return InvalidId;
                }
                for (const SemanticSymbol& symbol : semantic_.symbols)
                {
                    if (symbol.kind == SymbolKind::Parameter
                        && symbol.declaration.lexeme == name
                        && symbol.declaration.location.offset == body->location.offset)
                    {
                        return symbol.id;
                    }
                }
                return InvalidId;
            }

            [[nodiscard]] std::size_t findImplicitVarargTable(const BlockPtr& body) const
            {
                if (!body)
                {
                    return InvalidId;
                }
                for (const SemanticSymbol& symbol : semantic_.symbols)
                {
                    if (symbol.kind == SymbolKind::VarargTable
                        && symbol.declaration.lexeme == "arg"
                        && symbol.declaration.location.offset == body->location.offset)
                    {
                        return symbol.id;
                    }
                }
                return InvalidId;
            }

            void initializeVarargTable(
                std::size_t symbolId,
                SourceLocation location)
            {
                const RegisterIndex table = reserveRegister(location);
                Binding binding;
                binding.kind = Binding::Kind::Local;
                binding.registerIndex = table;
                binding.scopeIndex = scopes_.empty() ? 0 : scopes_.size() - 1;
                bindings_[symbolId] = binding;
                recordLocalSymbol(symbolId);

                // A named vararg table contains every extra argument at integer
                // keys 1..n and always records the number of extras in field `n`.
                emit(Opcode::NewTable, Operand::reg(table),
                    Operand::immediate(0), Operand::immediate(1), location);

                const RegisterIndex firstVararg = reserveRegister(location);
                emit(Opcode::Vararg, Operand::reg(firstVararg), Operand::immediate(-1), {}, location);
                emit(Opcode::SetList, Operand::reg(table), Operand::immediate(1),
                    Operand::reg(firstVararg), location);

                const RegisterIndex count = reserveRegister(location);
                emit(Opcode::VarargCount, Operand::reg(count), {}, {}, location);
                const std::optional<ConstantIndex> countField = constant(
                    StringConstant{ "n" }, location);
                if (countField)
                {
                    emit(Opcode::SetField, Operand::reg(table),
                        Operand::constant(*countField), Operand::reg(count), location);
                }

            }

            void bindParameter(std::size_t symbolId, RegisterIndex registerIndex)
            {
                // Function parameters occupy the first contiguous register slots.
                while (parameterRegisterCount_ <= registerIndex)
                {
                    const std::optional<RegisterIndex> allocated = builder_.allocateRegisters();
                    if (!allocated || *allocated != parameterRegisterCount_)
                    {
                        report(CompileError::RegisterLimitExceeded, {},
                            "Unable to reserve the function parameter register window.");
                        return;
                    }
                    ++parameterRegisterCount_;
                }

                Binding binding;
                binding.kind = Binding::Kind::Local;
                binding.registerIndex = registerIndex;
                binding.scopeIndex = 0;
                bindings_[symbolId] = binding;
                recordLocalSymbol(symbolId);
            }

            [[nodiscard]] Binding* findBinding(std::size_t symbolId)
            {
                const auto found = bindings_.find(symbolId);
                return found == bindings_.end() ? nullptr : &found->second;
            }

            [[nodiscard]] std::optional<Binding> resolveForChild(std::size_t symbolId)
            {
                if (Binding* local = findBinding(symbolId))
                {
                    if (local->kind == Binding::Kind::Local)
                    {
                        if (local->scopeIndex < scopes_.size())
                        {
                            scopes_[local->scopeIndex].capturedRegisters.push_back(local->registerIndex);
                        }
                        capturedSymbols_.insert(symbolId);
                        return *local;
                    }
                    return *local;
                }

                if (parent_ == nullptr)
                {
                    return std::nullopt;
                }

                const std::optional<Binding> parentBinding = parent_->resolveForChild(symbolId);
                if (!parentBinding)
                {
                    return std::nullopt;
                }

                UpvalueDescriptor descriptor;
                descriptor.isLocal = parentBinding->kind == Binding::Kind::Local;
                descriptor.index = descriptor.isLocal
                    ? parentBinding->registerIndex
                    : parentBinding->upvalueIndex;
                if (symbolId < semantic_.symbols.size())
                {
                    descriptor.name = owned(semantic_.symbols[symbolId].declaration.lexeme);
                }

                const std::optional<UpvalueIndex> upvalue = builder_.addUpvalue(std::move(descriptor));
                if (!upvalue)
                {
                    report(CompileError::NestedFunctionLimitExceeded, {},
                        "The function exceeded the supported upvalue index range.");
                    return std::nullopt;
                }

                Binding result;
                result.kind = Binding::Kind::Upvalue;
                result.upvalueIndex = *upvalue;
                bindings_[symbolId] = result;
                return result;
            }

            [[nodiscard]] std::optional<Binding> resolveBinding(std::size_t symbolId)
            {
                if (Binding* binding = findBinding(symbolId))
                {
                    return *binding;
                }
                if (parent_ == nullptr)
                {
                    return std::nullopt;
                }

                const std::optional<Binding> parentBinding = parent_->resolveForChild(symbolId);
                if (!parentBinding)
                {
                    return std::nullopt;
                }

                UpvalueDescriptor descriptor;
                descriptor.isLocal = parentBinding->kind == Binding::Kind::Local;
                descriptor.index = descriptor.isLocal
                    ? parentBinding->registerIndex
                    : parentBinding->upvalueIndex;
                if (symbolId < semantic_.symbols.size())
                {
                    descriptor.name = owned(semantic_.symbols[symbolId].declaration.lexeme);
                }

                const std::optional<UpvalueIndex> upvalue = builder_.addUpvalue(std::move(descriptor));
                if (!upvalue)
                {
                    report(CompileError::NestedFunctionLimitExceeded, {},
                        "The function exceeded the supported upvalue index range.");
                    return std::nullopt;
                }

                Binding binding;
                binding.kind = Binding::Kind::Upvalue;
                binding.upvalueIndex = *upvalue;
                bindings_[symbolId] = binding;
                return binding;
            }

            [[nodiscard]] const NameResolution* resolutionFor(const Token& token) const
            {
                const auto found = resolutions_.find(token.location.offset);
                if (found == resolutions_.end() || found->second->token.lexeme != token.lexeme)
                {
                    return nullptr;
                }
                return found->second;
            }

            [[nodiscard]] RegisterIndex loadBinding(std::size_t symbolId, SourceLocation location)
            {
                const std::optional<Binding> binding = resolveBinding(symbolId);
                const RegisterIndex destination = reserveRegister(location);
                if (!binding)
                {
                    report(CompileError::UnresolvedName, location,
                        "A resolved semantic symbol has no bytecode binding.");
                    emit(Opcode::LoadNil, Operand::reg(destination), Operand::immediate(1), {}, location);
                    return destination;
                }

                if (binding->kind == Binding::Kind::Local)
                {
                    emit(Opcode::Move, Operand::reg(destination),
                        Operand::reg(binding->registerIndex), {}, location);
                }
                else
                {
                    emit(Opcode::GetUpvalue, Operand::reg(destination),
                        Operand::upvalue(binding->upvalueIndex), {}, location);
                }
                return destination;
            }

            void storeBinding(std::size_t symbolId, RegisterIndex source, SourceLocation location)
            {
                const std::optional<Binding> binding = resolveBinding(symbolId);
                if (!binding)
                {
                    report(CompileError::UnresolvedName, location,
                        "A resolved semantic symbol has no bytecode binding.");
                    return;
                }

                if (binding->kind == Binding::Kind::Local)
                {
                    emit(Opcode::Move, Operand::reg(binding->registerIndex),
                        Operand::reg(source), {}, location);
                }
                else
                {
                    emit(Opcode::SetUpvalue, Operand::upvalue(binding->upvalueIndex),
                        Operand::reg(source), {}, location);
                }
            }

            void storeGlobalSymbol(const Token& name, std::size_t symbolId,
                RegisterIndex source, SourceLocation location)
            {
                const std::optional<ConstantIndex> nameConstant = constant(
                    StringConstant{ owned(name.lexeme) }, location);
                if (!nameConstant)
                {
                    return;
                }

                if (!isAtLeast(version_, runtime::LuaVersion::Lua52))
                {
                    emit(Opcode::SetGlobal, Operand::constant(*nameConstant),
                        Operand::reg(source), {}, location);
                    return;
                }

                if (symbolId >= semantic_.symbols.size()
                    || !semantic_.symbols[symbolId].environmentSymbolId)
                {
                    report(CompileError::UnresolvedName, location,
                        "The declared global has no resolved lexical _ENV binding.");
                    return;
                }

                const RegisterIndex environment = loadBinding(
                    *semantic_.symbols[symbolId].environmentSymbolId, location);
                emit(Opcode::SetField, Operand::reg(environment),
                    Operand::constant(*nameConstant), Operand::reg(source), location);
            }

            [[nodiscard]] RegisterIndex loadName(const Token& token)
            {
                const NameResolution* resolution = resolutionFor(token);
                if (resolution == nullptr || resolution->symbolId >= semantic_.symbols.size())
                {
                    report(CompileError::UnresolvedName, token.location,
                        "No semantic name resolution exists for '" + owned(token.lexeme) + "'.");
                    const RegisterIndex missing = reserveRegister(token.location);
                    emit(Opcode::LoadNil, Operand::reg(missing), Operand::immediate(1), {}, token.location);
                    return missing;
                }

                const SemanticSymbol& symbol = semantic_.symbols[resolution->symbolId];
                if (symbol.kind != SymbolKind::Global)
                {
                    return loadBinding(resolution->symbolId, token.location);
                }

                const RegisterIndex destination = reserveRegister(token.location);
                const std::optional<ConstantIndex> name = constant(
                    StringConstant{ owned(token.lexeme) }, token.location);
                if (!name)
                {
                    return destination;
                }

                if (!runtime::isAtLeast(version_, runtime::LuaVersion::Lua52))
                {
                    emit(Opcode::GetGlobal, Operand::reg(destination), Operand::constant(*name), {}, token.location);
                    return destination;
                }

                if (!resolution->environmentSymbolId)
                {
                    report(CompileError::UnresolvedName, token.location,
                        "A global reference has no resolved _ENV binding.");
                    emit(Opcode::LoadNil, Operand::reg(destination), Operand::immediate(1), {}, token.location);
                    return destination;
                }

                const RegisterIndex environment = loadBinding(*resolution->environmentSymbolId, token.location);
                emit(Opcode::GetField, Operand::reg(destination), Operand::reg(environment),
                    Operand::constant(*name), token.location);
                return destination;
            }

            [[nodiscard]] LValue prepareNameTarget(const Token& token)
            {
                LValue target;
                target.location = token.location;
                const NameResolution* resolution = resolutionFor(token);
                if (resolution == nullptr || resolution->symbolId >= semantic_.symbols.size())
                {
                    report(CompileError::UnresolvedName, token.location,
                        "No semantic name resolution exists for assignment target '"
                            + owned(token.lexeme) + "'.");
                    return target;
                }

                target.symbolId = resolution->symbolId;
                const SemanticSymbol& symbol = semantic_.symbols[target.symbolId];
                if (symbol.kind == SymbolKind::Global)
                {
                    if (runtime::isAtLeast(version_, runtime::LuaVersion::Lua52)
                        && resolution->environmentSymbolId)
                    {
                        target.kind = LValue::Kind::EnvironmentField;
                        target.usesEnvironment = true;
                        target.environmentSymbolId = *resolution->environmentSymbolId;
                        target.fieldName = constant(StringConstant{ owned(token.lexeme) }, token.location).value_or(0);
                    }
                    else
                    {
                        target.kind = LValue::Kind::Global;
                        target.fieldName = constant(StringConstant{ owned(token.lexeme) }, token.location).value_or(0);
                    }
                }
                else
                {
                    const std::optional<Binding> binding = resolveBinding(target.symbolId);
                    if (!binding)
                    {
                        report(CompileError::UnresolvedName, token.location,
                            "Assignment target has no bytecode binding.");
                    }
                    else
                    {
                        target.kind = binding->kind == Binding::Kind::Local
                            ? LValue::Kind::Local : LValue::Kind::Upvalue;
                    }
                }
                return target;
            }

            [[nodiscard]] LValue prepareLValue(const ExpressionPtr& expression)
            {
                if (!expression)
                {
                    report(CompileError::InvalidAst, {}, "An assignment target is null.");
                    return {};
                }

                if (const auto* name = std::get_if<NameExpression>(&expression->node))
                {
                    return prepareNameTarget(name->name);
                }
                if (const auto* member = std::get_if<MemberExpression>(&expression->node))
                {
                    LValue target;
                    target.kind = LValue::Kind::TableField;
                    target.location = expression->location;
                    target.object = compileExpression(member->object);
                    target.fieldName = constant(StringConstant{ owned(member->member.lexeme) },
                        member->member.location).value_or(0);
                    return target;
                }
                if (const auto* index = std::get_if<IndexExpression>(&expression->node))
                {
                    LValue target;
                    target.kind = LValue::Kind::TableIndex;
                    target.location = expression->location;
                    target.object = compileExpression(index->object);
                    target.key = compileExpression(index->index);
                    return target;
                }
                report(CompileError::InvalidAst, expression->location,
                    "The AST contains an unsupported assignment target.");
                return {};
            }

            void storeLValue(const LValue& target, RegisterIndex source)
            {
                switch (target.kind)
                {
                case LValue::Kind::Local:
                case LValue::Kind::Upvalue:
                    storeBinding(target.symbolId, source, target.location);
                    break;
                case LValue::Kind::Global:
                    emit(Opcode::SetGlobal, Operand::constant(target.fieldName),
                        Operand::reg(source), {}, target.location);
                    break;
                case LValue::Kind::EnvironmentField:
                {
                    const RegisterIndex environment = loadBinding(target.environmentSymbolId, target.location);
                    emit(Opcode::SetField, Operand::reg(environment),
                        Operand::constant(target.fieldName), Operand::reg(source), target.location);
                    break;
                }
                case LValue::Kind::TableIndex:
                    emit(Opcode::SetTable, Operand::reg(target.object),
                        Operand::reg(target.key), Operand::reg(source), target.location);
                    break;
                case LValue::Kind::TableField:
                    emit(Opcode::SetField, Operand::reg(target.object),
                        Operand::constant(target.fieldName), Operand::reg(source), target.location);
                    break;
                }
            }

            [[nodiscard]] RegisterIndex compileExpression(const ExpressionPtr& expression)
            {
                return compileExpression(expression, 1);
            }

            [[nodiscard]] RegisterIndex compileExpression(
                const ExpressionPtr& expression,
                std::int64_t requestedResults)
            {
                if (!expression)
                {
                    report(CompileError::InvalidAst, {}, "A required expression node is null.");
                    const RegisterIndex destination = reserveRegister();
                    emit(Opcode::LoadNil, Operand::reg(destination), Operand::immediate(1));
                    return destination;
                }

                return std::visit([this, &expression, requestedResults](const auto& node) -> RegisterIndex
                {
                    using T = std::decay_t<decltype(node)>;

                    if constexpr (std::is_same_v<T, NilLiteral>)
                    {
                        const RegisterIndex destination = reserveRegister(expression->location);
                        emit(Opcode::LoadNil, Operand::reg(destination), Operand::immediate(1), {}, expression->location);
                        return destination;
                    }
                    else if constexpr (std::is_same_v<T, BooleanLiteral>)
                    {
                        const RegisterIndex destination = reserveRegister(expression->location);
                        emit(Opcode::LoadBoolean, Operand::reg(destination),
                            Operand::immediate(node.value ? 1 : 0), {}, expression->location);
                        return destination;
                    }
                    else if constexpr (std::is_same_v<T, NumberLiteral>)
                    {
                        const RegisterIndex destination = reserveRegister(expression->location);
                        const std::optional<ConstantIndex> index = constant(
                            NumberConstant{ owned(node.token.lexeme) }, node.token.location);
                        if (index)
                        {
                            emit(Opcode::LoadConstant, Operand::reg(destination),
                                Operand::constant(*index), {}, expression->location);
                        }
                        return destination;
                    }
                    else if constexpr (std::is_same_v<T, StringLiteral>)
                    {
                        const RegisterIndex destination = reserveRegister(expression->location);
                        const StringDecodeResult decoded = StringDecoder::decode(node.token, version_);
                        if (!decoded)
                        {
                            report(CompileError::InvalidStringLiteral, node.token.location,
                                "Failed to decode string literal at byte offset "
                                    + std::to_string(decoded.errorOffset) + ".");
                            emit(Opcode::LoadNil, Operand::reg(destination), Operand::immediate(1), {}, expression->location);
                            return destination;
                        }
                        const std::optional<ConstantIndex> index = constant(
                            StringConstant{ decoded.value }, node.token.location);
                        if (index)
                        {
                            emit(Opcode::LoadConstant, Operand::reg(destination),
                                Operand::constant(*index), {}, expression->location);
                        }
                        return destination;
                    }
                    else if constexpr (std::is_same_v<T, NameExpression>)
                    {
                        return loadName(node.name);
                    }
                    else if constexpr (std::is_same_v<T, ParenthesizedExpression>)
                    {
                        // Parentheses force a single result in Lua expression lists.
                        return compileExpression(node.expression);
                    }
                    else if constexpr (std::is_same_v<T, UnaryExpression>)
                    {
                        const RegisterIndex operand = compileExpression(node.operand);
                        const RegisterIndex destination = reserveRegister(expression->location);
                        Opcode opcode = Opcode::Nop;
                        if (node.operation.lexeme == "-") opcode = Opcode::Negate;
                        else if (node.operation.lexeme == "not") opcode = Opcode::LogicalNot;
                        else if (node.operation.lexeme == "#") opcode = Opcode::Length;
                        else if (node.operation.lexeme == "~") opcode = Opcode::BitwiseNot;
                        else
                        {
                            report(CompileError::UnsupportedNode, node.operation.location,
                                "Unsupported unary operator '" + owned(node.operation.lexeme) + "'.");
                        }
                        emit(opcode, Operand::reg(destination), Operand::reg(operand), {}, expression->location);
                        return destination;
                    }
                    else if constexpr (std::is_same_v<T, BinaryExpression>)
                    {
                        return compileBinary(node, expression->location);
                    }
                    else if constexpr (std::is_same_v<T, IndexExpression>)
                    {
                        const RegisterIndex object = compileExpression(node.object);
                        const RegisterIndex key = compileExpression(node.index);
                        const RegisterIndex destination = reserveRegister(expression->location);
                        emit(Opcode::GetTable, Operand::reg(destination),
                            Operand::reg(object), Operand::reg(key), expression->location);
                        return destination;
                    }
                    else if constexpr (std::is_same_v<T, MemberExpression>)
                    {
                        const RegisterIndex object = compileExpression(node.object);
                        const RegisterIndex destination = reserveRegister(expression->location);
                        const std::optional<ConstantIndex> name = constant(
                            StringConstant{ owned(node.member.lexeme) }, node.member.location);
                        if (name)
                        {
                            emit(Opcode::GetField, Operand::reg(destination),
                                Operand::reg(object), Operand::constant(*name), expression->location);
                        }
                        return destination;
                    }
                    else if constexpr (std::is_same_v<T, CallExpression>)
                    {
                        return compileCall(node, requestedResults, expression->location);
                    }
                    else if constexpr (std::is_same_v<T, VarargExpression>)
                    {
                        if (!runtime::isAtLeast(version_, runtime::LuaVersion::Lua51))
                        {
                            report(CompileError::UnsupportedFeature, expression->location,
                                "The vararg expression is not available in Lua 5.0.");
                        }
                        const RegisterIndex resultCount = requestedResults > 0
                            ? static_cast<RegisterIndex>(requestedResults) : 1U;
                        const std::optional<RegisterIndex> range = reserveRegisters(
                            resultCount, expression->location);
                        const RegisterIndex destination = range.value_or(0);
                        emit(Opcode::Vararg, Operand::reg(destination),
                            Operand::immediate(requestedResults), {}, expression->location);
                        return destination;
                    }
                    else if constexpr (std::is_same_v<T, TableConstructorExpression>)
                    {
                        return compileTable(node, expression->location);
                    }
                    else if constexpr (std::is_same_v<T, FunctionExpression>)
                    {
                        return compileNestedFunction(node.function, false, expression->location);
                    }
                    else
                    {
                        report(CompileError::UnsupportedNode, expression->location,
                            "The AST contains an invalid or unsupported expression node.");
                        const RegisterIndex destination = reserveRegister(expression->location);
                        emit(Opcode::LoadNil, Operand::reg(destination), Operand::immediate(1), {}, expression->location);
                        return destination;
                    }
                }, expression->node);
            }

            [[nodiscard]] RegisterIndex compileBinary(const BinaryExpression& node, SourceLocation location)
            {
                if (node.operation.lexeme == "and" || node.operation.lexeme == "or")
                {
                    const RegisterIndex destination = compileExpression(node.left);
                    const Opcode branch = node.operation.lexeme == "and"
                        ? Opcode::JumpIfFalse : Opcode::JumpIfTrue;
                    const std::size_t skipRight = emitJump(branch, location, destination);
                    const RegisterIndex right = compileExpression(node.right);
                    emit(Opcode::Move, Operand::reg(destination), Operand::reg(right), {}, location);
                    patchJump(skipRight, builder_.instructionCount(), location);
                    return destination;
                }

                const RegisterIndex left = compileExpression(node.left);
                const RegisterIndex right = compileExpression(node.right);
                const RegisterIndex destination = reserveRegister(location);
                Opcode opcode = Opcode::Nop;
                const Token& operation = node.operation;

                switch (operation.kind)
                {
                case TokenKind::Plus: opcode = Opcode::Add; break;
                case TokenKind::Minus: opcode = Opcode::Subtract; break;
                case TokenKind::Multiply: opcode = Opcode::Multiply; break;
                case TokenKind::Divide: opcode = Opcode::Divide; break;
                case TokenKind::FloorDivide: opcode = Opcode::FloorDivide; break;
                case TokenKind::Modulo: opcode = Opcode::Modulo; break;
                case TokenKind::Power: opcode = Opcode::Power; break;
                case TokenKind::BitwiseAnd: opcode = Opcode::BitwiseAnd; break;
                case TokenKind::BitwiseOr: opcode = Opcode::BitwiseOr; break;
                case TokenKind::BitwiseNot: opcode = Opcode::BitwiseXor; break;
                case TokenKind::ShiftLeft: opcode = Opcode::ShiftLeft; break;
                case TokenKind::ShiftRight: opcode = Opcode::ShiftRight; break;
                case TokenKind::Equal: opcode = Opcode::Equal; break;
                case TokenKind::NotEqual: opcode = Opcode::NotEqual; break;
                case TokenKind::Less: opcode = Opcode::Less; break;
                case TokenKind::LessEqual: opcode = Opcode::LessEqual; break;
                case TokenKind::Greater: opcode = Opcode::Greater; break;
                case TokenKind::GreaterEqual: opcode = Opcode::GreaterEqual; break;
                case TokenKind::Concatenate: opcode = Opcode::Concatenate; break;
                default:
                    report(CompileError::UnsupportedNode, operation.location,
                        "Unsupported binary operator '" + owned(operation.lexeme) + "'.");
                    break;
                }

                emit(opcode, Operand::reg(destination), Operand::reg(left),
                    Operand::reg(right), location);
                return destination;
            }

            [[nodiscard]] RegisterIndex compileCall(
                const CallExpression& call,
                std::int64_t resultCount,
                SourceLocation location,
                bool tailCall = false)
            {
                // Evaluate the callee (and method lookup, when present) before
                // evaluating any argument expression.
                RegisterIndex callee = 0;
                RegisterIndex receiver = 0;
                const bool isMethodCall = call.method.has_value();
                const RegisterIndex implicitArgumentCount = isMethodCall ? 1U : 0U;

                if (isMethodCall)
                {
                    const RegisterIndex object = compileExpression(call.expression);
                    const std::optional<RegisterIndex> methodWindow = reserveRegisters(2, location);
                    if (!methodWindow)
                    {
                        return 0;
                    }
                    callee = *methodWindow;
                    receiver = *methodWindow + 1U;
                    const std::optional<ConstantIndex> methodName = constant(
                        StringConstant{ owned(call.method->lexeme) }, call.method->location);
                    if (methodName)
                    {
                        emit(Opcode::Self, Operand::reg(callee), Operand::reg(object),
                            Operand::constant(*methodName), location);
                    }
                    else
                    {
                        emit(Opcode::LoadNil, Operand::reg(callee), Operand::immediate(1), {}, location);
                        emit(Opcode::LoadNil, Operand::reg(receiver), Operand::immediate(1), {}, location);
                    }
                }
                else
                {
                    callee = compileExpression(call.expression);
                }

                // Evaluate arguments from left to right. Only the final argument
                // may expand to an open result range in Lua expression lists.
                std::vector<RegisterIndex> fixedArguments;
                fixedArguments.reserve(call.arguments.size());
                std::optional<RegisterIndex> openArguments;
                for (std::size_t index = 0; index < call.arguments.size(); ++index)
                {
                    const ExpressionPtr& argument = call.arguments[index];
                    const bool finalArgument = index + 1U == call.arguments.size();
                    const bool expands = finalArgument && argument
                        && (std::holds_alternative<CallExpression>(argument->node)
                            || std::holds_alternative<VarargExpression>(argument->node));

                    if (expands)
                    {
                        openArguments = compileExpression(argument, -1);
                    }
                    else
                    {
                        fixedArguments.push_back(compileExpression(argument));
                    }
                }

                const bool hasOpenArguments = openArguments.has_value();
                const std::uint32_t fixedArgumentCount = implicitArgumentCount
                    + static_cast<std::uint32_t>(fixedArguments.size());
                const std::uint32_t minimumWindow = 1U + fixedArgumentCount
                    + (hasOpenArguments ? 1U : 0U);
                const std::uint32_t resultWindow = resultCount > 0
                    ? static_cast<std::uint32_t>(resultCount) : 1U;
                const std::optional<RegisterIndex> window = reserveRegisters(
                    std::max(minimumWindow, resultWindow), location);
                if (!window)
                {
                    return 0;
                }
                const RegisterIndex base = *window;

                emit(Opcode::Move, Operand::reg(base), Operand::reg(callee), {}, location);
                RegisterIndex destinationOffset = base + 1U;
                if (isMethodCall)
                {
                    emit(Opcode::Move, Operand::reg(destinationOffset++),
                        Operand::reg(receiver), {}, location);
                }
                for (const RegisterIndex argument : fixedArguments)
                {
                    emit(Opcode::Move, Operand::reg(destinationOffset++),
                        Operand::reg(argument), {}, location);
                }

                if (openArguments)
                {
                    // The source is an open result range. MOVE_RANGE copies all
                    // values up to the VM's current top and updates that top to
                    // the end of the destination argument range.
                    emit(Opcode::MoveRange, Operand::reg(destinationOffset),
                        Operand::reg(*openArguments), Operand::immediate(-1), location);
                }

                const std::int64_t argumentCount = hasOpenArguments
                    ? -1
                    : static_cast<std::int64_t>(fixedArgumentCount);

                if (tailCall)
                {
                    // A tail call is valid only when no to-be-closed local is
                    // active. Its upvalues are closed before replacing the frame.
                    emitCloseUpvalues(0);
                    emit(Opcode::TailCall, Operand::reg(base),
                        Operand::immediate(argumentCount), {}, location);
                }
                else
                {
                    emit(Opcode::Call, Operand::reg(base),
                        Operand::immediate(argumentCount), Operand::immediate(resultCount), location);
                }
                return base;
            }

            [[nodiscard]] RegisterIndex compileTable(
                const TableConstructorExpression& table,
                SourceLocation location)
            {
                const RegisterIndex destination = reserveRegister(location);
                const std::int64_t arrayCapacity = static_cast<std::int64_t>(std::count_if(
                    table.fields.begin(), table.fields.end(), [](const TableField& field)
                    {
                        return field.kind == TableFieldKind::Array;
                    }));
                const std::int64_t hashCapacity = static_cast<std::int64_t>(table.fields.size()) - arrayCapacity;
                emit(Opcode::NewTable, Operand::reg(destination),
                    Operand::immediate(arrayCapacity), Operand::immediate(hashCapacity), location);

                std::uint64_t arrayIndex = 1;
                for (std::size_t fieldIndex = 0; fieldIndex < table.fields.size(); ++fieldIndex)
                {
                    const TableField& field = table.fields[fieldIndex];
                    const bool finalArrayField = fieldIndex + 1U == table.fields.size()
                        && field.kind == TableFieldKind::Array;
                    const bool expands = finalArrayField && field.value
                        && (std::holds_alternative<CallExpression>(field.value->node)
                            || std::holds_alternative<VarargExpression>(field.value->node));

                    if (field.kind == TableFieldKind::Keyed)
                    {
                        // Lua evaluates a keyed field's key before its value.
                        const RegisterIndex key = compileExpression(field.key);
                        const RegisterIndex value = compileExpression(field.value);
                        emit(Opcode::SetTable, Operand::reg(destination),
                            Operand::reg(key), Operand::reg(value), location);
                        continue;
                    }

                    if (expands)
                    {
                        const RegisterIndex firstResult = compileExpression(field.value, -1);
                        // SET_LIST consumes every result from firstResult through
                        // the current VM top and writes them to consecutive array
                        // indices starting at arrayIndex.
                        emit(Opcode::SetList, Operand::reg(destination),
                            Operand::immediate(static_cast<std::int64_t>(arrayIndex)),
                            Operand::reg(firstResult), field.value->location);
                        continue;
                    }

                    const RegisterIndex value = compileExpression(field.value);
                    if (field.kind == TableFieldKind::Named)
                    {
                        const std::optional<ConstantIndex> name = constant(
                            StringConstant{ owned(field.name.lexeme) }, field.name.location);
                        if (name)
                        {
                            emit(Opcode::SetField, Operand::reg(destination),
                                Operand::constant(*name), Operand::reg(value), field.name.location);
                        }
                    }
                    else
                    {
                        const RegisterIndex key = reserveRegister(location);
                        const std::optional<ConstantIndex> index = constant(
                            NumberConstant{ std::to_string(arrayIndex) }, location);
                        if (index)
                        {
                            emit(Opcode::LoadConstant, Operand::reg(key),
                                Operand::constant(*index), {}, location);
                            emit(Opcode::SetTable, Operand::reg(destination),
                                Operand::reg(key), Operand::reg(value), location);
                        }
                        ++arrayIndex;
                    }
                }
                return destination;
            }

            [[nodiscard]] RegisterIndex compileNestedFunction(
                const FunctionDefinition& function,
                bool implicitSelf,
                SourceLocation location)
            {
                FunctionLowerer nested(version_, semantic_, diagnostics_, this, "<function>");
                FunctionPrototype prototype = nested.lowerFunction(function, implicitSelf, location);
                const std::optional<FunctionIndex> index = builder_.addNestedFunction(std::move(prototype));
                const RegisterIndex destination = reserveRegister(location);
                if (!index)
                {
                    report(CompileError::NestedFunctionLimitExceeded, location,
                        "The function exceeded the supported nested-function index range.");
                    emit(Opcode::LoadNil, Operand::reg(destination), Operand::immediate(1), {}, location);
                    return destination;
                }
                emit(Opcode::Closure, Operand::reg(destination), Operand::function(*index), {}, location);
                return destination;
            }

            [[nodiscard]] std::vector<RegisterIndex> compileValueList(
                const std::pmr::vector<ExpressionPtr>& expressions,
                std::size_t expectedCount,
                SourceLocation location)
            {
                std::vector<RegisterIndex> values;
                values.reserve(expectedCount);

                std::size_t expressionIndex = 0;
                for (; expressionIndex < expressions.size() && expressionIndex < expectedCount; ++expressionIndex)
                {
                    const ExpressionPtr& expression = expressions[expressionIndex];
                    const bool isFinal = expressionIndex + 1 == expressions.size();
                    const std::size_t remaining = expectedCount - expressionIndex;
                    const bool expands = isFinal && expression
                        && (std::holds_alternative<CallExpression>(expression->node)
                            || std::holds_alternative<VarargExpression>(expression->node));

                    const RegisterIndex first = compileExpression(
                        expression, expands ? static_cast<std::int64_t>(remaining) : 1);
                    const std::size_t produced = expands ? remaining : 1;
                    for (std::size_t resultIndex = 0; resultIndex < produced; ++resultIndex)
                    {
                        values.push_back(first + static_cast<RegisterIndex>(resultIndex));
                    }
                }

                // Expressions beyond the assignment/declaration arity still
                // execute in Lua, even though their values are discarded.
                for (; expressionIndex < expressions.size(); ++expressionIndex)
                {
                    (void)compileExpression(expressions[expressionIndex]);
                }

                while (values.size() < expectedCount)
                {
                    const RegisterIndex nilValue = reserveRegister(location);
                    emit(Opcode::LoadNil, Operand::reg(nilValue), Operand::immediate(1), {}, location);
                    values.push_back(nilValue);
                }
                return values;
            }

            void compileAssignment(const AssignmentStatement& statement, SourceLocation location)
            {
                // Lua evaluates assignment destinations before evaluating the RHS.
                std::vector<LValue> targets;
                targets.reserve(statement.targets.size());
                for (const ExpressionPtr& target : statement.targets)
                {
                    targets.push_back(prepareLValue(target));
                }

                const std::vector<RegisterIndex> values = compileValueList(
                    statement.values, targets.size(), location);
                for (std::size_t index = 0; index < targets.size(); ++index)
                {
                    storeLValue(targets[index], values[index]);
                }
            }

            void compileLocalDeclaration(const LocalDeclarationStatement& statement, SourceLocation location)
            {
                const std::vector<RegisterIndex> values = compileValueList(
                    statement.initializers, statement.variables.size(), location);

                // Local names become visible only after initializer evaluation.
                for (std::size_t index = 0; index < statement.variables.size(); ++index)
                {
                    const VariableDeclaration& variable = statement.variables[index];
                    const std::size_t symbolId = findDeclaredSymbol(variable.name);
                    const RegisterIndex destination = reserveRegister(variable.name.location);
                    if (symbolId == InvalidId)
                    {
                        report(CompileError::UnresolvedName, variable.name.location,
                            "The semantic analyzer did not provide a symbol for local '"
                                + owned(variable.name.lexeme) + "'.");
                    }
                    else
                    {
                        Binding binding;
                        binding.kind = Binding::Kind::Local;
                        binding.registerIndex = destination;
                        binding.scopeIndex = scopes_.empty() ? 0 : scopes_.size() - 1;
                        bindings_[symbolId] = binding;
                        recordLocalSymbol(symbolId);
                    }
                    if (index < values.size())
                    {
                        emit(Opcode::Move, Operand::reg(destination),
                            Operand::reg(values[index]), {}, variable.name.location);
                    }
                    if (symbolId != InvalidId && semantic_.symbols[symbolId].isToBeClosed)
                    {
                        emit(Opcode::ToBeClosed, Operand::reg(destination), {}, {}, variable.name.location);
                        if (!scopes_.empty())
                        {
                            scopes_.back().toBeClosedRegisters.push_back(destination);
                        }
                    }
                }
            }

            void compileGlobalDeclaration(const GlobalDeclarationStatement& statement, SourceLocation location)
            {
                // A declaration without an initializer changes compile-time
                // global visibility only; it must not overwrite an existing value.
                if (statement.declaresAll || statement.variables.empty()
                    || statement.initializers.empty())
                {
                    return;
                }

                const std::vector<RegisterIndex> values = compileValueList(
                    statement.initializers, statement.variables.size(), location);
                for (std::size_t index = 0; index < statement.variables.size(); ++index)
                {
                    const Token& name = statement.variables[index].name;
                    const std::size_t symbolId = findDeclaredSymbol(name);
                    if (symbolId == InvalidId)
                    {
                        report(CompileError::UnresolvedName, name.location,
                            "The semantic analyzer did not provide a symbol for global '"
                                + owned(name.lexeme) + "'.");
                        continue;
                    }
                    storeGlobalSymbol(name, symbolId, values[index], name.location);
                }
            }

            void compileReturn(const ReturnStatement& statement, SourceLocation location)
            {
                if (statement.values.size() == 1)
                {
                    if (const auto* call = std::get_if<CallExpression>(&statement.values.front()->node))
                    {
                        if (!hasActiveToBeClosedLocal())
                        {
                            (void)compileCall(*call, -1, location, true);
                        }
                        else
                        {
                            // Lua does not treat a call as a tail call while a
                            // to-be-closed local is active: the call must return
                            // before the caller's closing methods are invoked.
                            const RegisterIndex firstResult = compileCall(*call, -1, location, false);
                            emitCloseUpvalues(0);
                            emit(Opcode::Return, Operand::reg(firstResult),
                                Operand::immediate(-1), {}, location);
                        }
                        return;
                    }
                    if (std::holds_alternative<VarargExpression>(statement.values.front()->node))
                    {
                        const RegisterIndex firstResult = compileExpression(statement.values.front(), -1);
                        emitCloseUpvalues(0);
                        emit(Opcode::Return, Operand::reg(firstResult),
                            Operand::immediate(-1), {}, location);
                        return;
                    }
                }

                const bool expandsFinalValue = !statement.values.empty()
                    && statement.values.back()
                    && (std::holds_alternative<CallExpression>(statement.values.back()->node)
                        || std::holds_alternative<VarargExpression>(statement.values.back()->node));

                if (expandsFinalValue)
                {
                    std::vector<RegisterIndex> fixedValues;
                    fixedValues.reserve(statement.values.size() - 1U);
                    for (std::size_t index = 0; index + 1U < statement.values.size(); ++index)
                    {
                        fixedValues.push_back(compileExpression(statement.values[index]));
                    }

                    const RegisterIndex openValues = compileExpression(statement.values.back(), -1);
                    const std::optional<RegisterIndex> resultRange = reserveRegisters(
                        static_cast<RegisterIndex>(fixedValues.size() + 1U), location);
                    const RegisterIndex firstResult = resultRange.value_or(0);

                    for (std::size_t index = 0; index < fixedValues.size(); ++index)
                    {
                        emit(Opcode::Move,
                            Operand::reg(firstResult + static_cast<RegisterIndex>(index)),
                            Operand::reg(fixedValues[index]), {}, location);
                    }
                    emit(Opcode::MoveRange,
                        Operand::reg(firstResult + static_cast<RegisterIndex>(fixedValues.size())),
                        Operand::reg(openValues), Operand::immediate(-1), location);

                    emitCloseUpvalues(0);
                    emit(Opcode::Return, Operand::reg(firstResult),
                        Operand::immediate(-1), {}, location);
                    return;
                }

                const std::vector<RegisterIndex> values = compileValueList(
                    statement.values, statement.values.size(), location);
                const std::size_t resultCount = std::max<std::size_t>(values.size(), 1U);
                const std::optional<RegisterIndex> range = reserveRegisters(
                    static_cast<RegisterIndex>(resultCount), location);
                const RegisterIndex firstResult = range.value_or(0);

                if (values.empty())
                {
                    emit(Opcode::LoadNil, Operand::reg(firstResult), Operand::immediate(1), {}, location);
                }
                else
                {
                    for (std::size_t index = 0; index < values.size(); ++index)
                    {
                        emit(Opcode::Move,
                            Operand::reg(firstResult + static_cast<RegisterIndex>(index)),
                            Operand::reg(values[index]), {}, location);
                    }
                }

                emitCloseUpvalues(0);
                emit(Opcode::Return, Operand::reg(firstResult),
                    Operand::immediate(static_cast<std::int64_t>(values.size())), {}, location);
            }

            void compileBlock(const BlockPtr& block, const ExpressionPtr& trailingExpression)
            {
                if (!block)
                {
                    report(CompileError::InvalidAst, {}, "A required statement block is null.");
                    return;
                }

                const std::size_t blockId = nextBlockId_++;
                pushScope(blockId);
                blockPath_.push_back(blockId);

                for (const StatementPtr& statement : block->statements)
                {
                    compileStatement(statement);
                }

                // Repeat-until evaluates its condition before leaving the body scope.
                if (trailingExpression)
                {
                    (void)compileExpression(trailingExpression);
                }

                blockPath_.pop_back();
                popScope();
            }

            [[nodiscard]] ScopeExitInfo scopeExitInfo(const ScopeState& scope) const noexcept
            {
                ScopeExitInfo info;
                RegisterIndex first = std::numeric_limits<RegisterIndex>::max();

                for (const RegisterIndex captured : scope.capturedRegisters)
                {
                    first = std::min(first, captured);
                }
                for (const RegisterIndex toBeClosed : scope.toBeClosedRegisters)
                {
                    first = std::min(first, toBeClosed);
                }

                if (first != std::numeric_limits<RegisterIndex>::max())
                {
                    info.requiresClose = true;
                    info.firstRegister = first;
                }
                return info;
            }

            [[nodiscard]] bool hasActiveToBeClosedLocal() const noexcept
            {
                return std::any_of(scopes_.begin(), scopes_.end(), [](const ScopeState& scope)
                {
                    return !scope.toBeClosedRegisters.empty();
                });
            }

            void emitCloseForScope(std::size_t scopeIndex)
            {
                if (scopeIndex >= scopes_.size())
                {
                    return;
                }

                const ScopeExitInfo info = scopeExitInfo(scopes_[scopeIndex]);
                if (info.requiresClose)
                {
                    emit(Opcode::Close, Operand::reg(info.firstRegister));
                }
            }

            void emitCloseUpvalues(std::size_t firstScope)
            {
                RegisterIndex first = std::numeric_limits<RegisterIndex>::max();
                for (std::size_t index = firstScope; index < scopes_.size(); ++index)
                {
                    const ScopeExitInfo info = scopeExitInfo(scopes_[index]);
                    if (info.requiresClose)
                    {
                        first = std::min(first, info.firstRegister);
                    }
                }
                if (first != std::numeric_limits<RegisterIndex>::max())
                {
                    // CLOSE unwinds both captured upvalues and to-be-closed values
                    // from the given register upward, in reverse declaration order.
                    emit(Opcode::Close, Operand::reg(first));
                }
            }

            void emitImplicitReturn(SourceLocation location)
            {
                const RegisterIndex empty = reserveRegister(location);
                emit(Opcode::LoadNil, Operand::reg(empty), Operand::immediate(1), {}, location);
                emit(Opcode::Return, Operand::reg(empty), Operand::immediate(0), {}, location);
            }

            void compileIf(const IfStatement& statement, SourceLocation location)
            {
                std::vector<std::size_t> endJumps;
                for (const IfBranch& branch : statement.branches)
                {
                    const RegisterIndex condition = compileExpression(branch.condition);
                    const std::size_t nextBranch = emitJump(Opcode::JumpIfFalse, location, condition);
                    compileBlock(branch.body, {});
                    endJumps.push_back(emitJump(Opcode::Jump, location));
                    patchJump(nextBranch, builder_.instructionCount(), location);
                }
                if (statement.elseBody)
                {
                    compileBlock(statement.elseBody, {});
                }
                const std::size_t end = builder_.instructionCount();
                for (const std::size_t jump : endJumps)
                {
                    patchJump(jump, end, location);
                }
            }

            void compileWhile(const WhileStatement& statement, SourceLocation location)
            {
                const std::size_t conditionStart = builder_.instructionCount();
                const RegisterIndex condition = compileExpression(statement.condition);
                const std::size_t exitJump = emitJump(Opcode::JumpIfFalse, location, condition);
                loops_.push_back({ scopes_.size(), {} });
                compileBlock(statement.body, {});
                const std::size_t backJump = emitJump(Opcode::Jump, location);
                patchJump(backJump, conditionStart, location);
                const std::size_t exit = builder_.instructionCount();
                patchJump(exitJump, exit, location);
                for (const std::size_t jump : loops_.back().breakJumps)
                {
                    patchJump(jump, exit, location);
                }
                loops_.pop_back();
            }

            void compileRepeat(const RepeatStatement& statement, SourceLocation location)
            {
                const std::size_t bodyStart = builder_.instructionCount();
                loops_.push_back({ scopes_.size(), {} });
                const std::size_t blockId = nextBlockId_++;
                pushScope(blockId);
                blockPath_.push_back(blockId);
                if (!statement.body)
                {
                    report(CompileError::InvalidAst, location, "A repeat body is null.");
                }
                else
                {
                    for (const StatementPtr& bodyStatement : statement.body->statements)
                    {
                        compileStatement(bodyStatement);
                    }
                }
                const RegisterIndex condition = compileExpression(statement.condition);
                blockPath_.pop_back();
                popScope();
                const std::size_t repeatJump = emitJump(Opcode::JumpIfFalse, location, condition);
                patchJump(repeatJump, bodyStart, location);
                const std::size_t exit = builder_.instructionCount();
                for (const std::size_t jump : loops_.back().breakJumps)
                {
                    patchJump(jump, exit, location);
                }
                loops_.pop_back();
            }

            void bindLoopVariable(const Token& token, RegisterIndex registerIndex)
            {
                const std::size_t symbolId = findDeclaredSymbol(token);
                if (symbolId == InvalidId)
                {
                    report(CompileError::UnresolvedName, token.location,
                        "The semantic analyzer did not provide a symbol for loop variable '"
                            + owned(token.lexeme) + "'.");
                    return;
                }

                Binding binding;
                binding.kind = Binding::Kind::Local;
                binding.registerIndex = registerIndex;
                binding.scopeIndex = scopes_.empty() ? 0 : scopes_.size() - 1U;
                bindings_[symbolId] = binding;
                recordLocalSymbol(symbolId);
            }

            void compileNumericFor(const NumericForStatement& statement, SourceLocation location)
            {
                // The initial, limit, and step expressions are evaluated once,
                // in source order, before the loop variable becomes visible.
                const RegisterIndex initial = compileExpression(statement.initial);
                const RegisterIndex limit = compileExpression(statement.limit);
                RegisterIndex step = 0;
                if (statement.step)
                {
                    step = compileExpression(statement.step);
                }
                else
                {
                    step = reserveRegister(location);
                    const std::optional<ConstantIndex> one = constant(NumberConstant{ "1" }, location);
                    if (one)
                    {
                        emit(Opcode::LoadConstant, Operand::reg(step),
                            Operand::constant(*one), {}, location);
                    }
                }

                // Numeric loop control uses four consecutive registers:
                // index, limit, step, and the visible loop variable.
                const std::optional<RegisterIndex> control = reserveRegisters(4, location);
                if (!control)
                {
                    return;
                }
                const RegisterIndex base = *control;
                emit(Opcode::Move, Operand::reg(base), Operand::reg(initial), {}, location);
                emit(Opcode::Move, Operand::reg(base + 1U), Operand::reg(limit), {}, location);
                emit(Opcode::Move, Operand::reg(base + 2U), Operand::reg(step), {}, location);

                pushScope();
                bindLoopVariable(statement.variable, base + 3U);
                const RegisterIndex condition = reserveRegister(location);

                // FOR_PREP normalizes the control values and tests the first
                // iteration. FOR_LOOP advances and tests subsequent iterations.
                emit(Opcode::NumericForPrepare, Operand::reg(base),
                    Operand::reg(condition), {}, location);
                const std::size_t exitJump = emitJump(
                    Opcode::JumpIfFalse, location, condition);
                const std::size_t bodyStart = builder_.instructionCount();

                loops_.push_back({ scopes_.size(), {} });
                compileBlock(statement.body, {});
                emit(Opcode::NumericForLoop, Operand::reg(base),
                    Operand::reg(condition), {}, location);
                const std::size_t repeatJump = emitJump(
                    Opcode::JumpIfTrue, location, condition);
                patchJump(repeatJump, bodyStart, location);

                const std::size_t exit = builder_.instructionCount();
                patchJump(exitJump, exit, location);
                for (const std::size_t jump : loops_.back().breakJumps)
                {
                    patchJump(jump, exit, location);
                }
                loops_.pop_back();
                popScope();
            }

            void compileGenericFor(const GenericForStatement& statement, SourceLocation location)
            {
                if (statement.variables.empty())
                {
                    report(CompileError::InvalidAst, location,
                        "A generic for-loop must declare at least one control variable.");
                    return;
                }

                // Lua 5.4 added a fourth generic-for control value: the closing
                // value, which behaves like a to-be-closed local for the loop.
                const std::size_t controlValueCount = runtime::isAtLeast(
                    version_, runtime::LuaVersion::Lua54) ? 4U : 3U;
                const std::vector<RegisterIndex> values = compileValueList(
                    statement.values, controlValueCount, location);

                if (statement.variables.size()
                    > static_cast<std::size_t>(std::numeric_limits<RegisterIndex>::max() - 4U))
                {
                    report(CompileError::RegisterLimitExceeded, location,
                        "The generic for-loop declares too many control variables.");
                    return;
                }

                const RegisterIndex variableCount =
                    static_cast<RegisterIndex>(statement.variables.size());
                const std::optional<RegisterIndex> control = reserveRegisters(
                    4U + variableCount, location);
                if (!control)
                {
                    return;
                }
                const RegisterIndex base = *control;

                for (std::size_t index = 0; index < controlValueCount; ++index)
                {
                    emit(Opcode::Move, Operand::reg(base + static_cast<RegisterIndex>(index)),
                        Operand::reg(values[index]), {}, location);
                }
                if (controlValueCount == 3U)
                {
                    emit(Opcode::LoadNil, Operand::reg(base + 3U),
                        Operand::immediate(1), {}, location);
                }

                pushScope();
                for (std::size_t index = 0; index < statement.variables.size(); ++index)
                {
                    bindLoopVariable(statement.variables[index],
                        base + 4U + static_cast<RegisterIndex>(index));
                }

                if (controlValueCount == 4U)
                {
                    emit(Opcode::ToBeClosed, Operand::reg(base + 3U), {}, {}, location);
                    scopes_.back().toBeClosedRegisters.push_back(base + 3U);
                }

                const RegisterIndex condition = reserveRegister(location);
                const std::size_t loopStart = builder_.instructionCount();
                emit(Opcode::GenericForCall, Operand::reg(base),
                    Operand::immediate(variableCount), {}, location);
                emit(Opcode::GenericForLoop, Operand::reg(base),
                    Operand::reg(condition), {}, location);
                const std::size_t exitJump = emitJump(
                    Opcode::JumpIfFalse, location, condition);
                loops_.push_back({ scopes_.size(), {} });
                compileBlock(statement.body, {});
                const std::size_t repeatJump = emitJump(Opcode::Jump, location);
                patchJump(repeatJump, loopStart, location);

                const std::size_t exit = builder_.instructionCount();
                patchJump(exitJump, exit, location);
                for (const std::size_t jump : loops_.back().breakJumps)
                {
                    patchJump(jump, exit, location);
                }
                loops_.pop_back();
                popScope();
            }

            void compileStatement(const StatementPtr& statement)
            {
                if (!statement)
                {
                    report(CompileError::InvalidAst, {}, "A statement node is null.");
                    return;
                }

                std::visit([this, &statement](const auto& node)
                {
                    using T = std::decay_t<decltype(node)>;

                    if constexpr (std::is_same_v<T, EmptyStatement>)
                    {
                        // Empty statements have no runtime effect.
                    }
                    else if constexpr (std::is_same_v<T, AssignmentStatement>)
                    {
                        compileAssignment(node, statement->location);
                    }
                    else if constexpr (std::is_same_v<T, CallStatement>)
                    {
                        if (const auto* call = node.call
                            ? std::get_if<CallExpression>(&node.call->node) : nullptr)
                        {
                            (void)compileCall(*call, 0, statement->location);
                        }
                        else
                        {
                            report(CompileError::InvalidAst, statement->location,
                                "A call statement does not contain a call expression.");
                        }
                    }
                    else if constexpr (std::is_same_v<T, DoStatement>)
                    {
                        compileBlock(node.body, {});
                    }
                    else if constexpr (std::is_same_v<T, WhileStatement>)
                    {
                        compileWhile(node, statement->location);
                    }
                    else if constexpr (std::is_same_v<T, RepeatStatement>)
                    {
                        compileRepeat(node, statement->location);
                    }
                    else if constexpr (std::is_same_v<T, IfStatement>)
                    {
                        compileIf(node, statement->location);
                    }
                    else if constexpr (std::is_same_v<T, LocalDeclarationStatement>)
                    {
                        compileLocalDeclaration(node, statement->location);
                    }
                    else if constexpr (std::is_same_v<T, GlobalDeclarationStatement>)
                    {
                        compileGlobalDeclaration(node, statement->location);
                    }
                    else if constexpr (std::is_same_v<T, LocalFunctionStatement>)
                    {
                        const std::size_t symbolId = findDeclaredSymbol(node.name);
                        const RegisterIndex destination = reserveRegister(node.name.location);
                        if (symbolId != InvalidId)
                        {
                            Binding binding;
                            binding.kind = Binding::Kind::Local;
                            binding.registerIndex = destination;
                            binding.scopeIndex = scopes_.empty() ? 0 : scopes_.size() - 1;
                            bindings_[symbolId] = binding;
                            recordLocalSymbol(symbolId);
                        }
                        const RegisterIndex closure = compileNestedFunction(node.function, false, statement->location);
                        emit(Opcode::Move, Operand::reg(destination), Operand::reg(closure), {}, statement->location);
                    }
                    else if constexpr (std::is_same_v<T, GlobalFunctionStatement>)
                    {
                        const std::size_t symbolId = findDeclaredSymbol(node.name);
                        const RegisterIndex closure = compileNestedFunction(node.function, false, statement->location);
                        if (symbolId == InvalidId)
                        {
                            report(CompileError::UnresolvedName, node.name.location,
                                "The semantic analyzer did not provide a symbol for global function '"
                                    + owned(node.name.lexeme) + "'.");
                        }
                        else
                        {
                            storeGlobalSymbol(node.name, symbolId, closure, statement->location);
                        }
                    }
                    else if constexpr (std::is_same_v<T, FunctionDeclarationStatement>)
                    {
                        const LValue target = prepareLValue(node.target);
                        const RegisterIndex closure = compileNestedFunction(
                            node.function, node.isMethod, statement->location);
                        storeLValue(target, closure);
                    }
                    else if constexpr (std::is_same_v<T, ReturnStatement>)
                    {
                        compileReturn(node, statement->location);
                    }
                    else if constexpr (std::is_same_v<T, BreakStatement>)
                    {
                        if (loops_.empty())
                        {
                            report(CompileError::InvalidControlFlow, statement->location,
                                "A break statement was not associated with a loop.");
                        }
                        else
                        {
                            emitCloseUpvalues(loops_.back().scopeDepth);
                            loops_.back().breakJumps.push_back(emitJump(Opcode::Jump, statement->location));
                        }
                    }
                    else if constexpr (std::is_same_v<T, LabelStatement>)
                    {
                        labels_.push_back({ owned(node.label.lexeme), blockPath_,
                            builder_.instructionCount(), activeSymbols(), activeToBeClosedRegisters() });
                    }
                    else if constexpr (std::is_same_v<T, GotoStatement>)
                    {
                        const std::size_t jump = emitJump(Opcode::Jump, statement->location);
                        gotos_.push_back({ owned(node.label.lexeme), blockPath_, jump,
                            statement->location, activeSymbols(), activeToBeClosedRegisters() });
                    }
                    else if constexpr (std::is_same_v<T, NumericForStatement>)
                    {
                        compileNumericFor(node, statement->location);
                    }
                    else if constexpr (std::is_same_v<T, GenericForStatement>)
                    {
                        compileGenericFor(node, statement->location);
                    }
                    else if constexpr (std::is_same_v<T, InvalidStatement>)
                    {
                        report(CompileError::InvalidAst, statement->location,
                            "The parser retained an invalid statement node.");
                    }
                }, statement->node);
            }

        public:
            void resolveGotos()
            {
                for (const PendingGoto& jump : gotos_)
                {
                    const LabelState* target = nullptr;
                    for (const LabelState& label : labels_)
                    {
                        if (label.name != jump.name || label.blockPath.size() > jump.blockPath.size())
                        {
                            continue;
                        }
                        if (!std::equal(label.blockPath.begin(), label.blockPath.end(), jump.blockPath.begin()))
                        {
                            continue;
                        }
                        if (target == nullptr || label.blockPath.size() > target->blockPath.size())
                        {
                            target = &label;
                        }
                    }
                    if (target == nullptr)
                    {
                        report(CompileError::InvalidControlFlow, jump.location,
                            "No visible bytecode label named '" + jump.name + "' was found.");
                    }
                    else
                    {
                        RegisterIndex firstRegisterToClose = std::numeric_limits<RegisterIndex>::max();
                        for (std::size_t index = target->blockPath.size();
                            index < jump.blockPath.size(); ++index)
                        {
                            const auto scopeRequirement = scopeExitRequirements_.find(jump.blockPath[index]);
                            if (scopeRequirement != scopeExitRequirements_.end()
                                && scopeRequirement->second.requiresClose)
                            {
                                firstRegisterToClose = std::min(
                                    firstRegisterToClose,
                                    scopeRequirement->second.firstRegister);
                            }
                        }

                        // A goto can leave a local's scope without leaving its
                        // surrounding block (for example, jumping backward over
                        // a declaration). Compare the active-local sets captured
                        // at the goto and label to detect those edges as well.
                        const std::unordered_set<std::size_t> targetSymbols(
                            target->activeSymbols.begin(), target->activeSymbols.end());
                        for (const std::size_t symbolId : jump.activeSymbols)
                        {
                            if (targetSymbols.contains(symbolId)
                                || (symbolId >= semantic_.symbols.size()))
                            {
                                continue;
                            }

                            const SemanticSymbol& symbol = semantic_.symbols[symbolId];
                            if (!capturedSymbols_.contains(symbolId) && !symbol.isToBeClosed)
                            {
                                continue;
                            }

                            const auto binding = bindings_.find(symbolId);
                            if (binding != bindings_.end()
                                && binding->second.kind == Binding::Kind::Local)
                            {
                                firstRegisterToClose = std::min(
                                    firstRegisterToClose, binding->second.registerIndex);
                            }
                        }

                        const std::unordered_set<RegisterIndex> targetCloseRegisters(
                            target->activeToBeClosedRegisters.begin(),
                            target->activeToBeClosedRegisters.end());
                        for (const RegisterIndex registerIndex : jump.activeToBeClosedRegisters)
                        {
                            if (!targetCloseRegisters.contains(registerIndex))
                            {
                                firstRegisterToClose = std::min(firstRegisterToClose, registerIndex);
                            }
                        }

                        if (firstRegisterToClose != std::numeric_limits<RegisterIndex>::max())
                        {
                            // Route the goto through a cleanup trampoline. The trampoline
                            // closes every captured or to-be-closed value in the scopes
                            // being exited, then transfers control to the actual label.
                            const std::size_t cleanupStart = builder_.instructionCount();
                            emit(Opcode::Close, Operand::reg(firstRegisterToClose), {}, {}, jump.location);
                            const std::size_t cleanupJump = emitJump(Opcode::Jump, jump.location);
                            patchJump(cleanupJump, target->instructionIndex, jump.location);
                            patchJump(jump.instructionIndex, cleanupStart, jump.location);
                        }
                        else
                        {
                            patchJump(jump.instructionIndex, target->instructionIndex, jump.location);
                        }
                    }
                }
            }
        };
    }

    BytecodeCompiler::BytecodeCompiler(runtime::LuaVersion version)
        : version_(version)
    {
    }

    CompileResult BytecodeCompiler::compile(const SemanticResult& semantic) const
    {
        CompileResult result;
        if (!semantic.succeeded() || !semantic.chunk)
        {
            result.diagnostics.push_back({ CompileError::InvalidSemanticResult, {},
                "Bytecode compilation requires a successful SemanticResult." });
            return result;
        }

        FunctionLowerer main(version_, semantic, result.diagnostics, nullptr, "main");
        BytecodeChunk chunk;
        chunk.languageVersion = version_;
        chunk.mainFunction = main.lowerChunk(semantic.chunk);

        const std::vector<BytecodeDiagnostic> verification = BytecodeVerifier::verify(chunk);
        for (const BytecodeDiagnostic& diagnostic : verification)
        {
            result.diagnostics.push_back({ CompileError::BytecodeVerificationFailed,
                diagnostic.location, diagnostic.message });
        }
        result.chunk = std::move(chunk);
        return result;
    }
}
