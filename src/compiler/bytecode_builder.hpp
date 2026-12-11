#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <compiler/bytecode.hpp>

namespace lunara::compiler
{
    /**
     * @brief Allocates contiguous virtual-register ranges for one function.
     *
     * Released registers can be reused. maxRegisterCount() retains the highest
     * register ever allocated because that value determines the function's
     * required register frame size.
     */
    class RegisterAllocator final
    {
    public:
        /**
         * @brief Creates an allocator with a maximum virtual-register count.
         * @param registerLimit Maximum number of registers available.
         */
        explicit RegisterAllocator(RegisterIndex registerLimit = 65535U);

        /**
         * @brief Allocates a contiguous range of virtual registers.
         * @param count Number of registers requested; zero is rejected.
         * @return First register in the range, or std::nullopt when unavailable.
         */
        [[nodiscard]] std::optional<RegisterIndex> allocate(RegisterIndex count = 1);

        /**
         * @brief Releases a previously allocated contiguous range.
         * @param first First register in the range.
         * @param count Number of registers to release.
         * @return True when the complete range was allocated and is now released.
         */
        [[nodiscard]] bool release(RegisterIndex first, RegisterIndex count = 1) noexcept;

        /** @brief Gets the highest register index ever allocated plus one. */
        [[nodiscard]] RegisterIndex maxRegisterCount() const noexcept;

        /** @brief Gets the configured register limit. */
        [[nodiscard]] RegisterIndex registerLimit() const noexcept;

    private:
        std::vector<bool> allocated_;
        RegisterIndex registerLimit_;
        RegisterIndex maxRegisterCount_ = 0;
    };

    /**
     * @brief Builds one function prototype and manages its pools and registers.
     *
     * BytecodeBuilder owns all data added to it. Call finish() to move the
     * completed function prototype out of the builder.
     */
    class BytecodeBuilder final
    {
    public:
        /**
         * @brief Creates a builder for a function targeting a Lua language version.
         * @param version Lua language version whose semantics this function implements.
         * @param debugName Optional function name for diagnostics and debugging.
         * @param registerLimit Maximum number of virtual registers available.
         */
        explicit BytecodeBuilder(runtime::LuaVersion version,
            std::string debugName = {}, RegisterIndex registerLimit = 65535U);

        /** @brief Allocates a contiguous virtual-register range. */
        [[nodiscard]] std::optional<RegisterIndex> allocateRegisters(RegisterIndex count = 1);

        /** @brief Releases a previously allocated virtual-register range. */
        [[nodiscard]] bool releaseRegisters(RegisterIndex first, RegisterIndex count = 1) noexcept;

        /**
         * @brief Adds a constant, reusing an existing identical constant when possible.
         * @param constant Constant value to store.
         * @return Its pool index, or std::nullopt if the index space is exhausted.
         */
        [[nodiscard]] std::optional<ConstantIndex> addConstant(Constant constant);

        /**
         * @brief Adds an upvalue descriptor, reusing an identical descriptor.
         * @param descriptor Capture description relative to the parent function.
         * @return Its upvalue index, or std::nullopt if the index space is exhausted.
         */
        [[nodiscard]] std::optional<UpvalueIndex> addUpvalue(UpvalueDescriptor descriptor);

        /**
         * @brief Appends a nested function prototype.
         * @param function Completed child function prototype.
         * @return Its nested-function index, or std::nullopt if the index space is exhausted.
         */
        [[nodiscard]] std::optional<FunctionIndex> addNestedFunction(FunctionPrototype function);

        /**
         * @brief Appends an instruction and returns its zero-based instruction index.
         * @param instruction Instruction to append.
         * @return Index of the appended instruction.
         */
        [[nodiscard]] std::size_t emit(Instruction instruction);

        /**
         * @brief Appends an unconditional or conditional jump with an unresolved offset.
         * @param opcode Jump, JumpIfFalse, or JumpIfTrue.
         * @param location Source location associated with the jump.
         * @param conditionRegister Condition register for conditional jumps.
         *        It is required for JumpIfFalse and JumpIfTrue and ignored for Jump.
         * @return Instruction index, or std::nullopt for an unsupported opcode
         *         or a conditional jump without a condition register.
         */
        [[nodiscard]] std::optional<std::size_t> emitJump(
            Opcode opcode, SourceLocation location = {},
            std::optional<RegisterIndex> conditionRegister = std::nullopt);

        /**
         * @brief Patches a previously emitted jump to an instruction index.
         *
         * Offsets are relative to the instruction immediately after the jump.
         * A target equal to the current instruction count is permitted so a
         * jump can target the function's implicit exit point.
         *
         * @param instructionIndex Index returned by emitJump().
         * @param targetIndex Destination instruction index.
         * @return True if the jump exists and the signed offset fits in int32_t.
         */
        [[nodiscard]] bool patchJump(std::size_t instructionIndex,
            std::size_t targetIndex) noexcept;

        /** @brief Gets the number of instructions emitted so far. */
        [[nodiscard]] std::size_t instructionCount() const noexcept;

        /** @brief Sets the function's fixed parameter count. */
        void setParameterCount(std::uint32_t count) noexcept;

        /** @brief Sets whether the function accepts variadic arguments. */
        void setVararg(bool isVararg) noexcept;

        /** @brief Moves the completed function prototype out of this builder. */
        [[nodiscard]] FunctionPrototype finish() &&;

    private:
        FunctionPrototype function_;
        RegisterAllocator registers_;
    };
}
