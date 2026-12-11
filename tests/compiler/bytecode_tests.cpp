#include <catch2/catch_test_macros.hpp>

#include <compiler/bytecode.hpp>
#include <compiler/bytecode_builder.hpp>

#include <limits>

using namespace lunara::compiler;

TEST_CASE("Register allocator reserves and reuses contiguous ranges", "[bytecode][registers]")
{
    RegisterAllocator allocator(8);

    const std::optional<RegisterIndex> first = allocator.allocate(2);
    const std::optional<RegisterIndex> second = allocator.allocate(3);

    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    REQUIRE(*first == 0);
    REQUIRE(*second == 2);
    REQUIRE(allocator.maxRegisterCount() == 5);

    REQUIRE(allocator.release(*first, 2));
    const std::optional<RegisterIndex> reused = allocator.allocate(2);
    REQUIRE(reused.has_value());
    REQUIRE(*reused == 0);
    REQUIRE_FALSE(allocator.allocate(4).has_value());
}

TEST_CASE("Register allocator rejects invalid releases", "[bytecode][registers]")
{
    RegisterAllocator allocator(4);
    const std::optional<RegisterIndex> allocated = allocator.allocate(2);

    REQUIRE(allocated.has_value());
    REQUIRE_FALSE(allocator.release(1, 2));
    REQUIRE_FALSE(allocator.release(4, 1));
    REQUIRE_FALSE(allocator.release(0, 0));
    REQUIRE(allocator.release(0, 2));
}

TEST_CASE("Bytecode builder interns constants", "[bytecode][constants]")
{
    BytecodeBuilder builder(lunara::runtime::LuaVersion::Lua55, "constant-test");

    const std::optional<ConstantIndex> first = builder.addConstant(StringConstant{ "hello" });
    const std::optional<ConstantIndex> second = builder.addConstant(StringConstant{ "hello" });
    const std::optional<ConstantIndex> third = builder.addConstant(StringConstant{ "world" });

    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    REQUIRE(third.has_value());
    REQUIRE(*first == *second);
    REQUIRE(*third != *first);

    FunctionPrototype function = std::move(builder).finish();
    REQUIRE(function.constants.size() == 2);
    REQUIRE(function.debugName == "constant-test");
}

TEST_CASE("Bytecode builder interns upvalue descriptors", "[bytecode][upvalues]")
{
    BytecodeBuilder builder(lunara::runtime::LuaVersion::Lua54);

    const std::optional<UpvalueIndex> first = builder.addUpvalue({ true, 2, "captured" });
    const std::optional<UpvalueIndex> second = builder.addUpvalue({ true, 2, "captured" });
    const std::optional<UpvalueIndex> third = builder.addUpvalue({ false, 2, "captured" });

    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    REQUIRE(third.has_value());
    REQUIRE(*first == *second);
    REQUIRE(*third != *first);
}

TEST_CASE("Bytecode builder patches relative jumps", "[bytecode][jumps]")
{
    BytecodeBuilder builder(lunara::runtime::LuaVersion::Lua53, "jump-test");

    const std::optional<RegisterIndex> condition = builder.allocateRegisters();
    REQUIRE(condition.has_value());

    Instruction load;
    load.opcode = Opcode::LoadBoolean;
    load.a = Operand::reg(*condition);
    load.b = Operand::immediate(1);
    static_cast<void>(builder.emit(load));

    const std::optional<std::size_t> jump = builder.emitJump(Opcode::JumpIfFalse, {}, *condition);
    REQUIRE(jump.has_value());

    Instruction body;
    body.opcode = Opcode::Nop;
    static_cast<void>(builder.emit(body));

    const std::size_t destination = builder.instructionCount();
    REQUIRE(builder.patchJump(*jump, destination));

    FunctionPrototype function = std::move(builder).finish();
    const JumpOffsetOperand* offset = std::get_if<JumpOffsetOperand>(
        &function.instructions[*jump].b.value);
    REQUIRE(offset != nullptr);
    REQUIRE(offset->value == 1);

    BytecodeChunk chunk;
    chunk.languageVersion = lunara::runtime::LuaVersion::Lua53;
    chunk.mainFunction = std::move(function);
    REQUIRE(BytecodeVerifier::verify(chunk).empty());
}

TEST_CASE("Bytecode builder patches backward jumps", "[bytecode][jumps]")
{
    BytecodeBuilder builder(lunara::runtime::LuaVersion::Lua52);
    const std::size_t destination = builder.instructionCount();

    Instruction nop;
    nop.opcode = Opcode::Nop;
    static_cast<void>(builder.emit(nop));
    static_cast<void>(builder.emit(nop));

    const std::optional<std::size_t> jump = builder.emitJump(Opcode::Jump);
    REQUIRE(jump.has_value());
    REQUIRE(builder.patchJump(*jump, destination));

    FunctionPrototype function = std::move(builder).finish();
    const JumpOffsetOperand* offset = std::get_if<JumpOffsetOperand>(
        &function.instructions[*jump].a.value);
    REQUIRE(offset != nullptr);
    REQUIRE(offset->value == -3);
}

TEST_CASE("Bytecode verifier detects invalid register and pool references", "[bytecode][verify]")
{
    BytecodeBuilder builder(lunara::runtime::LuaVersion::Lua55, "invalid-references");
    Instruction instruction;
    instruction.opcode = Opcode::Move;
    instruction.a = Operand::reg(0);
    instruction.b = Operand::constant(7);
    instruction.c = Operand::upvalue(3);
    static_cast<void>(builder.emit(instruction));

    FunctionPrototype function = std::move(builder).finish();
    BytecodeChunk chunk;
    chunk.mainFunction = std::move(function);

    const std::vector<BytecodeDiagnostic> diagnostics = BytecodeVerifier::verify(chunk);
    REQUIRE(diagnostics.size() == 3);
    REQUIRE(diagnostics[0].error == BytecodeError::InvalidRegister);
    REQUIRE(diagnostics[1].error == BytecodeError::InvalidConstant);
    REQUIRE(diagnostics[2].error == BytecodeError::InvalidUpvalue);
}

TEST_CASE("Bytecode verifier detects invalid nested function references", "[bytecode][verify]")
{
    BytecodeBuilder builder(lunara::runtime::LuaVersion::Lua55);
    Instruction instruction;
    instruction.opcode = Opcode::Closure;
    instruction.a = Operand::reg(0);
    instruction.b = Operand::function(1);
    static_cast<void>(builder.emit(instruction));

    BytecodeChunk chunk;
    chunk.mainFunction = std::move(builder).finish();

    const std::vector<BytecodeDiagnostic> diagnostics = BytecodeVerifier::verify(chunk);
    REQUIRE(diagnostics.size() == 2);
    REQUIRE(diagnostics[0].error == BytecodeError::InvalidRegister);
    REQUIRE(diagnostics[1].error == BytecodeError::InvalidNestedFunction);
}

TEST_CASE("Bytecode verifier detects missing and out-of-range jump targets", "[bytecode][verify]")
{
    BytecodeChunk chunk;
    Instruction missing;
    missing.opcode = Opcode::Jump;
    chunk.mainFunction.instructions.push_back(missing);

    Instruction invalid;
    invalid.opcode = Opcode::Jump;
    invalid.a = Operand::jumpOffset(100);
    chunk.mainFunction.instructions.push_back(invalid);

    const std::vector<BytecodeDiagnostic> diagnostics = BytecodeVerifier::verify(chunk);
    REQUIRE(diagnostics.size() == 2);
    REQUIRE(diagnostics[0].error == BytecodeError::MissingJumpOffset);
    REQUIRE(diagnostics[1].error == BytecodeError::InvalidJumpTarget);
}

TEST_CASE("Bytecode verifier checks nested function prototypes", "[bytecode][verify]")
{
    BytecodeBuilder childBuilder(lunara::runtime::LuaVersion::Lua51, "child");
    Instruction invalid;
    invalid.opcode = Opcode::LoadConstant;
    invalid.a = Operand::reg(0);
    invalid.b = Operand::constant(0);
    static_cast<void>(childBuilder.emit(invalid));

    BytecodeBuilder parentBuilder(lunara::runtime::LuaVersion::Lua51, "parent");
    const std::optional<FunctionIndex> childIndex =
        parentBuilder.addNestedFunction(std::move(childBuilder).finish());
    const std::optional<RegisterIndex> closureRegister = parentBuilder.allocateRegisters();
    REQUIRE(childIndex.has_value());
    REQUIRE(closureRegister.has_value());

    Instruction closure;
    closure.opcode = Opcode::Closure;
    closure.a = Operand::reg(*closureRegister);
    closure.b = Operand::function(*childIndex);
    static_cast<void>(parentBuilder.emit(closure));

    BytecodeChunk chunk;
    chunk.languageVersion = lunara::runtime::LuaVersion::Lua51;
    chunk.mainFunction = std::move(parentBuilder).finish();

    const std::vector<BytecodeDiagnostic> diagnostics = BytecodeVerifier::verify(chunk);
    REQUIRE(diagnostics.size() == 2);
    REQUIRE(diagnostics[0].functionName == "child");
    REQUIRE(diagnostics[0].error == BytecodeError::InvalidRegister);
    REQUIRE(diagnostics[1].error == BytecodeError::InvalidConstant);
}
