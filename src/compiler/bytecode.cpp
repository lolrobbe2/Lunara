#include <compiler/bytecode.hpp>

#include <type_traits>
#include <utility>

namespace lunara::compiler
{
    Operand Operand::reg(RegisterIndex index)
    {
        return Operand{ RegisterOperand{ index } };
    }

    Operand Operand::constant(ConstantIndex index)
    {
        return Operand{ ConstantOperand{ index } };
    }

    Operand Operand::upvalue(UpvalueIndex index)
    {
        return Operand{ UpvalueOperand{ index } };
    }

    Operand Operand::function(FunctionIndex index)
    {
        return Operand{ FunctionOperand{ index } };
    }

    Operand Operand::immediate(std::int64_t value)
    {
        return Operand{ ImmediateOperand{ value } };
    }

    Operand Operand::jumpOffset(std::int32_t value)
    {
        return Operand{ JumpOffsetOperand{ value } };
    }

    bool Operand::empty() const noexcept
    {
        return std::holds_alternative<std::monostate>(value);
    }

    namespace
    {
        void reportOperandError(
            std::vector<BytecodeDiagnostic>& diagnostics,
            BytecodeError error,
            const FunctionPrototype& function,
            const Instruction& instruction,
            const char* operandName,
            std::string message)
        {
            diagnostics.push_back({
                error,
                instruction.location,
                function.debugName,
                std::string(operandName) + ": " + std::move(message)
            });
        }

        void verifyOperand(
            const Operand& operand,
            const char* operandName,
            const FunctionPrototype& function,
            const Instruction& instruction,
            std::vector<BytecodeDiagnostic>& diagnostics)
        {
            std::visit(
                [&](const auto& value)
                {
                    using T = std::decay_t<decltype(value)>;

                    if constexpr (std::is_same_v<T, RegisterOperand>)
                    {
                        if (value.index >= function.maxRegisterCount)
                        {
                            reportOperandError(diagnostics, BytecodeError::InvalidRegister,
                                function, instruction, operandName,
                                "register index exceeds the function register frame.");
                        }
                    }
                    else if constexpr (std::is_same_v<T, ConstantOperand>)
                    {
                        if (value.index >= function.constants.size())
                        {
                            reportOperandError(diagnostics, BytecodeError::InvalidConstant,
                                function, instruction, operandName,
                                "constant index is outside the function constant pool.");
                        }
                    }
                    else if constexpr (std::is_same_v<T, UpvalueOperand>)
                    {
                        if (value.index >= function.upvalues.size())
                        {
                            reportOperandError(diagnostics, BytecodeError::InvalidUpvalue,
                                function, instruction, operandName,
                                "upvalue index is outside the function upvalue table.");
                        }
                    }
                    else if constexpr (std::is_same_v<T, FunctionOperand>)
                    {
                        if (value.index >= function.nestedFunctions.size())
                        {
                            reportOperandError(diagnostics, BytecodeError::InvalidNestedFunction,
                                function, instruction, operandName,
                                "nested-function index is outside the child prototype table.");
                        }
                    }
                },
                operand.value);
        }

        [[nodiscard]] bool isRegister(const Operand& operand) noexcept
        {
            return std::holds_alternative<RegisterOperand>(operand.value);
        }

        [[nodiscard]] bool isImmediate(const Operand& operand) noexcept
        {
            return std::holds_alternative<ImmediateOperand>(operand.value);
        }

        void requireOperandType(
            bool condition,
            const FunctionPrototype& function,
            const Instruction& instruction,
            const char* operandName,
            const char* expected,
            std::vector<BytecodeDiagnostic>& diagnostics)
        {
            if (!condition)
            {
                diagnostics.push_back({
                    BytecodeError::InvalidOperandType,
                    instruction.location,
                    function.debugName,
                    std::string(operandName) + " must be " + expected + "."
                });
            }
        }

        [[nodiscard]] const ImmediateOperand* asImmediate(const Operand& operand) noexcept
        {
            return std::get_if<ImmediateOperand>(&operand.value);
        }

        void verifyInstructionContract(const FunctionPrototype&         function,
                                       const Instruction&               instruction,
                                       std::vector<BytecodeDiagnostic>& diagnostics)
        {
            const auto requireARegister = [&]() {
                requireOperandType(isRegister(instruction.a), function, instruction, "operand A",
                                   "a register", diagnostics);
            };

            const auto requireBRegister = [&]() {
                requireOperandType(isRegister(instruction.b), function, instruction, "operand B",
                                   "a register", diagnostics);
            };

            const auto requireCRegister = [&]() {
                requireOperandType(isRegister(instruction.c), function, instruction, "operand C",
                                   "a register", diagnostics);
            };

            const auto requireImmediate = [&](const Operand& operand,
                                              const char*    name) -> const ImmediateOperand* {
                requireOperandType(isImmediate(operand), function, instruction, name,
                                   "an immediate integer", diagnostics);

                return asImmediate(operand);
            };

            const auto requireEmpty = [&](const Operand& operand, const char* name) {
                requireOperandType(operand.empty(), function, instruction, name, "unused",
                                   diagnostics);
            };

            const auto requireOpenCountOrNonNegative =
                [&](const Operand& operand, const char* name) -> const ImmediateOperand* {
                const ImmediateOperand* value = requireImmediate(operand, name);

                if (value != nullptr && value->value < -1) {
                    diagnostics.push_back(
                        {BytecodeError::InvalidOperandValue, instruction.location,
                         function.debugName,
                         std::string(name) + " must be -1 (open) or non-negative."});
                }

                return value;
            };

            const auto verifyRegisterRange = [&](const Operand& baseOperand, std::int64_t count,
                                                 const char* description) {
                const RegisterOperand* base = std::get_if<RegisterOperand>(&baseOperand.value);

                if (base != nullptr && count > 0 &&
                    static_cast<std::uint64_t>(base->index) + static_cast<std::uint64_t>(count) >
                        function.maxRegisterCount) {
                    diagnostics.push_back(
                        {BytecodeError::InvalidRegister, instruction.location, function.debugName,
                         std::string(description) + " exceeds the function register frame."});
                }
            };

            switch (instruction.opcode) {
            case Opcode::MoveRange:
                requireARegister();
                requireBRegister();

                if (const ImmediateOperand* count =
                        requireOpenCountOrNonNegative(instruction.c, "operand C")) {
                    verifyRegisterRange(instruction.a, count->value,
                                        "MOVE_RANGE destination range");

                    verifyRegisterRange(instruction.b, count->value, "MOVE_RANGE source range");
                }
                break;

            case Opcode::VarargCount:
                requireARegister();
                requireEmpty(instruction.b, "operand B");
                requireEmpty(instruction.c, "operand C");

                if (!function.isVararg) {
                    diagnostics.push_back(
                        {BytecodeError::InvalidOperandValue, instruction.location,
                         function.debugName,
                         "VARARG_COUNT is only valid inside a variadic function."});
                }
                break;

            case Opcode::Close:
            case Opcode::CloseUpvalues:
                requireARegister();
                requireEmpty(instruction.b, "operand B");
                requireEmpty(instruction.c, "operand C");
                break;

            case Opcode::ToBeClosed:
                requireARegister();
                requireEmpty(instruction.b, "operand B");
                requireEmpty(instruction.c, "operand C");

                if (!runtime::isAtLeast(function.languageVersion, runtime::LuaVersion::Lua54)) {
                    diagnostics.push_back({BytecodeError::InvalidOperandValue, instruction.location,
                                           function.debugName,
                                           "TO_BE_CLOSED requires Lua 5.4 or later."});
                }
                break;

            case Opcode::NumericForPrepare:
            case Opcode::NumericForLoop:
                requireARegister();
                requireBRegister();
                requireEmpty(instruction.c, "operand C");

                if (const RegisterOperand* base =
                        std::get_if<RegisterOperand>(&instruction.a.value)) {
                    if (static_cast<std::uint64_t>(base->index) + 3U >= function.maxRegisterCount) {
                        diagnostics.push_back(
                            {BytecodeError::InvalidRegister, instruction.location,
                             function.debugName,
                             "numeric-for control window requires four consecutive registers."});
                    }
                }
                break;

            case Opcode::GenericForCall: {
                requireARegister();

                const ImmediateOperand* count = requireImmediate(instruction.b, "operand B");

                requireEmpty(instruction.c, "operand C");

                if (const RegisterOperand* base =
                        std::get_if<RegisterOperand>(&instruction.a.value)) {
                    if (count != nullptr) {
                        if (count->value <= 0) {
                            diagnostics.push_back(
                                {BytecodeError::InvalidOperandValue, instruction.location,
                                 function.debugName,
                                 "GENERIC_FOR_CALL requires at least one loop variable."});
                        } else if (static_cast<std::uint64_t>(base->index) + 4U +
                                       static_cast<std::uint64_t>(count->value) >
                                   function.maxRegisterCount) {
                            diagnostics.push_back({BytecodeError::InvalidRegister,
                                                   instruction.location, function.debugName,
                                                   "generic-for control and result window exceeds "
                                                   "the function register frame."});
                        }
                    }
                }
                break;
            }

            case Opcode::GenericForLoop:
                requireARegister();
                requireBRegister();
                requireEmpty(instruction.c, "operand C");

                if (const RegisterOperand* base =
                        std::get_if<RegisterOperand>(&instruction.a.value)) {
                    if (static_cast<std::uint64_t>(base->index) + 4U >= function.maxRegisterCount) {
                        diagnostics.push_back(
                            {BytecodeError::InvalidRegister, instruction.location,
                             function.debugName,
                             "generic-for result window requires at least one result register."});
                    }
                }
                break;

            case Opcode::SetList: {
                requireARegister();

                const ImmediateOperand* firstIndex = requireImmediate(instruction.b, "operand B");

                requireCRegister();

                if (firstIndex != nullptr && firstIndex->value < 1) {
                    diagnostics.push_back({BytecodeError::InvalidOperandValue, instruction.location,
                                           function.debugName,
                                           "SET_LIST destination indices start at one."});
                }
                break;
            }

            case Opcode::Call: {
                requireARegister();

                const ImmediateOperand* arguments =
                    requireOpenCountOrNonNegative(instruction.b, "operand B");

                const ImmediateOperand* results =
                    requireOpenCountOrNonNegative(instruction.c, "operand C");

                if (arguments != nullptr) {
                    verifyRegisterRange(instruction.a, arguments->value + 1,
                                        "CALL function and argument window");
                }

                if (results != nullptr) {
                    verifyRegisterRange(instruction.a, results->value, "CALL result window");
                }
                break;
            }

            case Opcode::TailCall: {
                requireARegister();

                const ImmediateOperand* arguments =
                    requireOpenCountOrNonNegative(instruction.b, "operand B");

                requireEmpty(instruction.c, "operand C");

                if (arguments != nullptr) {
                    verifyRegisterRange(instruction.a, arguments->value + 1,
                                        "TAIL_CALL function and argument window");
                }
                break;
            }

            case Opcode::Return: {
                requireARegister();

                const ImmediateOperand* results =
                    requireOpenCountOrNonNegative(instruction.b, "operand B");

                requireEmpty(instruction.c, "operand C");

                if (results != nullptr) {
                    verifyRegisterRange(instruction.a, results->value, "RETURN value range");
                }
                break;
            }

            case Opcode::Vararg: {
                requireARegister();

                const ImmediateOperand* results =
                    requireOpenCountOrNonNegative(instruction.b, "operand B");

                requireEmpty(instruction.c, "operand C");

                if (results != nullptr) {
                    verifyRegisterRange(instruction.a, results->value, "VARARG result range");
                }

                if (!function.isVararg) {
                    diagnostics.push_back({BytecodeError::InvalidOperandValue, instruction.location,
                                           function.debugName,
                                           "VARARG is only valid inside a variadic function."});
                }
                break;
            }

            default:
                break;
            }
        }

        void verifyFunction(const FunctionPrototype&         function,
                            std::vector<BytecodeDiagnostic>& diagnostics)
        {
            const std::size_t  instructionCount   = function.instructions.size();
            const std::int64_t instructionCount64 = static_cast<std::int64_t>(instructionCount);

            for (std::size_t index = 0; index < instructionCount; ++index) {
                const Instruction& instruction = function.instructions[index];

                verifyOperand(instruction.a, "operand A", function, instruction, diagnostics);
                verifyOperand(instruction.b, "operand B", function, instruction, diagnostics);
                verifyOperand(instruction.c, "operand C", function, instruction, diagnostics);

                verifyInstructionContract(function, instruction, diagnostics);

                const JumpOffsetOperand* offset = nullptr;

                switch (instruction.opcode) {
                case Opcode::Jump:
                    offset = std::get_if<JumpOffsetOperand>(&instruction.a.value);
                    break;

                case Opcode::JumpIfFalse:
                case Opcode::JumpIfTrue:
                    if (std::get_if<RegisterOperand>(&instruction.a.value) == nullptr) {
                        diagnostics.push_back(
                            {BytecodeError::InvalidRegister, instruction.location,
                             function.debugName,
                             "conditional jump operand A must be a condition register."});
                    }

                    offset = std::get_if<JumpOffsetOperand>(&instruction.b.value);
                    break;

                default:
                    break;
                }

                if (instruction.opcode != Opcode::Jump &&
                    instruction.opcode != Opcode::JumpIfFalse &&
                    instruction.opcode != Opcode::JumpIfTrue) {
                    continue;
                }

                if (offset == nullptr) {
                    diagnostics.push_back(
                        {BytecodeError::MissingJumpOffset, instruction.location, function.debugName,
                         "jump instruction is missing its relative jump offset."});
                    continue;
                }

                const std::int64_t target =
                    static_cast<std::int64_t>(index) + 1 + static_cast<std::int64_t>(offset->value);

                if (target < 0 || target > instructionCount64) {
                    diagnostics.push_back(
                        {BytecodeError::InvalidJumpTarget, instruction.location, function.debugName,
                         "relative jump destination is outside the function instruction stream."});
                }
            }

            for (const FunctionPrototype& nested : function.nestedFunctions) {
                verifyFunction(nested, diagnostics);
            }
        }
    }

    std::vector<BytecodeDiagnostic> BytecodeVerifier::verify(const BytecodeChunk& chunk)
    {
        std::vector<BytecodeDiagnostic> diagnostics;

        verifyFunction(chunk.mainFunction, diagnostics);

        return diagnostics;
    }
    }
