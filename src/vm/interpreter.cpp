#include <vm/interpreter.hpp>
#include <runtime/closure.hpp>
#include <runtime/metamethods.hpp>

#include <algorithm>
#include <bit>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <limits>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace lunara::runtime
{
    /** @brief A captured variable that is either open in a frame or closed. */
    struct UpvalueCell final : GCObject
    {
        Value* openValue = nullptr;
        Value closedValue;

        [[nodiscard]] Value read() const
        {
            return openValue == nullptr ? closedValue : *openValue;
        }

        void write(Value value)
        {
            if (openValue == nullptr)
            {
                closedValue = std::move(value);
            }
            else
            {
                *openValue = std::move(value);
            }
        }

        void close()
        {
            if (openValue != nullptr)
            {
                closedValue = *openValue;
                openValue = nullptr;
            }
        }

        /** @brief Traces the closed value; open values are owned by live VM frames. */
        void trace(GCVisitor visitor, void* context) const override
        {
            if (openValue == nullptr)
            {
                traceValueReferences(closedValue, visitor, context);
            }
        }

        /** @brief Drops the captured value when the upvalue cell is unreachable. */
        void clearReferences() noexcept override
        {
            openValue = nullptr;
            closedValue = Value::nil();
        }
    };

    void Closure::trace(GCVisitor visitor, void* context) const
    {
        if (visitor == nullptr)
        {
            return;
        }
        for (const std::shared_ptr<UpvalueCell>& upvalue : upvalues)
        {
            if (upvalue)
            {
                visitor(upvalue.get(), context);
            }
        }
    }

    void Closure::clearReferences() noexcept
    {
        upvalues.clear();
        prototype.reset();
    }
}

namespace lunara::vm
{
    namespace
    {
        using runtime::Closure;
        using runtime::UpvalueCell;
        using runtime::Value;
        using runtime::Table;
        using runtime::LuaVersion;
        using compiler::Constant;
        using compiler::FunctionPrototype;
        using compiler::Instruction;
        using compiler::Opcode;
        using compiler::Operand;
        using compiler::RegisterIndex;
        using compiler::SourceLocation;

        struct VmException final
        {
            RuntimeError error;
        };

        struct CallFrame final
        {
            std::shared_ptr<Closure> closure;
            std::vector<Value> registers;
            std::vector<Value> varargs;
            std::unordered_map<RegisterIndex, std::shared_ptr<UpvalueCell>> openUpvalues;
            std::vector<RegisterIndex> toBeClosed;
            std::size_t top = 0;
            std::size_t pc = 0;
        };

        [[noreturn]] void fail(const std::vector<std::string>& callStack,
            SourceLocation location, std::string message)
        {
            throw VmException{ RuntimeError{ std::move(message), location, callStack } };
        }

        template<typename T>
        [[nodiscard]] T operandAs(const Operand& operand,
            const std::vector<std::string>& callStack,
            SourceLocation location, const char* operandName)
        {
            const T* value = std::get_if<T>(&operand.value);
            if (value == nullptr)
            {
                fail(callStack, location,
                    std::string("Invalid bytecode operand ") + operandName + ".");
            }
            return *value;
        }

        [[nodiscard]] RegisterIndex registerOperand(const Operand& operand,
            const std::vector<std::string>& callStack,
            SourceLocation location, const char* name)
        {
            return operandAs<compiler::RegisterOperand>(operand, callStack, location, name).index;
        }

        [[nodiscard]] std::int64_t immediateOperand(const Operand& operand,
            const std::vector<std::string>& callStack,
            SourceLocation location, const char* name)
        {
            return operandAs<compiler::ImmediateOperand>(operand, callStack, location, name).value;
        }

        [[nodiscard]] compiler::ConstantIndex constantOperand(const Operand& operand,
            const std::vector<std::string>& callStack,
            SourceLocation location, const char* name)
        {
            return operandAs<compiler::ConstantOperand>(operand, callStack, location, name).index;
        }

        [[nodiscard]] compiler::UpvalueIndex upvalueOperand(const Operand& operand,
            const std::vector<std::string>& callStack,
            SourceLocation location, const char* name)
        {
            return operandAs<compiler::UpvalueOperand>(operand, callStack, location, name).index;
        }

        [[nodiscard]] std::int32_t jumpOperand(const Operand& operand,
            const std::vector<std::string>& callStack,
            SourceLocation location, const char* name)
        {
            return operandAs<compiler::JumpOffsetOperand>(operand, callStack, location, name).value;
        }

        [[nodiscard]] Value readRegister(const CallFrame& frame, RegisterIndex index,
            const std::vector<std::string>& callStack, SourceLocation location)
        {
            if (index >= frame.registers.size())
            {
                fail(callStack, location, "Bytecode register index is outside the current frame.");
            }
            return frame.registers[index];
        }

        void writeRegister(CallFrame& frame, RegisterIndex index, Value value,
            const std::vector<std::string>& callStack, SourceLocation location)
        {
            if (index >= frame.registers.size())
            {
                fail(callStack, location, "Bytecode register index is outside the current frame.");
            }
            frame.registers[index] = std::move(value);
            frame.top = std::max(frame.top, static_cast<std::size_t>(index) + 1U);
        }

        [[nodiscard]] double numericValue(const Value& value,
            const std::vector<std::string>& callStack, SourceLocation location)
        {
            if (const std::int64_t* integer = std::get_if<std::int64_t>(&value.storage()))
            {
                return static_cast<double>(*integer);
            }
            if (const double* number = std::get_if<double>(&value.storage()))
            {
                return *number;
            }
            fail(callStack, location, "Arithmetic operation requires numeric operands.");
        }

        [[nodiscard]] std::int64_t integerValue(const Value& value,
            const std::vector<std::string>& callStack, SourceLocation location)
        {
            if (const std::int64_t* integer = std::get_if<std::int64_t>(&value.storage()))
            {
                return *integer;
            }
            if (const double* number = std::get_if<double>(&value.storage()))
            {
                if (std::isfinite(*number) && std::trunc(*number) == *number
                    && *number >= static_cast<double>(std::numeric_limits<std::int64_t>::min())
                    && *number < -static_cast<double>(std::numeric_limits<std::int64_t>::min()))
                {
                    return static_cast<std::int64_t>(*number);
                }
            }
            fail(callStack, location, "Bitwise operation requires an integer-convertible operand.");
        }

        [[nodiscard]] std::int64_t wrapAdd(std::int64_t left, std::int64_t right) noexcept
        {
            return std::bit_cast<std::int64_t>(
                std::bit_cast<std::uint64_t>(left) + std::bit_cast<std::uint64_t>(right));
        }

        [[nodiscard]] std::int64_t wrapSubtract(std::int64_t left, std::int64_t right) noexcept
        {
            return std::bit_cast<std::int64_t>(
                std::bit_cast<std::uint64_t>(left) - std::bit_cast<std::uint64_t>(right));
        }

        [[nodiscard]] std::int64_t wrapMultiply(std::int64_t left, std::int64_t right) noexcept
        {
            return std::bit_cast<std::int64_t>(
                std::bit_cast<std::uint64_t>(left) * std::bit_cast<std::uint64_t>(right));
        }

        [[nodiscard]] Value parseNumberConstant(const compiler::NumberConstant& constant,
            LuaVersion version, const std::vector<std::string>& callStack,
            SourceLocation location)
        {
            const std::string& spelling = constant.spelling;
            const bool looksInteger = spelling.find_first_of(".eEpP") == std::string::npos;
            if (runtime::isAtLeast(version, LuaVersion::Lua53) && looksInteger)
            {
                errno = 0;
                char* end = nullptr;
                const std::size_t signOffset = (!spelling.empty()
                    && (spelling.front() == '+' || spelling.front() == '-')) ? 1U : 0U;
                const bool hexadecimal = spelling.size() > signOffset + 1U
                    && spelling[signOffset] == '0'
                    && (spelling[signOffset + 1U] == 'x' || spelling[signOffset + 1U] == 'X');
                const long long parsed = std::strtoll(spelling.c_str(), &end, hexadecimal ? 0 : 10);
                if (end != spelling.c_str() && end != nullptr && *end == '\0' && errno != ERANGE)
                {
                    return Value(static_cast<std::int64_t>(parsed));
                }
            }

            errno = 0;
            char* end = nullptr;
            const double parsed = std::strtod(spelling.c_str(), &end);
            if (end == spelling.c_str() || end == nullptr || *end != '\0')
            {
                fail(callStack, location, "Invalid numeric constant '" + spelling + "'.");
            }
            return Value(parsed);
        }

        [[nodiscard]] Value constantValue(const Constant& constant, LuaVersion version,
            const std::vector<std::string>& callStack, SourceLocation location)
        {
            return std::visit(
                [&](const auto& value) -> Value
                {
                    using T = std::decay_t<decltype(value)>;
                    if constexpr (std::is_same_v<T, compiler::NilConstant>)
                    {
                        return Value::nil();
                    }
                    else if constexpr (std::is_same_v<T, compiler::BooleanConstant>)
                    {
                        return Value(value.value);
                    }
                    else if constexpr (std::is_same_v<T, compiler::NumberConstant>)
                    {
                        return parseNumberConstant(value, version, callStack, location);
                    }
                    else
                    {
                        return Value(value.bytes);
                    }
                },
                constant);
        }

        [[nodiscard]] std::string formatNumber(double value)
        {
            std::ostringstream stream;
            stream << std::setprecision(std::numeric_limits<double>::max_digits10) << value;
            return stream.str();
        }

        [[nodiscard]] std::string concatenateValue(const Value& value,
            const std::vector<std::string>& callStack, SourceLocation location)
        {
            if (const std::string* text = std::get_if<std::string>(&value.storage()))
            {
                return *text;
            }
            if (const std::int64_t* integer = std::get_if<std::int64_t>(&value.storage()))
            {
                return std::to_string(*integer);
            }
            if (const double* number = std::get_if<double>(&value.storage()))
            {
                return formatNumber(*number);
            }
            fail(callStack, location, "Concatenation requires string or numeric operands.");
        }

        [[nodiscard]] std::optional<int> compareValues(const Value& left, const Value& right,
            const std::vector<std::string>& callStack, SourceLocation location)
        {
            if (left.isNumber() && right.isNumber())
            {
                const std::int64_t* leftInteger = std::get_if<std::int64_t>(&left.storage());
                const std::int64_t* rightInteger = std::get_if<std::int64_t>(&right.storage());
                if (leftInteger != nullptr && rightInteger != nullptr)
                {
                    return *leftInteger < *rightInteger ? -1
                        : (*leftInteger > *rightInteger ? 1 : 0);
                }
                if (leftInteger == nullptr && rightInteger == nullptr)
                {
                    const double a = std::get<double>(left.storage());
                    const double b = std::get<double>(right.storage());
                    if (std::isnan(a) || std::isnan(b)) return std::nullopt;
                    return a < b ? -1 : (a > b ? 1 : 0);
                }

                const bool leftIsInteger = leftInteger != nullptr;
                const std::int64_t integer = leftIsInteger
                    ? *leftInteger : *rightInteger;
                const double number = leftIsInteger
                    ? std::get<double>(right.storage()) : std::get<double>(left.storage());
                int integerVsNumber = 0;
                if (std::isnan(number))
                {
                    return std::nullopt;
                }
                else if (number < static_cast<double>(std::numeric_limits<std::int64_t>::min()))
                {
                    integerVsNumber = 1;
                }
                else if (number >= -static_cast<double>(std::numeric_limits<std::int64_t>::min()))
                {
                    integerVsNumber = -1;
                }
                else
                {
                    const std::int64_t truncated = static_cast<std::int64_t>(number);
                    if (integer < truncated) integerVsNumber = -1;
                    else if (integer > truncated) integerVsNumber = 1;
                    else
                    {
                        const double truncatedAsDouble = static_cast<double>(truncated);
                        if (number > truncatedAsDouble) integerVsNumber = -1;
                        else if (number < truncatedAsDouble) integerVsNumber = 1;
                    }
                }
                return leftIsInteger ? integerVsNumber : -integerVsNumber;
            }

            const std::string* leftString = std::get_if<std::string>(&left.storage());
            const std::string* rightString = std::get_if<std::string>(&right.storage());
            if (leftString != nullptr && rightString != nullptr)
            {
                return *leftString < *rightString ? -1 : (*leftString > *rightString ? 1 : 0);
            }
            fail(callStack, location, "Values are not comparable for ordering.");
        }

        [[nodiscard]] bool isIntegerMode(LuaVersion version,
            const Value& left, const Value& right) noexcept
        {
            return runtime::isAtLeast(version, LuaVersion::Lua53)
                && left.isInteger() && right.isInteger();
        }

        [[nodiscard]] std::shared_ptr<UpvalueCell> makeClosedUpvalue(
            runtime::ManagedHeap& heap, Value value)
        {
            std::shared_ptr<UpvalueCell> cell = heap.make<UpvalueCell>();
            cell->closedValue = std::move(value);
            return cell;
        }
    }

    bool ExecutionResult::succeeded() const noexcept
    {
        return !error.has_value();
    }

    BytecodeInterpreter::BytecodeInterpreter(InterpreterOptions options)
        : options_(options), heap_(), globals_(heap_.make<Table>())
    {
    }

    BytecodeInterpreter::~BytecodeInterpreter() noexcept
    {
        if (!isClosed_)
        {
            try
            {
                (void)close();
            }
            catch (...)
            {
                // Destructors cannot report finalizer failures. Applications
                // that need warnings should call close() explicitly.
            }
        }
    }

    void BytecodeInterpreter::registerNative(std::string name,
        runtime::NativeCallback callback)
    {
        if (isClosed_)
        {
            throw std::logic_error("Cannot register a native function on a closed interpreter.");
        }
        std::shared_ptr<runtime::NativeFunction> native = heap_.make<runtime::NativeFunction>();
        native->name = name;
        native->callback = std::move(callback);
        (void)globals_->rawSet(Value(std::move(name)), Value(std::move(native)));
    }

    runtime::TablePtr BytecodeInterpreter::globalEnvironment() const noexcept
    {
        return globals_;
    }

    runtime::TablePtr BytecodeInterpreter::createTable()
    {
        if (isClosed_)
        {
            throw std::logic_error("Cannot allocate a table on a closed interpreter.");
        }
        return heap_.make<Table>();
    }

    runtime::UserdataPtr BytecodeInterpreter::createUserdata(
        std::size_t size, std::string typeName)
    {
        if (isClosed_)
        {
            throw std::logic_error("Cannot allocate userdata on a closed interpreter.");
        }
        return heap_.make<runtime::Userdata>(size, std::move(typeName));
    }

    bool BytecodeInterpreter::setTypeMetatable(
        runtime::ValueType type, runtime::TablePtr metatable) noexcept
    {
        if (isClosed_)
        {
            return false;
        }
        return typeRegistry_.setTypeMetatable(type, std::move(metatable));
    }

    runtime::TablePtr BytecodeInterpreter::typeMetatable(runtime::ValueType type) const noexcept
    {
        return typeRegistry_.typeMetatable(type);
    }

    runtime::TablePtr BytecodeInterpreter::metatableFor(const runtime::Value& value) const noexcept
    {
        return typeRegistry_.metatableFor(value);
    }

    runtime::Value BytecodeInterpreter::getGlobal(const std::string& name) const
    {
        return globals_ ? globals_->rawGet(Value(name)) : Value::nil();
    }

    bool BytecodeInterpreter::setGlobal(const std::string& name, runtime::Value value)
    {
        return globals_ && globals_->rawSet(Value(name), std::move(value));
    }

    runtime::GarbageCollectionStats BytecodeInterpreter::collectGarbage()
    {
        if (isClosed_)
        {
            throw std::logic_error("Cannot collect garbage on a closed interpreter.");
        }
        if (isExecuting_ || isCollecting_)
        {
            throw std::logic_error(
                "Garbage collection is only allowed at an interpreter safepoint "
                "and cannot be called from a finalizer.");
        }

        isCollecting_ = true;
        struct CollectionFlagReset final
        {
            bool& flag;
            ~CollectionFlagReset() { flag = false; }
        } collectionFlagReset{ isCollecting_ };

        return heap_.collect([this](const runtime::Value& finalizer,
            const runtime::Value& object)
        {
            invokeFinalizer(finalizer, object);
        });
    }

    runtime::GarbageCollectionStats BytecodeInterpreter::close()
    {
        if (isClosed_)
        {
            return {};
        }
        if (isExecuting_ || isCollecting_)
        {
            throw std::logic_error(
                "Cannot close an interpreter while execution or collection is active.");
        }

        isCollecting_ = true;
        struct CollectionFlagReset final
        {
            bool& flag;
            ~CollectionFlagReset() { flag = false; }
        } collectionFlagReset{ isCollecting_ };

        runtime::GarbageCollectionStats stats = heap_.finalizeAll(
            [this](const runtime::Value& finalizer, const runtime::Value& object)
            {
                invokeFinalizer(finalizer, object);
            });

        globals_.reset();
        typeRegistry_.clear();
        isClosed_ = true;
        return stats;
    }

    bool BytecodeInterpreter::isClosed() const noexcept
    {
        return isClosed_;
    }

    void BytecodeInterpreter::invokeFinalizer(
        const runtime::Value& finalizer, const runtime::Value& object)
    {
        // Use the ordinary call path so callable tables and their __call chains
        // behave exactly like other calls. A non-callable, non-nil __gc value
        // becomes a finalizer error; the heap converts it into a warning.
        try
        {
            (void)invoke(finalizer, { object }, {});
        }
        catch (const VmException& exception)
        {
            // The collector converts this to a warning; finalizer errors do
            // not escape the collection cycle or replace program execution.
            throw std::runtime_error(exception.error.message);
        }
    }

    std::size_t BytecodeInterpreter::managedObjectCount() const noexcept
    {
        return heap_.objectCount();
    }

    ExecutionResult BytecodeInterpreter::execute(const compiler::BytecodeChunk& chunk,
        std::span<const runtime::Value> arguments)
    {
        ExecutionResult result;
        if (isClosed_)
        {
            result.error = RuntimeError{
                "Cannot execute bytecode on a closed interpreter.",
                {},
                {}
            };
            return result;
        }
        if (isExecuting_ || isCollecting_)
        {
            result.error = RuntimeError{
                "Reentrant execution on the same interpreter instance is not supported "
                "during execution or garbage collection.",
                {},
                callStack_
            };
            return result;
        }
        remainingInstructions_ = options_.instructionLimit;
        currentCallDepth_ = 0;
        callStack_.clear();

        const std::vector<compiler::BytecodeDiagnostic> diagnostics =
            compiler::BytecodeVerifier::verify(chunk);
        if (!diagnostics.empty())
        {
            const compiler::BytecodeDiagnostic& diagnostic = diagnostics.front();
            result.error = RuntimeError{
                "Bytecode verification failed: " + diagnostic.message,
                diagnostic.location,
                {}
            };
            return result;
        }

        auto rootPrototype = std::make_shared<FunctionPrototype>(chunk.mainFunction);
        rootPrototype->languageVersion = chunk.languageVersion;
        std::shared_ptr<Closure> root = heap_.make<Closure>();
        root->prototype = std::move(rootPrototype);
        root->upvalues.reserve(root->prototype->upvalues.size());

        for (const compiler::UpvalueDescriptor& descriptor : root->prototype->upvalues)
        {
            if (descriptor.name == "_ENV")
            {
                root->upvalues.push_back(makeClosedUpvalue(heap_, Value(globals_)));
            }
            else
            {
                root->upvalues.push_back(makeClosedUpvalue(heap_, Value::nil()));
            }
        }

        struct ExecutionFlagReset final
        {
            bool& flag;
            ~ExecutionFlagReset() { flag = false; }
        };

        isExecuting_ = true;
        const ExecutionFlagReset executionFlagReset{ isExecuting_ };
        try
        {
            result.values = executeClosure(root,
                std::vector<runtime::Value>(arguments.begin(), arguments.end()), {}, true);
        }
        catch (const VmException& exception)
        {
            result.error = exception.error;
        }
        catch (const std::exception& exception)
        {
            result.error = RuntimeError{ exception.what(), {}, callStack_ };
        }
        return result;
    }

    std::vector<runtime::Value> BytecodeInterpreter::invoke(
        const runtime::Value& callable, const std::vector<runtime::Value>& arguments,
        compiler::SourceLocation location)
    {
        // Resolve __call chains before entering the native/bytecode call path.
        // Each non-function table is prepended to the arguments as Lua's self
        // parameter. The limit prevents cyclic __call definitions from recursing
        // indefinitely before a real function is reached.
        Value target = callable;
        std::vector<Value> actualArguments = arguments;
        constexpr std::size_t MaximumCallMetamethodDepth = 200;
        std::size_t callMetamethodDepth = 0;

        while (!target.isClosure() && !target.isNativeFunction())
        {
            const runtime::TablePtr metatable = typeRegistry_.metatableFor(target);
            if (!metatable)
            {
                fail(callStack_, location, "Attempt to call a non-function value.");
            }

            const Value callHandler = metatable->rawGet(Value(std::string("__call")));
            if (callHandler.isNil())
            {
                fail(callStack_, location, "Attempt to call a non-function value.");
            }
            if (callMetamethodDepth >= MaximumCallMetamethodDepth)
            {
                fail(callStack_, location, "Metamethod chain too long while resolving __call.");
            }

            actualArguments.insert(actualArguments.begin(), target);
            target = callHandler;
            ++callMetamethodDepth;
        }

        if (runtime::NativeFunctionPtr native = target.asNativeFunction())
        {
            if (!native->callback)
            {
                fail(callStack_, location, "Attempt to call an empty native function.");
            }
            if (currentCallDepth_ >= options_.maximumCallDepth)
            {
                fail(callStack_, location, "Maximum call depth exceeded.");
            }
            ++currentCallDepth_;
            callStack_.push_back(native->name.empty() ? "<native>" : native->name);
            try
            {
                std::vector<runtime::Value> results = native->callback(actualArguments);
                callStack_.pop_back();
                --currentCallDepth_;
                return results;
            }
            catch (const VmException&)
            {
                callStack_.pop_back();
                --currentCallDepth_;
                throw;
            }
            catch (const std::exception& exception)
            {
                RuntimeError error{ exception.what(), location, callStack_ };
                callStack_.pop_back();
                --currentCallDepth_;
                throw VmException{ std::move(error) };
            }
            catch (...)
            {
                RuntimeError error{ "Native function raised an unknown exception.", location, callStack_ };
                callStack_.pop_back();
                --currentCallDepth_;
                throw VmException{ std::move(error) };
            }
        }

        if (runtime::ClosurePtr closure = target.asClosure())
        {
            return executeClosure(closure, actualArguments, location);
        }

        fail(callStack_, location, "Attempt to call a non-function value.");
    }

    std::vector<runtime::Value> BytecodeInterpreter::executeClosure(
        const runtime::ClosurePtr& closure, const std::vector<runtime::Value>& arguments,
        compiler::SourceLocation callLocation, bool mainChunk)
    {
        if (!closure || !closure->prototype)
        {
            fail(callStack_, callLocation, "Attempt to execute an invalid closure.");
        }
        if (currentCallDepth_ >= options_.maximumCallDepth)
        {
            fail(callStack_, callLocation, "Maximum call depth exceeded.");
        }

        ++currentCallDepth_;
        const FunctionPrototype& function = *closure->prototype;
        callStack_.push_back(function.debugName.empty() ? "<chunk>" : function.debugName);

        CallFrame frame;
        frame.closure = closure;
        frame.registers.resize(function.maxRegisterCount);

        if (function.parameterCount > frame.registers.size())
        {
            callStack_.pop_back();
            --currentCallDepth_;
            fail(callStack_, callLocation, "Function parameter count exceeds its register frame.");
        }

        const std::size_t parameterCount = function.parameterCount;
        for (std::size_t index = 0; index < parameterCount; ++index)
        {
            if (index < arguments.size())
            {
                frame.registers[index] = arguments[index];
            }
        }
        if (function.isVararg && arguments.size() > parameterCount)
        {
            frame.varargs.assign(arguments.begin() + static_cast<std::ptrdiff_t>(parameterCount),
                arguments.end());
        }
        frame.top = parameterCount;

        // The Stage 6 chunk-lowering contract reserves register zero for the
        // initial lexical _ENV on Lua 5.2+. It is a chunk-entry value, not a
        // declared function parameter, so it must not consume a vararg.
        if (mainChunk && runtime::isAtLeast(function.languageVersion, LuaVersion::Lua52)
            && !frame.registers.empty())
        {
            frame.registers[0] = Value(globals_);
            frame.top = std::max<std::size_t>(frame.top, 1U);
        }

        const auto makeError = [&](SourceLocation location, std::string message)
        {
            fail(callStack_, location, std::move(message));
        };

        const auto registerAt = [&](const Operand& operand, SourceLocation location, const char* name)
        {
            return registerOperand(operand, callStack_, location, name);
        };

        const auto readReg = [&](RegisterIndex index, SourceLocation location)
        {
            return readRegister(frame, index, callStack_, location);
        };

        const auto writeReg = [&](RegisterIndex index, Value value, SourceLocation location)
        {
            writeRegister(frame, index, std::move(value), callStack_, location);
        };

        const auto getUpvalue = [&](compiler::UpvalueIndex index, SourceLocation location)
            -> std::shared_ptr<UpvalueCell>
        {
            if (index >= closure->upvalues.size() || !closure->upvalues[index])
            {
                makeError(location, "Bytecode upvalue index is outside the closure.");
            }
            return closure->upvalues[index];
        };

        const auto closeUpvalueAt = [&](RegisterIndex index)
        {
            const auto iterator = frame.openUpvalues.find(index);
            if (iterator != frame.openUpvalues.end())
            {
                iterator->second->close();
                frame.openUpvalues.erase(iterator);
            }
        };

        const auto isCallableValue = [this](Value candidate)
        {
            constexpr std::size_t MaximumCallMetamethodDepth = 200;
            for (std::size_t depth = 0; depth < MaximumCallMetamethodDepth; ++depth)
            {
                if (candidate.isClosure() || candidate.isNativeFunction())
                {
                    return true;
                }
                const runtime::TablePtr metatable = typeRegistry_.metatableFor(candidate);
                if (!metatable)
                {
                    return false;
                }
                candidate = metatable->rawGet(Value(std::string("__call")));
                if (candidate.isNil())
                {
                    return false;
                }
            }
            return false;
        };

        const auto closeFrom = [&](RegisterIndex first, const Value& errorValue,
                                   SourceLocation location, auto&& invokeReference)
        {
            // Detach captured locals first so a throwing close method cannot leave
            // an open upvalue pointing into a frame that is about to be destroyed.
            for (auto iterator = frame.openUpvalues.begin(); iterator != frame.openUpvalues.end();)
            {
                if (iterator->first >= first)
                {
                    iterator->second->close();
                    iterator = frame.openUpvalues.erase(iterator);
                }
                else
                {
                    ++iterator;
                }
            }

            // Run every close method in reverse registration order. A failure from
            // one __close must not prevent the remaining values from being closed.
            std::optional<VmException> closeError;
            Value activeError = errorValue;
            for (std::size_t cursor = frame.toBeClosed.size(); cursor > 0; --cursor)
            {
                const RegisterIndex registerIndex = frame.toBeClosed[cursor - 1U];
                if (registerIndex < first)
                {
                    continue;
                }
                frame.toBeClosed.erase(frame.toBeClosed.begin() + static_cast<std::ptrdiff_t>(cursor - 1U));
                try
                {
                    const Value closingValue = readReg(registerIndex, location);
                    if (closingValue.isNil())
                    {
                        continue;
                    }
                    const runtime::TablePtr metatable = typeRegistry_.metatableFor(closingValue);
                    if (!metatable)
                    {
                        makeError(location, "To-be-closed value lost its __close metamethod.");
                    }
                    const Value closeMethod = metatable->rawGet(Value(std::string("__close")));
                    if (!isCallableValue(closeMethod))
                    {
                        makeError(location, "The __close metamethod is not callable.");
                    }
                    std::vector<Value> closeArguments{ closingValue, activeError };
                    (void)invokeReference(closeMethod, closeArguments, location);
                }
                catch (const VmException& exception)
                {
                    if (!closeError.has_value())
                    {
                        closeError = exception;
                    }
                    if (activeError.isNil())
                    {
                        activeError = Value(exception.error.message);
                    }
                }
                catch (const std::exception& exception)
                {
                    if (!closeError.has_value())
                    {
                        closeError = VmException{ RuntimeError{ exception.what(), location, callStack_ } };
                    }
                    if (activeError.isNil())
                    {
                        activeError = Value(exception.what());
                    }
                }
            }

            if (closeError.has_value())
            {
                throw *closeError;
            }
        };

        const auto getConstant = [&](compiler::ConstantIndex index, SourceLocation location)
        {
            if (index >= function.constants.size())
            {
                makeError(location, "Bytecode constant index is outside the function pool.");
            }
            return constantValue(function.constants[index], function.languageVersion,
                callStack_, location);
        };

        const auto adjustResults = [&](RegisterIndex destination, std::int64_t resultCount,
                                       const std::vector<Value>& values, SourceLocation location)
        {
            if (resultCount < -1)
            {
                makeError(location, "Invalid result count in CALL instruction.");
            }
            const std::size_t count = resultCount == -1
                ? values.size()
                : static_cast<std::size_t>(resultCount);
            if (static_cast<std::size_t>(destination) + count > frame.registers.size())
            {
                makeError(location, "Call results exceed the current register frame.");
            }
            for (std::size_t index = 0; index < count; ++index)
            {
                frame.registers[destination + index] = index < values.size()
                    ? values[index] : Value::nil();
            }
            frame.top = static_cast<std::size_t>(destination) + count;
        };

        try
        {
            while (frame.pc < function.instructions.size())
            {
                if (options_.instructionLimit != 0)
                {
                    if (remainingInstructions_ == 0)
                    {
                        makeError(function.instructions[frame.pc].location,
                            "Instruction execution limit exceeded.");
                    }
                    --remainingInstructions_;
                }

                const Instruction& instruction = function.instructions[frame.pc];
                const SourceLocation location = instruction.location;
                ++frame.pc;

                const runtime::MetamethodDispatcher metamethods(
                    function.languageVersion, 200, &typeRegistry_);
                const runtime::MetamethodDispatcher::Invoker invokeMetamethod =
                    [this, location](const Value& callable, const std::vector<Value>& values)
                    {
                        return invoke(callable, values, location);
                    };
                const auto getIndex = [&](const Value& object, const Value& key) -> Value
                {
                    try
                    {
                        return metamethods.get(object, key, invokeMetamethod);
                    }
                    catch (const std::runtime_error& error)
                    {
                        makeError(location, error.what());
                    }
                    return Value::nil();
                };
                const auto setIndex = [&](const Value& object, const Value& key, Value value)
                {
                    try
                    {
                        metamethods.set(object, key, std::move(value), invokeMetamethod);
                    }
                    catch (const std::runtime_error& error)
                    {
                        makeError(location, error.what());
                    }
                };

                switch (instruction.opcode)
                {
                    case Opcode::Nop:
                        break;

                    case Opcode::LoadNil:
                    {
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        const std::int64_t count = immediateOperand(instruction.b, callStack_, location, "B");
                        if (count < 0 || static_cast<std::size_t>(destination) + static_cast<std::size_t>(count)
                            > frame.registers.size())
                        {
                            makeError(location, "Invalid LOADNIL register range.");
                        }
                        for (std::int64_t index = 0; index < count; ++index)
                        {
                            frame.registers[destination + static_cast<RegisterIndex>(index)] = Value::nil();
                        }
                        frame.top = std::max(frame.top, static_cast<std::size_t>(destination) + static_cast<std::size_t>(count));
                        break;
                    }

                    case Opcode::LoadBoolean:
                    {
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        const std::int64_t value = immediateOperand(instruction.b, callStack_, location, "B");
                        if (value != 0 && value != 1)
                        {
                            makeError(location, "LOADBOOLEAN expects an immediate value of zero or one.");
                        }
                        writeReg(destination, Value(value == 1), location);
                        break;
                    }

                    case Opcode::LoadConstant:
                    {
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        const compiler::ConstantIndex index = constantOperand(instruction.b, callStack_, location, "B");
                        writeReg(destination, getConstant(index, location), location);
                        break;
                    }

                    case Opcode::Move:
                    {
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        const RegisterIndex source = registerAt(instruction.b, location, "B");
                        writeReg(destination, readReg(source, location), location);
                        break;
                    }

                    case Opcode::MoveRange:
                    {
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        const RegisterIndex source = registerAt(instruction.b, location, "B");
                        const std::int64_t countOperand = immediateOperand(instruction.c, callStack_, location, "C");
                        if (countOperand < -1)
                        {
                            makeError(location, "Invalid MOVRANGE count.");
                        }
                        const std::size_t count = countOperand == -1
                            ? (frame.top >= source ? frame.top - source : 0U)
                            : static_cast<std::size_t>(countOperand);
                        if (static_cast<std::size_t>(source) + count > frame.registers.size()
                            || static_cast<std::size_t>(destination) + count > frame.registers.size())
                        {
                            makeError(location, "MOVRANGE exceeds the current register frame.");
                        }
                        std::vector<Value> temporary;
                        temporary.reserve(count);
                        for (std::size_t index = 0; index < count; ++index)
                        {
                            temporary.push_back(frame.registers[source + index]);
                        }
                        for (std::size_t index = 0; index < count; ++index)
                        {
                            frame.registers[destination + index] = std::move(temporary[index]);
                        }
                        frame.top = static_cast<std::size_t>(destination) + count;
                        break;
                    }

                    case Opcode::GetUpvalue:
                    {
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        const compiler::UpvalueIndex index = upvalueOperand(instruction.b, callStack_, location, "B");
                        writeReg(destination, getUpvalue(index, location)->read(), location);
                        break;
                    }

                    case Opcode::SetUpvalue:
                    {
                        const compiler::UpvalueIndex index = upvalueOperand(instruction.a, callStack_, location, "A");
                        const RegisterIndex source = registerAt(instruction.b, location, "B");
                        getUpvalue(index, location)->write(readReg(source, location));
                        break;
                    }

                    case Opcode::GetGlobal:
                    {
                        if (runtime::isAtLeast(function.languageVersion, LuaVersion::Lua52))
                            makeError(location, "GETGLOBAL is reserved for Lua 5.0-5.1; use the lexical _ENV value.");
                        const compiler::ConstantIndex nameIndex = constantOperand(instruction.b, callStack_, location, "B");
                        const Value name = getConstant(nameIndex, location);
                        const std::string* text = std::get_if<std::string>(&name.storage());
                        if (text == nullptr)
                        {
                            makeError(location, "GLOBAL name constant must be a string.");
                        }
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        writeReg(destination, getIndex(Value(globals_), name), location);
                        break;
                    }

                    case Opcode::SetGlobal:
                    {
                        if (runtime::isAtLeast(function.languageVersion, LuaVersion::Lua52))
                            makeError(location, "SETGLOBAL is reserved for Lua 5.0-5.1; use the lexical _ENV value.");
                        const compiler::ConstantIndex nameIndex = constantOperand(instruction.a, callStack_, location, "A");
                        const Value name = getConstant(nameIndex, location);
                        const std::string* text = std::get_if<std::string>(&name.storage());
                        if (text == nullptr)
                        {
                            makeError(location, "GLOBAL name constant must be a string.");
                        }
                        const RegisterIndex source = registerAt(instruction.b, location, "B");
                        setIndex(Value(globals_), name, readReg(source, location));
                        break;
                    }

                    case Opcode::GetTable:
                    {
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        const Value object = readReg(registerAt(instruction.b, location, "B"), location);
                        const Value key = readReg(registerAt(instruction.c, location, "C"), location);
                        writeReg(destination, getIndex(object, key), location);
                        break;
                    }

                    case Opcode::SetTable:
                    {
                        const Value object = readReg(registerAt(instruction.a, location, "A"), location);
                        const Value key = readReg(registerAt(instruction.b, location, "B"), location);
                        const Value value = readReg(registerAt(instruction.c, location, "C"), location);
                        setIndex(object, key, value);
                        break;
                    }

                    case Opcode::GetField:
                    {
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        const Value object = readReg(registerAt(instruction.b, location, "B"), location);
                        const Value key = getConstant(constantOperand(instruction.c, callStack_, location, "C"), location);
                        writeReg(destination, getIndex(object, key), location);
                        break;
                    }

                    case Opcode::SetField:
                    {
                        const Value object = readReg(registerAt(instruction.a, location, "A"), location);
                        const Value key = getConstant(constantOperand(instruction.b, callStack_, location, "B"), location);
                        const Value value = readReg(registerAt(instruction.c, location, "C"), location);
                        setIndex(object, key, value);
                        break;
                    }

                    case Opcode::NewTable:
                    {
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        writeReg(destination, Value(heap_.make<Table>()), location);
                        break;
                    }

                    case Opcode::Self:
                    {
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        const Value receiver = readReg(registerAt(instruction.b, location, "B"), location);
                        const Value key = getConstant(constantOperand(instruction.c, callStack_, location, "C"), location);
                        if (static_cast<std::size_t>(destination) + 1U >= frame.registers.size())
                            makeError(location, "SELF receiver register exceeds the frame.");
                        frame.registers[destination] = getIndex(receiver, key);
                        frame.registers[destination + 1U] = receiver;
                        frame.top = std::max(frame.top, static_cast<std::size_t>(destination) + 2U);
                        break;
                    }

                    case Opcode::Add:
                    case Opcode::Subtract:
                    case Opcode::Multiply:
                    case Opcode::Divide:
                    case Opcode::FloorDivide:
                    case Opcode::Modulo:
                    case Opcode::Power:
                    case Opcode::BitwiseAnd:
                    case Opcode::BitwiseOr:
                    case Opcode::BitwiseXor:
                    case Opcode::ShiftLeft:
                    case Opcode::ShiftRight:
                    {
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        const Value left = readReg(registerAt(instruction.b, location, "B"), location);
                        const Value right = readReg(registerAt(instruction.c, location, "C"), location);
                        const bool bitwise = instruction.opcode == Opcode::BitwiseAnd
                            || instruction.opcode == Opcode::BitwiseOr
                            || instruction.opcode == Opcode::BitwiseXor
                            || instruction.opcode == Opcode::ShiftLeft
                            || instruction.opcode == Opcode::ShiftRight;
                        const auto integerConvertible = [](const Value& value)
                        {
                            if (value.isInteger()) return true;
                            const double* number = std::get_if<double>(&value.storage());
                            return number != nullptr && std::isfinite(*number)
                                && std::trunc(*number) == *number
                                && *number >= static_cast<double>(std::numeric_limits<std::int64_t>::min())
                                && *number < -static_cast<double>(std::numeric_limits<std::int64_t>::min());
                        };
                        const bool primitiveOperands = left.isNumber() && right.isNumber()
                            && (!bitwise || (integerConvertible(left) && integerConvertible(right)));

                        if (bitwise && !runtime::isAtLeast(function.languageVersion, LuaVersion::Lua53))
                        {
                            makeError(location, "Bitwise operation is unavailable in this Lua version.");
                        }
                        if (instruction.opcode == Opcode::FloorDivide
                            && !runtime::isAtLeast(function.languageVersion, LuaVersion::Lua53))
                        {
                            makeError(location, "Floor division is unavailable in this Lua version.");
                        }

                        Value output;
                        if (!primitiveOperands)
                        {
                            std::string_view event;
                            switch (instruction.opcode)
                            {
                                case Opcode::Add: event = "add"; break;
                                case Opcode::Subtract: event = "sub"; break;
                                case Opcode::Multiply: event = "mul"; break;
                                case Opcode::Divide: event = "div"; break;
                                case Opcode::FloorDivide: event = "idiv"; break;
                                case Opcode::Modulo: event = "mod"; break;
                                case Opcode::Power: event = "pow"; break;
                                case Opcode::BitwiseAnd: event = "band"; break;
                                case Opcode::BitwiseOr: event = "bor"; break;
                                case Opcode::BitwiseXor: event = "bxor"; break;
                                case Opcode::ShiftLeft: event = "shl"; break;
                                case Opcode::ShiftRight: event = "shr"; break;
                                default: break;
                            }
                            const std::optional<Value> metamethodResult =
                                metamethods.tryBinary(event, left, right, invokeMetamethod);
                            if (!metamethodResult.has_value())
                            {
                                makeError(location, "Arithmetic operation requires compatible numeric operands or a matching metamethod.");
                            }
                            output = *metamethodResult;
                        }
                        else
                        {
                            const bool integerMode = isIntegerMode(function.languageVersion, left, right);
                            switch (instruction.opcode)
                            {
                                case Opcode::Add:
                                    output = integerMode
                                        ? Value(wrapAdd(std::get<std::int64_t>(left.storage()), std::get<std::int64_t>(right.storage())))
                                        : Value(numericValue(left, callStack_, location) + numericValue(right, callStack_, location));
                                    break;
                                case Opcode::Subtract:
                                    output = integerMode
                                        ? Value(wrapSubtract(std::get<std::int64_t>(left.storage()), std::get<std::int64_t>(right.storage())))
                                        : Value(numericValue(left, callStack_, location) - numericValue(right, callStack_, location));
                                    break;
                                case Opcode::Multiply:
                                    output = integerMode
                                        ? Value(wrapMultiply(std::get<std::int64_t>(left.storage()), std::get<std::int64_t>(right.storage())))
                                        : Value(numericValue(left, callStack_, location) * numericValue(right, callStack_, location));
                                    break;
                                case Opcode::Divide:
                                    output = Value(numericValue(left, callStack_, location) / numericValue(right, callStack_, location));
                                    break;
                                case Opcode::FloorDivide:
                                {
                                    if (integerMode)
                                    {
                                        const std::int64_t a = std::get<std::int64_t>(left.storage());
                                        const std::int64_t b = std::get<std::int64_t>(right.storage());
                                        if (b == 0) makeError(location, "Integer division by zero.");
                                        if (a == std::numeric_limits<std::int64_t>::min() && b == -1)
                                        {
                                            output = Value(std::numeric_limits<std::int64_t>::min());
                                        }
                                        else
                                        {
                                            std::int64_t quotient = a / b;
                                            const std::int64_t remainder = a % b;
                                            if (remainder != 0 && ((remainder < 0) != (b < 0))) --quotient;
                                            output = Value(quotient);
                                        }
                                    }
                                    else
                                    {
                                        output = Value(std::floor(numericValue(left, callStack_, location)
                                            / numericValue(right, callStack_, location)));
                                    }
                                    break;
                                }
                                case Opcode::Modulo:
                                {
                                    if (integerMode)
                                    {
                                        const std::int64_t a = std::get<std::int64_t>(left.storage());
                                        const std::int64_t b = std::get<std::int64_t>(right.storage());
                                        if (b == 0) makeError(location, "Integer modulo by zero.");
                                        if (a == std::numeric_limits<std::int64_t>::min() && b == -1)
                                        {
                                            output = Value(std::int64_t{ 0 });
                                        }
                                        else
                                        {
                                            std::int64_t remainder = a % b;
                                            if (remainder != 0 && ((remainder < 0) != (b < 0))) remainder += b;
                                            output = Value(remainder);
                                        }
                                    }
                                    else
                                    {
                                        const double a = numericValue(left, callStack_, location);
                                        const double b = numericValue(right, callStack_, location);
                                        double remainder = std::fmod(a, b);
                                        if (remainder != 0.0 && ((remainder < 0.0) != (b < 0.0))) remainder += b;
                                        output = Value(remainder);
                                    }
                                    break;
                                }
                                case Opcode::Power:
                                    output = Value(std::pow(numericValue(left, callStack_, location),
                                        numericValue(right, callStack_, location)));
                                    break;
                                case Opcode::BitwiseAnd:
                                case Opcode::BitwiseOr:
                                case Opcode::BitwiseXor:
                                case Opcode::ShiftLeft:
                                case Opcode::ShiftRight:
                                {
                                    const std::int64_t a = integerValue(left, callStack_, location);
                                    const std::int64_t b = integerValue(right, callStack_, location);
                                    const std::uint64_t ua = std::bit_cast<std::uint64_t>(a);
                                    const std::uint64_t ub = std::bit_cast<std::uint64_t>(b);
                                    if (instruction.opcode == Opcode::BitwiseAnd) output = Value(std::bit_cast<std::int64_t>(ua & ub));
                                    else if (instruction.opcode == Opcode::BitwiseOr) output = Value(std::bit_cast<std::int64_t>(ua | ub));
                                    else if (instruction.opcode == Opcode::BitwiseXor) output = Value(std::bit_cast<std::int64_t>(ua ^ ub));
                                    else
                                    {
                                        const bool leftShift = instruction.opcode == Opcode::ShiftLeft;
                                        const std::uint64_t shift = b < 0
                                            ? static_cast<std::uint64_t>(-(b + 1)) + 1U
                                            : static_cast<std::uint64_t>(b);
                                        const bool effectiveLeft = b < 0 ? !leftShift : leftShift;
                                        if (shift >= 64U)
                                        {
                                            output = Value(std::int64_t{ 0 });
                                        }
                                        else if (effectiveLeft)
                                        {
                                            output = Value(std::bit_cast<std::int64_t>(ua << shift));
                                        }
                                        else
                                        {
                                            output = Value(std::bit_cast<std::int64_t>(ua >> shift));
                                        }
                                    }
                                    break;
                                }
                                default:
                                    makeError(location, "Unsupported arithmetic opcode.");
                            }
                        }
                        writeReg(destination, std::move(output), location);
                        break;
                    }

                    case Opcode::Negate:
                    {
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        const Value source = readReg(registerAt(instruction.b, location, "B"), location);
                        if (source.isNumber())
                        {
                            if (runtime::isAtLeast(function.languageVersion, LuaVersion::Lua53) && source.isInteger())
                            {
                                const std::int64_t integer = std::get<std::int64_t>(source.storage());
                                writeReg(destination, Value(wrapSubtract(0, integer)), location);
                            }
                            else
                            {
                                writeReg(destination, Value(-numericValue(source, callStack_, location)), location);
                            }
                        }
                        else
                        {
                            const std::optional<Value> result =
                                metamethods.tryUnary("unm", source, invokeMetamethod);
                            if (!result.has_value())
                                makeError(location, "Unary minus requires a number or a __unm metamethod.");
                            writeReg(destination, *result, location);
                        }
                        break;
                    }

                    case Opcode::LogicalNot:
                    {
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        const Value source = readReg(registerAt(instruction.b, location, "B"), location);
                        writeReg(destination, Value(!runtime::isTruthy(source)), location);
                        break;
                    }

                    case Opcode::BitwiseNot:
                    {
                        if (!runtime::isAtLeast(function.languageVersion, LuaVersion::Lua53))
                            makeError(location, "Bitwise NOT is unavailable in this Lua version.");
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        const Value operand = readReg(registerAt(instruction.b, location, "B"), location);
                        if (operand.isInteger())
                        {
                            const std::int64_t source = std::get<std::int64_t>(operand.storage());
                            writeReg(destination, Value(std::bit_cast<std::int64_t>(~std::bit_cast<std::uint64_t>(source))), location);
                        }
                        else if (operand.isFloat())
                        {
                            const double number = std::get<double>(operand.storage());
                            if (std::isfinite(number) && std::trunc(number) == number
                                && number >= static_cast<double>(std::numeric_limits<std::int64_t>::min())
                                && number < -static_cast<double>(std::numeric_limits<std::int64_t>::min()))
                            {
                                const std::int64_t source = static_cast<std::int64_t>(number);
                                writeReg(destination, Value(std::bit_cast<std::int64_t>(~std::bit_cast<std::uint64_t>(source))), location);
                            }
                            else
                            {
                                const std::optional<Value> result =
                                    metamethods.tryUnary("bnot", operand, invokeMetamethod);
                                if (!result.has_value())
                                    makeError(location, "Bitwise NOT requires an integer-convertible operand or a __bnot metamethod.");
                                writeReg(destination, *result, location);
                            }
                        }
                        else
                        {
                            const std::optional<Value> result =
                                metamethods.tryUnary("bnot", operand, invokeMetamethod);
                            if (!result.has_value())
                                makeError(location, "Bitwise NOT requires an integer-convertible operand or a __bnot metamethod.");
                            writeReg(destination, *result, location);
                        }
                        break;
                    }

                    case Opcode::Length:
                    {
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        const Value source = readReg(registerAt(instruction.b, location, "B"), location);
                        if (const std::string* text = std::get_if<std::string>(&source.storage()))
                        {
                            writeReg(destination, Value(static_cast<std::int64_t>(text->size())), location);
                        }
                        else
                        {
                            const std::optional<Value> metamethodResult =
                                metamethods.tryLength(source, invokeMetamethod);
                            if (metamethodResult.has_value())
                            {
                                writeReg(destination, *metamethodResult, location);
                            }
                            else if (runtime::TablePtr table = source.asTable())
                            {
                                writeReg(destination, Value(static_cast<std::int64_t>(table->rawLength())), location);
                            }
                            else
                            {
                                makeError(location, "Length operator requires a string, table, or applicable __len metamethod.");
                            }
                        }
                        break;
                    }

                    case Opcode::Concatenate:
                    {
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        const RegisterIndex first = registerAt(instruction.b, location, "B");
                        const RegisterIndex last = registerAt(instruction.c, location, "C");
                        if (first > last || last >= frame.registers.size())
                            makeError(location, "Invalid CONCAT register range.");

                        // Concatenation is right-associative in Lua. Reduce the
                        // register range from right to left so metamethod calls
                        // preserve the source-language grouping.
                        Value output = readReg(last, location);
                        for (RegisterIndex index = last; index > first; --index)
                        {
                            const Value left = readReg(index - 1U, location);
                            const bool leftPrimitive = left.isString() || left.isNumber();
                            const bool rightPrimitive = output.isString() || output.isNumber();
                            if (leftPrimitive && rightPrimitive)
                            {
                                output = Value(concatenateValue(left, callStack_, location)
                                    + concatenateValue(output, callStack_, location));
                            }
                            else
                            {
                                const std::optional<Value> result =
                                    metamethods.tryBinary("concat", left, output, invokeMetamethod);
                                if (!result.has_value())
                                    makeError(location, "Concatenation requires strings, numbers, or a __concat metamethod.");
                                output = *result;
                            }
                        }
                        writeReg(destination, std::move(output), location);
                        break;
                    }

                    case Opcode::Equal:
                    case Opcode::NotEqual:
                    case Opcode::Less:
                    case Opcode::LessEqual:
                    case Opcode::Greater:
                    case Opcode::GreaterEqual:
                    {
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        const Value left = readReg(registerAt(instruction.b, location, "B"), location);
                        const Value right = readReg(registerAt(instruction.c, location, "C"), location);
                        bool comparison = false;

                        if (instruction.opcode == Opcode::Equal || instruction.opcode == Opcode::NotEqual)
                        {
                            comparison = runtime::valueEquals(left, right);
                            if (!comparison)
                            {
                                const std::optional<bool> metamethodResult =
                                    metamethods.tryEqual(left, right, invokeMetamethod);
                                if (metamethodResult.has_value()) comparison = *metamethodResult;
                            }
                            if (instruction.opcode == Opcode::NotEqual) comparison = !comparison;
                        }
                        else if ((left.isNumber() && right.isNumber())
                            || (left.isString() && right.isString()))
                        {
                            const std::optional<int> order = compareValues(left, right, callStack_, location);
                            if (order.has_value())
                            {
                                if (instruction.opcode == Opcode::Less) comparison = *order < 0;
                                else if (instruction.opcode == Opcode::LessEqual) comparison = *order <= 0;
                                else if (instruction.opcode == Opcode::Greater) comparison = *order > 0;
                                else comparison = *order >= 0;
                            }
                        }
                        else
                        {
                            std::optional<bool> metamethodResult;
                            if (instruction.opcode == Opcode::Less)
                            {
                                metamethodResult = metamethods.tryLess(left, right, invokeMetamethod);
                            }
                            else if (instruction.opcode == Opcode::Greater)
                            {
                                metamethodResult = metamethods.tryLess(right, left, invokeMetamethod);
                            }
                            else if (instruction.opcode == Opcode::LessEqual)
                            {
                                metamethodResult = metamethods.tryLessEqual(left, right, invokeMetamethod);
                            }
                            else
                            {
                                metamethodResult = metamethods.tryLessEqual(right, left, invokeMetamethod);
                            }

                            if (!metamethodResult.has_value())
                                makeError(location, "Values are not order-comparable and have no matching comparison metamethod.");
                            comparison = *metamethodResult;
                        }

                        writeReg(destination, Value(comparison), location);
                        break;
                    }

                    case Opcode::Jump:
                    case Opcode::JumpIfFalse:
                    case Opcode::JumpIfTrue:
                    {
                        bool shouldJump = true;
                        std::int32_t offset = 0;
                        if (instruction.opcode == Opcode::Jump)
                        {
                            offset = jumpOperand(instruction.a, callStack_, location, "A");
                        }
                        else
                        {
                            const Value condition = readReg(registerAt(instruction.a, location, "A"), location);
                            const bool truth = runtime::isTruthy(condition);
                            shouldJump = instruction.opcode == Opcode::JumpIfTrue ? truth : !truth;
                            offset = jumpOperand(instruction.b, callStack_, location, "B");
                        }
                        if (shouldJump)
                        {
                            const std::int64_t target = static_cast<std::int64_t>(frame.pc) + offset;
                            if (target < 0 || static_cast<std::uint64_t>(target) > function.instructions.size())
                                makeError(location, "Jump target is outside the function.");
                            frame.pc = static_cast<std::size_t>(target);
                        }
                        break;
                    }

                    case Opcode::Call:
                    case Opcode::TailCall:
                    {
                        const RegisterIndex base = registerAt(instruction.a, location, "A");
                        const std::int64_t argumentCountOperand = immediateOperand(instruction.b, callStack_, location, "B");
                        if (argumentCountOperand < -1) makeError(location, "Invalid call argument count.");
                        const std::size_t argumentStart = static_cast<std::size_t>(base) + 1U;
                        const std::size_t argumentCount = argumentCountOperand == -1
                            ? (frame.top >= argumentStart ? frame.top - argumentStart : 0U)
                            : static_cast<std::size_t>(argumentCountOperand);
                        if (argumentStart + argumentCount > frame.registers.size())
                            makeError(location, "Call arguments exceed the current register frame.");
                        std::vector<Value> callArguments;
                        callArguments.reserve(argumentCount);
                        for (std::size_t index = 0; index < argumentCount; ++index)
                            callArguments.push_back(frame.registers[argumentStart + index]);
                        const Value callable = readReg(base, location);

                        if (instruction.opcode == Opcode::TailCall)
                        {
                            closeFrom(0, Value::nil(), location, [this](const Value& target,
                                const std::vector<Value>& values, SourceLocation callSite)
                            {
                                return invoke(target, values, callSite);
                            });
                            std::vector<Value> values = invoke(callable, callArguments, location);
                            callStack_.pop_back();
                            --currentCallDepth_;
                            return values;
                        }

                        const std::int64_t resultCount = immediateOperand(instruction.c, callStack_, location, "C");
                        const std::vector<Value> values = invoke(callable, callArguments, location);
                        adjustResults(base, resultCount, values, location);
                        break;
                    }

                    case Opcode::Return:
                    {
                        const RegisterIndex first = registerAt(instruction.a, location, "A");
                        const std::int64_t countOperand = immediateOperand(instruction.b, callStack_, location, "B");
                        if (countOperand < -1) makeError(location, "Invalid return value count.");
                        const std::size_t count = countOperand == -1
                            ? (frame.top >= first ? frame.top - first : 0U)
                            : static_cast<std::size_t>(countOperand);
                        if (static_cast<std::size_t>(first) + count > frame.registers.size())
                            makeError(location, "Return value range exceeds the current frame.");
                        std::vector<Value> values;
                        values.reserve(count);
                        for (std::size_t index = 0; index < count; ++index)
                            values.push_back(frame.registers[first + index]);
                        closeFrom(0, Value::nil(), location, [this](const Value& target,
                            const std::vector<Value>& closeArguments, SourceLocation callSite)
                        {
                            return invoke(target, closeArguments, callSite);
                        });
                        callStack_.pop_back();
                        --currentCallDepth_;
                        return values;
                    }

                    case Opcode::Vararg:
                    {
                        if (!function.isVararg) makeError(location, "VARARG used in a non-variadic function.");
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        const std::int64_t countOperand = immediateOperand(instruction.b, callStack_, location, "B");
                        if (countOperand < -1) makeError(location, "Invalid VARARG result count.");
                        const std::size_t count = countOperand == -1
                            ? frame.varargs.size() : static_cast<std::size_t>(countOperand);
                        if (static_cast<std::size_t>(destination) + count > frame.registers.size())
                            makeError(location, "VARARG result range exceeds the current frame.");
                        for (std::size_t index = 0; index < count; ++index)
                        {
                            frame.registers[destination + index] = index < frame.varargs.size()
                                ? frame.varargs[index] : Value::nil();
                        }
                        frame.top = static_cast<std::size_t>(destination) + count;
                        break;
                    }

                    case Opcode::VarargCount:
                    {
                        if (!function.isVararg) makeError(location, "VARARGCOUNT used in a non-variadic function.");
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        writeReg(destination, Value(static_cast<std::int64_t>(frame.varargs.size())), location);
                        break;
                    }

                    case Opcode::Closure:
                    {
                        const RegisterIndex destination = registerAt(instruction.a, location, "A");
                        const compiler::FunctionIndex childIndex =
                            operandAs<compiler::FunctionOperand>(instruction.b, callStack_, location, "B").index;
                        if (childIndex >= function.nestedFunctions.size())
                            makeError(location, "Nested function index is outside the prototype list.");
                        const FunctionPrototype& childPrototype = function.nestedFunctions[childIndex];
                        std::shared_ptr<Closure> child = heap_.make<Closure>();
                        child->prototype = std::make_shared<FunctionPrototype>(childPrototype);
                        child->upvalues.reserve(childPrototype.upvalues.size());
                        for (const compiler::UpvalueDescriptor& descriptor : childPrototype.upvalues)
                        {
                            if (descriptor.isLocal)
                            {
                                if (descriptor.index >= frame.registers.size())
                                    makeError(location, "Closure captures a register outside the parent frame.");
                                const RegisterIndex captureIndex = descriptor.index;
                                auto iterator = frame.openUpvalues.find(captureIndex);
                                if (iterator == frame.openUpvalues.end())
                                {
                                    std::shared_ptr<UpvalueCell> cell = heap_.make<UpvalueCell>();
                                    cell->openValue = &frame.registers[captureIndex];
                                    frame.openUpvalues.emplace(captureIndex, cell);
                                    child->upvalues.push_back(std::move(cell));
                                }
                                else
                                {
                                    child->upvalues.push_back(iterator->second);
                                }
                            }
                            else
                            {
                                if (descriptor.index >= closure->upvalues.size())
                                    makeError(location, "Closure captures an unavailable parent upvalue.");
                                child->upvalues.push_back(closure->upvalues[descriptor.index]);
                            }
                        }
                        writeReg(destination, Value(std::move(child)), location);
                        break;
                    }

                    case Opcode::NumericForPrepare:
                    {
                        const RegisterIndex base = registerAt(instruction.a, location, "A");
                        const RegisterIndex result = registerAt(instruction.b, location, "B");
                        if (static_cast<std::size_t>(base) + 3U >= frame.registers.size())
                            makeError(location, "Numeric-for control registers exceed the frame.");
                        const Value start = frame.registers[base];
                        const Value limit = frame.registers[base + 1U];
                        const Value step = frame.registers[base + 2U];
                        const bool integerMode = runtime::isAtLeast(function.languageVersion, LuaVersion::Lua53)
                            && start.isInteger() && limit.isInteger() && step.isInteger();
                        bool continueLoop = false;
                        if (integerMode)
                        {
                            const std::int64_t startInteger = std::get<std::int64_t>(start.storage());
                            const std::int64_t limitInteger = std::get<std::int64_t>(limit.storage());
                            const std::int64_t stepInteger = std::get<std::int64_t>(step.storage());
                            continueLoop = stepInteger >= 0
                                ? startInteger <= limitInteger : startInteger >= limitInteger;
                        }
                        else
                        {
                            const double startNumber = numericValue(start, callStack_, location);
                            const double limitNumber = numericValue(limit, callStack_, location);
                            const double stepNumber = numericValue(step, callStack_, location);
                            continueLoop = stepNumber >= 0.0
                                ? startNumber <= limitNumber : startNumber >= limitNumber;
                        }
                        frame.registers[base + 3U] = start;
                        writeReg(result, Value(continueLoop), location);
                        break;
                    }

                    case Opcode::NumericForLoop:
                    {
                        const RegisterIndex base = registerAt(instruction.a, location, "A");
                        const RegisterIndex result = registerAt(instruction.b, location, "B");
                        if (static_cast<std::size_t>(base) + 3U >= frame.registers.size())
                            makeError(location, "Numeric-for control registers exceed the frame.");
                        closeUpvalueAt(base + 3U);
                        const Value indexValue = frame.registers[base];
                        const Value limitValue = frame.registers[base + 1U];
                        const Value stepValue = frame.registers[base + 2U];
                        Value nextIndex;
                        if (runtime::isAtLeast(function.languageVersion, LuaVersion::Lua53)
                            && indexValue.isInteger() && limitValue.isInteger() && stepValue.isInteger())
                        {
                            const std::int64_t index = std::get<std::int64_t>(indexValue.storage());
                            const std::int64_t step = std::get<std::int64_t>(stepValue.storage());
                            bool overflow = false;
                            if (step > 0 && index > std::numeric_limits<std::int64_t>::max() - step) overflow = true;
                            if (step < 0 && index < std::numeric_limits<std::int64_t>::min() - step) overflow = true;
                            if (overflow)
                            {
                                writeReg(result, Value(false), location);
                                break;
                            }
                            nextIndex = Value(index + step);
                        }
                        else
                        {
                            nextIndex = Value(numericValue(indexValue, callStack_, location)
                                + numericValue(stepValue, callStack_, location));
                        }
                        frame.registers[base] = nextIndex;
                        bool continueLoop = false;
                        if (runtime::isAtLeast(function.languageVersion, LuaVersion::Lua53)
                            && nextIndex.isInteger() && limitValue.isInteger() && stepValue.isInteger())
                        {
                            const std::int64_t next = std::get<std::int64_t>(nextIndex.storage());
                            const std::int64_t limit = std::get<std::int64_t>(limitValue.storage());
                            const std::int64_t step = std::get<std::int64_t>(stepValue.storage());
                            continueLoop = step >= 0 ? next <= limit : next >= limit;
                        }
                        else
                        {
                            const double next = numericValue(nextIndex, callStack_, location);
                            const double limit = numericValue(limitValue, callStack_, location);
                            const double step = numericValue(stepValue, callStack_, location);
                            continueLoop = step >= 0.0 ? next <= limit : next >= limit;
                        }
                        if (continueLoop) frame.registers[base + 3U] = nextIndex;
                        writeReg(result, Value(continueLoop), location);
                        break;
                    }

                    case Opcode::GenericForCall:
                    {
                        const RegisterIndex base = registerAt(instruction.a, location, "A");
                        const std::int64_t resultCountOperand = immediateOperand(instruction.b, callStack_, location, "B");
                        if (resultCountOperand < 0) makeError(location, "Invalid generic-for result count.");
                        const std::size_t resultCount = static_cast<std::size_t>(resultCountOperand);
                        if (static_cast<std::size_t>(base) + 3U + resultCount >= frame.registers.size())
                            makeError(location, "Generic-for register window exceeds the frame.");
                        for (std::size_t index = 0; index < resultCount; ++index)
                            closeUpvalueAt(base + 4U + static_cast<RegisterIndex>(index));
                        const Value iterator = frame.registers[base];
                        std::vector<Value> args{ frame.registers[base + 1U], frame.registers[base + 2U] };
                        const std::vector<Value> values = invoke(iterator, args, location);
                        for (std::size_t index = 0; index < resultCount; ++index)
                            frame.registers[base + 4U + index] = index < values.size() ? values[index] : Value::nil();
                        frame.top = static_cast<std::size_t>(base) + 4U + resultCount;
                        break;
                    }

                    case Opcode::GenericForLoop:
                    {
                        const RegisterIndex base = registerAt(instruction.a, location, "A");
                        const RegisterIndex result = registerAt(instruction.b, location, "B");
                        if (static_cast<std::size_t>(base) + 4U >= frame.registers.size())
                            makeError(location, "Generic-for result register exceeds the frame.");
                        const Value firstResult = frame.registers[base + 4U];
                        const bool continueLoop = !firstResult.isNil();
                        if (continueLoop) frame.registers[base + 2U] = firstResult;
                        writeReg(result, Value(continueLoop), location);
                        break;
                    }

                    case Opcode::SetList:
                    {
                        const RegisterIndex tableRegister = registerAt(instruction.a, location, "A");
                        const std::int64_t firstIndex = immediateOperand(instruction.b, callStack_, location, "B");
                        const RegisterIndex firstValue = registerAt(instruction.c, location, "C");
                        if (firstIndex < 1 || firstValue > frame.top)
                            makeError(location, "Invalid SETLIST range.");
                        const runtime::TablePtr table = readReg(tableRegister, location).asTable();
                        if (!table) makeError(location, "SETLIST requires a table value.");
                        for (std::size_t index = firstValue; index < frame.top; ++index)
                        {
                            const std::size_t offset = index - firstValue;
                            if (offset > static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max() - firstIndex))
                                makeError(location, "SETLIST destination index overflowed.");
                            const std::int64_t key = firstIndex + static_cast<std::int64_t>(offset);
                            if (!table->rawSet(Value(key), frame.registers[index]))
                                makeError(location, "Invalid SETLIST key.");
                        }
                        frame.top = static_cast<std::size_t>(tableRegister) + 1U;
                        break;
                    }

                    case Opcode::CloseUpvalues:
                    {
                        const RegisterIndex first = registerAt(instruction.a, location, "A");
                        for (auto iterator = frame.openUpvalues.begin(); iterator != frame.openUpvalues.end();)
                        {
                            if (iterator->first >= first)
                            {
                                iterator->second->close();
                                iterator = frame.openUpvalues.erase(iterator);
                            }
                            else
                            {
                                ++iterator;
                            }
                        }
                        break;
                    }

                    case Opcode::Close:
                    {
                        const RegisterIndex first = registerAt(instruction.a, location, "A");
                        closeFrom(first, Value::nil(), location, [this](const Value& target,
                            const std::vector<Value>& closeArguments, SourceLocation callSite)
                        {
                            return invoke(target, closeArguments, callSite);
                        });
                        break;
                    }

                    case Opcode::ToBeClosed:
                    {
                        const RegisterIndex index = registerAt(instruction.a, location, "A");
                        const Value value = readReg(index, location);
                        if (!value.isNil())
                        {
                            const runtime::TablePtr metatable = typeRegistry_.metatableFor(value);
                            if (!metatable)
                                makeError(location, "To-be-closed value must provide a __close metamethod.");
                            const Value closeMethod = metatable->rawGet(Value(std::string("__close")));
                            if (!isCallableValue(closeMethod))
                                makeError(location, "To-be-closed value has no callable __close metamethod.");
                        }
                        frame.toBeClosed.push_back(index);
                        break;
                    }

                    default:
                        makeError(location, "Unknown or unsupported bytecode opcode.");
                }
            }

            closeFrom(0, Value::nil(), {}, [this](const Value& target,
                const std::vector<Value>& closeArguments, SourceLocation callSite)
            {
                return invoke(target, closeArguments, callSite);
            });
            callStack_.pop_back();
            --currentCallDepth_;
            return {};
        }
        catch (const VmException& exception)
        {
            // Close all remaining values while preserving the original runtime error.
            try
            {
                const Value errorValue(exception.error.message);
                closeFrom(0, errorValue, exception.error.location,
                    [this](const Value& target, const std::vector<Value>& closeArguments, SourceLocation callSite)
                    {
                        return invoke(target, closeArguments, callSite);
                    });
            }
            catch (const VmException& closeException)
            {
                callStack_.pop_back();
                --currentCallDepth_;
                throw closeException;
            }
            RuntimeError error = exception.error;
            if (error.callStack.empty()) error.callStack = callStack_;
            callStack_.pop_back();
            --currentCallDepth_;
            throw VmException{ std::move(error) };
        }
        catch (...)
        {
            callStack_.pop_back();
            --currentCallDepth_;
            throw;
        }
    }
}
