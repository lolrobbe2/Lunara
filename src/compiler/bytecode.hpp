#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

#include <compiler/token.hpp>
#include <runtime/language_features.hpp>

namespace lunara::compiler
{
    using RegisterIndex = std::uint32_t;
    using ConstantIndex = std::uint32_t;
    using UpvalueIndex = std::uint32_t;
    using FunctionIndex = std::uint32_t;

    /** @brief Identifies a nil constant in a function's constant pool. */
    struct NilConstant final
    {
        friend bool operator==(const NilConstant&, const NilConstant&) = default;
    };

    /** @brief Stores a boolean constant. */
    struct BooleanConstant final
    {
        bool value = false;
        friend bool operator==(const BooleanConstant&, const BooleanConstant&) = default;
    };

    /**
     * @brief Stores a numeric literal's original spelling.
     *
     * Numeric conversion is intentionally deferred to the numeric-literal
     * implementation, where the selected Lua version and runtime number model
     * can be applied without losing the source representation.
     */
    struct NumberConstant final
    {
        std::string spelling;
        friend bool operator==(const NumberConstant&, const NumberConstant&) = default;
    };

    /** @brief Stores the decoded bytes of a Lua string constant. */
    struct StringConstant final
    {
        std::string bytes;
        friend bool operator==(const StringConstant&, const StringConstant&) = default;
    };

    /** @brief A value that can be stored in a function's constant pool. */
    using Constant = std::variant<NilConstant, BooleanConstant, NumberConstant, StringConstant>;

    /** @brief Refers to a register used by an instruction. */
    struct RegisterOperand final
    {
        RegisterIndex index = 0;
        friend bool operator==(const RegisterOperand&, const RegisterOperand&) = default;
    };

    /** @brief Refers to a constant in the current function's constant pool. */
    struct ConstantOperand final
    {
        ConstantIndex index = 0;
        friend bool operator==(const ConstantOperand&, const ConstantOperand&) = default;
    };

    /** @brief Refers to an upvalue captured by the current function. */
    struct UpvalueOperand final
    {
        UpvalueIndex index = 0;
        friend bool operator==(const UpvalueOperand&, const UpvalueOperand&) = default;
    };

    /** @brief Refers to a nested function prototype. */
    struct FunctionOperand final
    {
        FunctionIndex index = 0;
        friend bool operator==(const FunctionOperand&, const FunctionOperand&) = default;
    };

    /** @brief Stores a signed immediate value directly in an instruction. */
    struct ImmediateOperand final
    {
        std::int64_t value = 0;
        friend bool operator==(const ImmediateOperand&, const ImmediateOperand&) = default;
    };

    /**
     * @brief Stores a PC-relative jump offset.
     *
     * The destination instruction is calculated as the instruction following
     * the jump plus this signed offset.
     */
    struct JumpOffsetOperand final
    {
        std::int32_t value = 0;
        friend bool operator==(const JumpOffsetOperand&, const JumpOffsetOperand&) = default;
    };

    /** @brief A strongly typed instruction operand. */
    struct Operand final
    {
        using Value = std::variant<std::monostate, RegisterOperand, ConstantOperand,
            UpvalueOperand, FunctionOperand, ImmediateOperand, JumpOffsetOperand>;

        Value value;

        /** @brief Creates a register reference operand. */
        [[nodiscard]] static Operand reg(RegisterIndex index);

        /** @brief Creates a constant-pool reference operand. */
        [[nodiscard]] static Operand constant(ConstantIndex index);

        /** @brief Creates an upvalue reference operand. */
        [[nodiscard]] static Operand upvalue(UpvalueIndex index);

        /** @brief Creates a nested-function reference operand. */
        [[nodiscard]] static Operand function(FunctionIndex index);

        /** @brief Creates an immediate integer operand. */
        [[nodiscard]] static Operand immediate(std::int64_t value);

        /** @brief Creates a relative jump-offset operand. */
        [[nodiscard]] static Operand jumpOffset(std::int32_t value);

        /** @brief Checks whether this operand is unused. */
        [[nodiscard]] bool empty() const noexcept;
    };

    /**
     * @brief Identifies an operation in Lunara's version-neutral bytecode IR.
     *
     * This is Lunara's internal instruction set, not a promise of binary
     * compatibility with any official Lua VM bytecode format.
     *
     * The Stage 7 open-range and loop contracts are:
     *
     * - MoveRange: A=destination register, B=source register, C=count. A count
     *   of -1 copies from B through the current VM top, using overlap-safe
     *   movement, and updates the top to the end of the destination range.
     * - VarargCount: A=destination register; writes the number of extra call
     *   arguments available to the current variadic function.
     * - NumericForPrepare: A=base of four registers (index, limit, step,
     *   visible value), B=boolean result register. Converts/checks the initial
     *   controls and writes whether the first iteration should execute.
     * - NumericForLoop: A=same numeric-for base, B=boolean result register.
     *   Before replacing the visible value at A+3, closes any captured upvalue
     *   for that iteration's variable. It then advances the index, checks the
     *   bound, updates the visible value, and reports whether to iterate again.
     *   This gives closures created in different iterations distinct values.
     * - GenericForCall: A=base of four control registers followed by N result
     *   registers, B=N. Calls the iterator with state and control values and
     *   writes N results beginning at A+4. It closes captured loop-result
     *   upvalues from a previous iteration before overwriting those registers.
     * - GenericForLoop: A=generic-for base, B=boolean result register. If the
     *   first iterator result at A+4 is non-nil, copies it to the control slot
     *   A+2 and writes true; otherwise writes false.
     * - SetList: A=table register, B=first one-based array index, C=first value
     *   register. Copies values from C through the current VM top into
     *   consecutive table indices, then restores the VM top to A+1.
     * - Close: A=first register to unwind. Closes to-be-closed values and
     *   captured upvalues at or above A in reverse register/declaration order.
     *   Closing can invoke user code and can fail; the interpreter must preserve
     *   Lua's error-unwinding rules when integrating this operation with calls.
     * - ToBeClosed: A=register to add to the current scope's closing stack.
     *
     * These contracts are consumed by the future interpreter; the IR compiler
     * does not execute them. See docs/bytecode-instruction-contract.md for the
     * complete calling convention and version-specific notes.
     */
    enum class Opcode
    {
        Nop,
        LoadNil,
        LoadBoolean,
        LoadConstant,
        Move,
        MoveRange,

        GetUpvalue,
        SetUpvalue,
        GetGlobal,
        SetGlobal,
        GetTable,
        SetTable,
        GetField,
        SetField,
        NewTable,
        Self,

        Add,
        Subtract,
        Multiply,
        Divide,
        FloorDivide,
        Modulo,
        Power,
        BitwiseAnd,
        BitwiseOr,
        BitwiseXor,
        ShiftLeft,
        ShiftRight,
        Negate,
        LogicalNot,
        BitwiseNot,
        Length,
        Concatenate,

        Equal,
        NotEqual,
        Less,
        LessEqual,
        Greater,
        GreaterEqual,

        Jump,
        JumpIfFalse,
        JumpIfTrue,
        Call,
        TailCall,
        Return,
        Vararg,
        VarargCount,
        Closure,

        NumericForPrepare,
        NumericForLoop,
        GenericForCall,
        GenericForLoop,
        SetList,
        CloseUpvalues,
        Close,
        ToBeClosed
    };

    /**
     * @brief One typed bytecode instruction and its original source location.
     *
     * Operand conventions are defined by the opcode contract in
     * docs/bytecode-instruction-contract.md. Unused operands must remain empty.
     * Open-result operations use the VM's current result-top boundary; they
     * must not be interpreted as fixed-size register ranges.
     */
    struct Instruction final
    {
        Opcode opcode = Opcode::Nop;
        Operand a;
        Operand b;
        Operand c;
        SourceLocation location;
    };

    /** @brief Describes how a nested function obtains one of its upvalues. */
    struct UpvalueDescriptor final
    {
        /** @brief True when index refers to a register in the parent function. */
        bool isLocal = false;
        /** @brief Parent register index or parent upvalue index. */
        std::uint32_t index = 0;
        /** @brief Optional name retained for debugging and diagnostics. */
        std::string name;
    };

    /**
     * @brief Compiled representation of one Lua function or chunk.
     *
     * Nested functions are stored by value. This keeps a complete bytecode
     * prototype tree self-contained and avoids lifetime coupling to builders.
     */
    struct FunctionPrototype final
    {
        std::string debugName;
        runtime::LuaVersion languageVersion = runtime::LuaVersion::Lua55;
        std::uint32_t parameterCount = 0;
        bool isVararg = false;
        std::uint32_t maxRegisterCount = 0;
        std::vector<Constant> constants;
        std::vector<UpvalueDescriptor> upvalues;
        std::vector<FunctionPrototype> nestedFunctions;
        std::vector<Instruction> instructions;
    };

    /** @brief Version of Lunara's own bytecode container layout. */
    struct BytecodeFormatVersion final
    {
        std::uint16_t major = 1;
        std::uint16_t minor = 0;
    };

    /**
     * @brief A self-contained bytecode unit produced for one Lua language version.
     *
     * languageVersion selects language semantics. formatVersion identifies
     * Lunara's internal bytecode data layout; the two versions are independent.
     */
    struct BytecodeChunk final
    {
        BytecodeFormatVersion formatVersion;
        runtime::LuaVersion languageVersion = runtime::LuaVersion::Lua55;
        FunctionPrototype mainFunction;
    };

    /** @brief Identifies a structural error found by BytecodeVerifier. */
    enum class BytecodeError
    {
        InvalidRegister,
        InvalidConstant,
        InvalidUpvalue,
        InvalidNestedFunction,
        MissingJumpOffset,
        InvalidJumpTarget,
        InvalidOperandType,
        InvalidOperandValue
    };

    /** @brief Describes a bytecode verification failure. */
    struct BytecodeDiagnostic final
    {
        BytecodeError error = BytecodeError::InvalidRegister;
        SourceLocation location;
        std::string functionName;
        std::string message;
    };

    /**
     * @brief Validates references and control-flow targets in a bytecode chunk.
     *
     * The verifier checks structural integrity only. It does not prove that
     * instructions implement correct Lua semantics or that register values
     * have appropriate runtime types.
     */
    class BytecodeVerifier final
    {
    public:
        /**
         * @brief Verifies the main function and all nested function prototypes.
         * @param chunk Bytecode chunk to inspect.
         * @return All structural diagnostics; an empty vector means valid structure.
         */
        [[nodiscard]] static std::vector<BytecodeDiagnostic> verify(
            const BytecodeChunk& chunk);
    };
}
