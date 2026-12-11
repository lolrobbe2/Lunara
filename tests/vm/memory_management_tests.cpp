#include <catch2/catch_test_macros.hpp>

#include <compiler/bytecode.hpp>
#include <vm/interpreter.hpp>

#include <memory>
#include <span>
#include <string>
#include <vector>

using lunara::compiler::BytecodeChunk;
using lunara::compiler::FunctionPrototype;
using lunara::compiler::Instruction;
using lunara::compiler::Opcode;
using lunara::compiler::Operand;
using lunara::runtime::LuaVersion;
using lunara::runtime::Table;
using lunara::vm::BytecodeInterpreter;

TEST_CASE("interpreter collection respects returned Values as roots", "[vm][gc][roots]")
{
    FunctionPrototype function;
    function.debugName = "create-table";
    function.languageVersion = LuaVersion::Lua55;
    function.maxRegisterCount = 1;
    function.constants.push_back(lunara::compiler::StringConstant{ "self" });

    Instruction createTable;
    createTable.opcode = Opcode::NewTable;
    createTable.a = Operand::reg(0);

    Instruction makeSelfReference;
    makeSelfReference.opcode = Opcode::SetField;
    makeSelfReference.a = Operand::reg(0);
    makeSelfReference.b = Operand::constant(0);
    makeSelfReference.c = Operand::reg(0);

    Instruction returnTable;
    returnTable.opcode = Opcode::Return;
    returnTable.a = Operand::reg(0);
    returnTable.b = Operand::immediate(1);

    function.instructions = { createTable, makeSelfReference, returnTable };

    BytecodeChunk chunk;
    chunk.languageVersion = LuaVersion::Lua55;
    chunk.mainFunction = std::move(function);

    BytecodeInterpreter interpreter;
    const std::size_t objectsBeforeExecution = interpreter.managedObjectCount();
    auto result = interpreter.execute(chunk);

    REQUIRE(result.succeeded());
    REQUIRE(result.values.size() == 1);
    REQUIRE(result.values.front().isTable());
    REQUIRE(interpreter.managedObjectCount() == objectsBeforeExecution + 1);

    const std::weak_ptr<Table> weakTable = result.values.front().asTable();
    const auto whileReturned = interpreter.collectGarbage();
    REQUIRE(whileReturned.objectsCleared == 0);
    REQUIRE_FALSE(weakTable.expired());

    // Releasing the returned result removes the last external root to this table.
    result.values.clear();
    const auto afterRelease = interpreter.collectGarbage();

    REQUIRE(afterRelease.objectsReclaimed == 1);
    REQUIRE(weakTable.expired());
}

TEST_CASE("interpreter rejects collection during an active execute call", "[vm][gc][safepoints]")
{
    BytecodeInterpreter interpreter;
    interpreter.registerNative("collect-now",
        [&interpreter](std::span<const lunara::runtime::Value>)
        {
            (void)interpreter.collectGarbage();
            return std::vector<lunara::runtime::Value>{};
        });

    FunctionPrototype function;
    function.debugName = "call-collector";
    function.languageVersion = LuaVersion::Lua55;
    function.maxRegisterCount = 2;
    function.constants.push_back(lunara::compiler::StringConstant{ "collect-now" });

    Instruction loadNative;
    loadNative.opcode = Opcode::GetField;
    loadNative.a = Operand::reg(1);
    loadNative.b = Operand::reg(0);
    loadNative.c = Operand::constant(0);

    Instruction callNative;
    callNative.opcode = Opcode::Call;
    callNative.a = Operand::reg(1);
    callNative.b = Operand::immediate(0);
    callNative.c = Operand::immediate(0);

    Instruction returnNothing;
    returnNothing.opcode = Opcode::Return;
    returnNothing.a = Operand::reg(0);
    returnNothing.b = Operand::immediate(0);

    function.instructions = { loadNative, callNative, returnNothing };

    BytecodeChunk chunk;
    chunk.languageVersion = LuaVersion::Lua55;
    chunk.mainFunction = std::move(function);

    const auto result = interpreter.execute(chunk);
    REQUIRE_FALSE(result.succeeded());
    REQUIRE(result.error.has_value());
    REQUIRE(result.error->message.find("safepoint") != std::string::npos);

    // The execution guard must be reset even after the callback throws.
    const auto collection = interpreter.collectGarbage();
    REQUIRE(collection.objectsBefore >= 1);
}
