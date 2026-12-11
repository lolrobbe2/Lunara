#include <compiler/bytecode_builder.hpp>

#include <algorithm>
#include <limits>
#include <utility>

namespace lunara::compiler
{
    RegisterAllocator::RegisterAllocator(RegisterIndex registerLimit)
        : allocated_(registerLimit, false),
          registerLimit_(registerLimit)
    {
    }

    std::optional<RegisterIndex> RegisterAllocator::allocate(RegisterIndex count)
    {
        if (count == 0 || count > registerLimit_)
        {
            return std::nullopt;
        }

        const RegisterIndex lastStart = registerLimit_ - count;
        for (RegisterIndex first = 0; first <= lastStart; ++first)
        {
            bool rangeIsFree = true;
            for (RegisterIndex offset = 0; offset < count; ++offset)
            {
                if (allocated_[first + offset])
                {
                    rangeIsFree = false;
                    first += offset;
                    break;
                }
            }

            if (!rangeIsFree)
            {
                continue;
            }

            for (RegisterIndex offset = 0; offset < count; ++offset)
            {
                allocated_[first + offset] = true;
            }

            maxRegisterCount_ = std::max(maxRegisterCount_, first + count);
            return first;
        }

        return std::nullopt;
    }

    bool RegisterAllocator::release(RegisterIndex first, RegisterIndex count) noexcept
    {
        if (count == 0 || first > registerLimit_ || count > registerLimit_ - first)
        {
            return false;
        }

        for (RegisterIndex offset = 0; offset < count; ++offset)
        {
            if (!allocated_[first + offset])
            {
                return false;
            }
        }

        for (RegisterIndex offset = 0; offset < count; ++offset)
        {
            allocated_[first + offset] = false;
        }
        return true;
    }

    RegisterIndex RegisterAllocator::maxRegisterCount() const noexcept
    {
        return maxRegisterCount_;
    }

    RegisterIndex RegisterAllocator::registerLimit() const noexcept
    {
        return registerLimit_;
    }

    BytecodeBuilder::BytecodeBuilder(
        runtime::LuaVersion version,
        std::string debugName,
        RegisterIndex registerLimit)
        : registers_(registerLimit)
    {
        function_.languageVersion = version;
        function_.debugName = std::move(debugName);
    }

    std::optional<RegisterIndex> BytecodeBuilder::allocateRegisters(RegisterIndex count)
    {
        return registers_.allocate(count);
    }

    bool BytecodeBuilder::releaseRegisters(RegisterIndex first, RegisterIndex count) noexcept
    {
        return registers_.release(first, count);
    }

    std::optional<ConstantIndex> BytecodeBuilder::addConstant(Constant constant)
    {
        const auto existing = std::find(function_.constants.begin(), function_.constants.end(), constant);
        if (existing != function_.constants.end())
        {
            return static_cast<ConstantIndex>(std::distance(function_.constants.begin(), existing));
        }

        if (function_.constants.size() > std::numeric_limits<ConstantIndex>::max())
        {
            return std::nullopt;
        }

        const ConstantIndex index = static_cast<ConstantIndex>(function_.constants.size());
        function_.constants.push_back(std::move(constant));
        return index;
    }

    std::optional<UpvalueIndex> BytecodeBuilder::addUpvalue(UpvalueDescriptor descriptor)
    {
        const auto existing = std::find_if(function_.upvalues.begin(), function_.upvalues.end(),
            [&](const UpvalueDescriptor& candidate)
            {
                return candidate.isLocal == descriptor.isLocal
                    && candidate.index == descriptor.index
                    && candidate.name == descriptor.name;
            });

        if (existing != function_.upvalues.end())
        {
            return static_cast<UpvalueIndex>(std::distance(function_.upvalues.begin(), existing));
        }

        if (function_.upvalues.size() > std::numeric_limits<UpvalueIndex>::max())
        {
            return std::nullopt;
        }

        const UpvalueIndex index = static_cast<UpvalueIndex>(function_.upvalues.size());
        function_.upvalues.push_back(std::move(descriptor));
        return index;
    }

    std::optional<FunctionIndex> BytecodeBuilder::addNestedFunction(FunctionPrototype function)
    {
        if (function_.nestedFunctions.size() > std::numeric_limits<FunctionIndex>::max())
        {
            return std::nullopt;
        }

        const FunctionIndex index = static_cast<FunctionIndex>(function_.nestedFunctions.size());
        function_.nestedFunctions.push_back(std::move(function));
        return index;
    }

    std::size_t BytecodeBuilder::emit(Instruction instruction)
    {
        const std::size_t index = function_.instructions.size();
        function_.instructions.push_back(std::move(instruction));
        return index;
    }

    std::optional<std::size_t> BytecodeBuilder::emitJump(
        Opcode opcode,
        SourceLocation location,
        std::optional<RegisterIndex> conditionRegister)
    {
        Instruction instruction;
        instruction.opcode = opcode;
        instruction.location = location;

        if (opcode == Opcode::Jump)
        {
            instruction.a = Operand::jumpOffset(0);
        }
        else if (opcode == Opcode::JumpIfFalse || opcode == Opcode::JumpIfTrue)
        {
            if (!conditionRegister.has_value())
            {
                return std::nullopt;
            }
            instruction.a = Operand::reg(*conditionRegister);
            instruction.b = Operand::jumpOffset(0);
        }
        else
        {
            return std::nullopt;
        }

        return emit(std::move(instruction));
    }

    bool BytecodeBuilder::patchJump(
        std::size_t instructionIndex,
        std::size_t targetIndex) noexcept
    {
        if (instructionIndex >= function_.instructions.size()
            || targetIndex > function_.instructions.size())
        {
            return false;
        }

        Instruction& instruction = function_.instructions[instructionIndex];
        Operand* jumpOperand = nullptr;
        if (instruction.opcode == Opcode::Jump)
        {
            jumpOperand = &instruction.a;
        }
        else if (instruction.opcode == Opcode::JumpIfFalse || instruction.opcode == Opcode::JumpIfTrue)
        {
            jumpOperand = &instruction.b;
        }
        else
        {
            return false;
        }

        if (!std::holds_alternative<JumpOffsetOperand>(jumpOperand->value))
        {
            return false;
        }

        const std::int64_t relativeOffset =
            static_cast<std::int64_t>(targetIndex)
            - (static_cast<std::int64_t>(instructionIndex) + 1);

        if (relativeOffset < std::numeric_limits<std::int32_t>::min()
            || relativeOffset > std::numeric_limits<std::int32_t>::max())
        {
            return false;
        }

        jumpOperand->value = JumpOffsetOperand{ static_cast<std::int32_t>(relativeOffset) };
        return true;
    }

    std::size_t BytecodeBuilder::instructionCount() const noexcept
    {
        return function_.instructions.size();
    }

    void BytecodeBuilder::setParameterCount(std::uint32_t count) noexcept
    {
        function_.parameterCount = count;
    }

    void BytecodeBuilder::setVararg(bool isVararg) noexcept
    {
        function_.isVararg = isVararg;
    }

    FunctionPrototype BytecodeBuilder::finish() &&
    {
        function_.maxRegisterCount = registers_.maxRegisterCount();
        return std::move(function_);
    }
}
