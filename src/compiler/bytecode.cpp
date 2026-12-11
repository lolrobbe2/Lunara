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

        void verifyFunction(
            const FunctionPrototype& function,
            std::vector<BytecodeDiagnostic>& diagnostics)
        {
            for (const Instruction& instruction : function.instructions)
            {
                verifyOperand(instruction.a, "operand A", function, instruction, diagnostics);
                verifyOperand(instruction.b, "operand B", function, instruction, diagnostics);
                verifyOperand(instruction.c, "operand C", function, instruction, diagnostics);

                const Operand* jumpOperand = nullptr;
                if (instruction.opcode == Opcode::Jump)
                {
                    jumpOperand = &instruction.a;
                }
                else if (instruction.opcode == Opcode::JumpIfFalse
                    || instruction.opcode == Opcode::JumpIfTrue)
                {
                    jumpOperand = &instruction.b;
                    if (!std::holds_alternative<RegisterOperand>(instruction.a.value))
                    {
                        diagnostics.push_back({
                            BytecodeError::InvalidRegister,
                            instruction.location,
                            function.debugName,
                            "conditional jump operand A must be a condition register."
                        });
                    }
                }

                if (jumpOperand != nullptr)
                {
                    const JumpOffsetOperand* offset =
                        std::get_if<JumpOffsetOperand>(&jumpOperand->value);
                    if (offset == nullptr)
                    {
                        diagnostics.push_back({
                            BytecodeError::MissingJumpOffset,
                            instruction.location,
                            function.debugName,
                            "jump instruction is missing its relative jump offset."
                        });
                        continue;
                    }

                    const std::int64_t target =
                        static_cast<std::int64_t>(&instruction - function.instructions.data())
                        + 1 + static_cast<std::int64_t>(offset->value);
                    if (target < 0
                        || target > static_cast<std::int64_t>(function.instructions.size()))
                    {
                        diagnostics.push_back({
                            BytecodeError::InvalidJumpTarget,
                            instruction.location,
                            function.debugName,
                            "relative jump destination is outside the function instruction stream."
                        });
                    }
                }
            }

            for (const FunctionPrototype& nested : function.nestedFunctions)
            {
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
