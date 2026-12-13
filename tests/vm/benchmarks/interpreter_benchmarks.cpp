#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <compiler/bytecode.hpp>
#include <runtime/value.hpp>
#include <vm/interpreter.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using lunara::compiler::BytecodeChunk;
    using lunara::compiler::FunctionPrototype;
    using lunara::compiler::Instruction;
    using lunara::compiler::Opcode;
    using lunara::compiler::Operand;
    using lunara::runtime::LuaVersion;
    using lunara::runtime::Value;
    using lunara::vm::BytecodeInterpreter;
    using lunara::vm::ExecutionResult;

    constexpr std::int64_t ArithmeticIterations = 50'000;
    constexpr std::int64_t NumericForIterations = 25'000;
    constexpr std::int64_t TableIterations = 10'000;
    constexpr std::int64_t FunctionCallIterations = 5'000;

    [[nodiscard]] Instruction makeInstruction(
        Opcode opcode, Operand a = {}, Operand b = {}, Operand c = {})
    {
        Instruction instruction;
        instruction.opcode = opcode;
        instruction.a = std::move(a);
        instruction.b = std::move(b);
        instruction.c = std::move(c);
        return instruction;
    }

    [[nodiscard]] BytecodeChunk makeChunk(FunctionPrototype function)
    {
        function.languageVersion = LuaVersion::Lua55;

        BytecodeChunk chunk;
        chunk.languageVersion = LuaVersion::Lua55;
        chunk.mainFunction = std::move(function);
        return chunk;
    }

    [[nodiscard]] BytecodeChunk makeArithmeticLoopChunk(std::int64_t iterations)
    {
        FunctionPrototype function;
        function.debugName = "benchmark-arithmetic-loop";
        function.maxRegisterCount = 5;
        function.constants = {
            lunara::compiler::NumberConstant{ "0" },
            lunara::compiler::NumberConstant{ "1" },
            lunara::compiler::NumberConstant{ std::to_string(iterations) }
        };
        function.instructions = {
            makeInstruction(Opcode::LoadConstant, Operand::reg(1), Operand::constant(0)),
            makeInstruction(Opcode::LoadConstant, Operand::reg(2), Operand::constant(1)),
            makeInstruction(Opcode::LoadConstant, Operand::reg(3), Operand::constant(2)),
            makeInstruction(Opcode::Add, Operand::reg(1), Operand::reg(1), Operand::reg(2)),
            makeInstruction(Opcode::Less, Operand::reg(4), Operand::reg(1), Operand::reg(3)),
            makeInstruction(Opcode::JumpIfTrue, Operand::reg(4), Operand::jumpOffset(-3)),
            makeInstruction(Opcode::Return, Operand::reg(1), Operand::immediate(1))
        };

        return makeChunk(std::move(function));
    }

    [[nodiscard]] BytecodeChunk makeNumericForChunk(std::int64_t iterations)
    {
        FunctionPrototype function;
        function.debugName = "benchmark-numeric-for";
        function.maxRegisterCount = 6;
        function.constants = {
            lunara::compiler::NumberConstant{ "1" },
            lunara::compiler::NumberConstant{ std::to_string(iterations) },
            lunara::compiler::NumberConstant{ "0" }
        };
        function.instructions = {
            makeInstruction(Opcode::LoadConstant, Operand::reg(0), Operand::constant(0)),
            makeInstruction(Opcode::LoadConstant, Operand::reg(1), Operand::constant(1)),
            makeInstruction(Opcode::LoadConstant, Operand::reg(2), Operand::constant(0)),
            makeInstruction(Opcode::LoadConstant, Operand::reg(5), Operand::constant(2)),
            makeInstruction(Opcode::NumericForPrepare, Operand::reg(0), Operand::reg(4)),
            makeInstruction(Opcode::JumpIfFalse, Operand::reg(4), Operand::jumpOffset(3)),
            makeInstruction(Opcode::Add, Operand::reg(5), Operand::reg(5), Operand::reg(3)),
            makeInstruction(Opcode::NumericForLoop, Operand::reg(0), Operand::reg(4)),
            makeInstruction(Opcode::JumpIfTrue, Operand::reg(4), Operand::jumpOffset(-3)),
            makeInstruction(Opcode::Return, Operand::reg(5), Operand::immediate(1))
        };

        return makeChunk(std::move(function));
    }

    [[nodiscard]] BytecodeChunk makeTableAccessChunk(std::int64_t iterations)
    {
        FunctionPrototype function;
        function.debugName = "benchmark-table-access";
        function.maxRegisterCount = 8;
        function.constants = {
            lunara::compiler::StringConstant{ "value" },
            lunara::compiler::NumberConstant{ "0" },
            lunara::compiler::NumberConstant{ "1" },
            lunara::compiler::NumberConstant{ std::to_string(iterations) }
        };
        function.instructions = {
            makeInstruction(Opcode::NewTable, Operand::reg(1),
                Operand::immediate(0), Operand::immediate(1)),
            makeInstruction(Opcode::LoadConstant, Operand::reg(2), Operand::constant(0)),
            makeInstruction(Opcode::LoadConstant, Operand::reg(3), Operand::constant(1)),
            makeInstruction(Opcode::LoadConstant, Operand::reg(4), Operand::constant(2)),
            makeInstruction(Opcode::LoadConstant, Operand::reg(5), Operand::constant(3)),
            makeInstruction(Opcode::Add, Operand::reg(3), Operand::reg(3), Operand::reg(4)),
            makeInstruction(Opcode::SetTable, Operand::reg(1), Operand::reg(2), Operand::reg(3)),
            makeInstruction(Opcode::GetTable, Operand::reg(6), Operand::reg(1), Operand::reg(2)),
            makeInstruction(Opcode::Less, Operand::reg(7), Operand::reg(3), Operand::reg(5)),
            makeInstruction(Opcode::JumpIfTrue, Operand::reg(7), Operand::jumpOffset(-5)),
            makeInstruction(Opcode::Return, Operand::reg(6), Operand::immediate(1))
        };

        return makeChunk(std::move(function));
    }

    [[nodiscard]] BytecodeChunk makeFunctionCallChunk(std::int64_t iterations)
    {
        FunctionPrototype increment;
        increment.debugName = "benchmark-increment";
        increment.parameterCount = 1;
        increment.maxRegisterCount = 2;
        increment.constants = {
            lunara::compiler::NumberConstant{ "1" }
        };
        increment.instructions = {
            makeInstruction(Opcode::LoadConstant, Operand::reg(1), Operand::constant(0)),
            makeInstruction(Opcode::Add, Operand::reg(1), Operand::reg(0), Operand::reg(1)),
            makeInstruction(Opcode::Return, Operand::reg(1), Operand::immediate(1))
        };

        FunctionPrototype function;
        function.debugName = "benchmark-bytecode-calls";
        function.maxRegisterCount = 6;
        function.constants = {
            lunara::compiler::NumberConstant{ "0" },
            lunara::compiler::NumberConstant{ std::to_string(iterations) }
        };
        function.nestedFunctions.push_back(std::move(increment));
        function.instructions = {
            makeInstruction(Opcode::LoadConstant, Operand::reg(1), Operand::constant(0)),
            makeInstruction(Opcode::LoadConstant, Operand::reg(2), Operand::constant(1)),
            makeInstruction(Opcode::Closure, Operand::reg(3), Operand::function(0)),
            makeInstruction(Opcode::Move, Operand::reg(4), Operand::reg(1)),
            makeInstruction(Opcode::Call, Operand::reg(3),
                Operand::immediate(1), Operand::immediate(1)),
            makeInstruction(Opcode::Move, Operand::reg(1), Operand::reg(3)),
            makeInstruction(Opcode::Less, Operand::reg(5), Operand::reg(1), Operand::reg(2)),
            makeInstruction(Opcode::JumpIfTrue, Operand::reg(5), Operand::jumpOffset(-5)),
            makeInstruction(Opcode::Return, Operand::reg(1), Operand::immediate(1))
        };

        return makeChunk(std::move(function));
    }


    [[nodiscard]] BytecodeChunk makeNativeCallChunk(std::int64_t iterations)
    {
        FunctionPrototype function;
        function.debugName = "benchmark-native-calls";
        function.maxRegisterCount = 6;
        function.constants = {
            lunara::compiler::StringConstant{ "increment" },
            lunara::compiler::NumberConstant{ "0" },
            lunara::compiler::NumberConstant{ std::to_string(iterations) }
        };
        function.instructions = {
            makeInstruction(Opcode::GetField, Operand::reg(3), Operand::reg(0), Operand::constant(0)),
            makeInstruction(Opcode::LoadConstant, Operand::reg(1), Operand::constant(1)),
            makeInstruction(Opcode::LoadConstant, Operand::reg(2), Operand::constant(2)),
            makeInstruction(Opcode::Move, Operand::reg(4), Operand::reg(1)),
            makeInstruction(Opcode::Call, Operand::reg(3),
                Operand::immediate(1), Operand::immediate(1)),
            makeInstruction(Opcode::Move, Operand::reg(1), Operand::reg(3)),
            makeInstruction(Opcode::Less, Operand::reg(5), Operand::reg(1), Operand::reg(2)),
            makeInstruction(Opcode::JumpIfTrue, Operand::reg(5), Operand::jumpOffset(-4)),
            makeInstruction(Opcode::Return, Operand::reg(1), Operand::immediate(1))
        };

        return makeChunk(std::move(function));
    }

    void requireIntegerResult(const BytecodeChunk& chunk, std::int64_t expected)
    {
        BytecodeInterpreter interpreter;
        const ExecutionResult result = interpreter.execute(chunk);

        REQUIRE(result.succeeded());
        REQUIRE(result.values.size() == 1);

        const std::int64_t* actual =
            std::get_if<std::int64_t>(&result.values.front().storage());

        REQUIRE(actual != nullptr);
        if (actual != nullptr)
        {
            REQUIRE(*actual == expected);
        }
    }
}

TEST_CASE("VM benchmarks - arithmetic dispatch and conditional branches", "[benchmark][vm]")
{
    const BytecodeChunk chunk = makeArithmeticLoopChunk(ArithmeticIterations);
    requireIntegerResult(chunk, ArithmeticIterations);

    BENCHMARK("Arithmetic loop with conditional back edge - 50,000 iterations")
    {
        BytecodeInterpreter interpreter;
        return interpreter.execute(chunk);
    };
}

TEST_CASE("VM benchmarks - specialised numeric-for instructions", "[benchmark][vm]")
{
    const BytecodeChunk chunk = makeNumericForChunk(NumericForIterations);
    const std::int64_t expected =
        NumericForIterations * (NumericForIterations + 1) / 2;
    requireIntegerResult(chunk, expected);

    BENCHMARK("Numeric-for loop - 25,000 iterations")
    {
        BytecodeInterpreter interpreter;
        return interpreter.execute(chunk);
    };
}

TEST_CASE("VM benchmarks - table allocation and indexed access", "[benchmark][vm]")
{
    const BytecodeChunk chunk = makeTableAccessChunk(TableIterations);
    requireIntegerResult(chunk, TableIterations);

    BENCHMARK("Table creation, write and read loop - 10,000 iterations")
    {
        BytecodeInterpreter interpreter;
        return interpreter.execute(chunk);
    };
}

TEST_CASE("VM benchmarks - bytecode function-call dispatch", "[benchmark][vm]")
{
    const BytecodeChunk chunk = makeFunctionCallChunk(FunctionCallIterations);
    requireIntegerResult(chunk, FunctionCallIterations);

    BENCHMARK("Nested bytecode call loop - 5,000 calls")
    {
        BytecodeInterpreter interpreter;
        return interpreter.execute(chunk);
    };
}

TEST_CASE("VM benchmarks - native callback dispatch", "[benchmark][vm]")
{
    const BytecodeChunk chunk = makeNativeCallChunk(FunctionCallIterations);

    const auto run = [&chunk]()
    {
        BytecodeInterpreter interpreter;
        interpreter.registerNative("increment", [](std::span<const Value> arguments)
        {
            const std::int64_t input = std::get<std::int64_t>(arguments.front().storage());
            return std::vector<Value>{ Value(input + 1) };
        });
        return interpreter.execute(chunk);
    };

    const auto validation = run();
    REQUIRE(validation.succeeded());
    REQUIRE(validation.values.size() == 1);

    const std::int64_t* actual =
        std::get_if<std::int64_t>(&validation.values.front().storage());
    REQUIRE(actual != nullptr);
    if (actual != nullptr)
    {
        REQUIRE(*actual == FunctionCallIterations);
    }

    BENCHMARK("Native callback dispatch loop - 5,000 calls")
    {
        return run();
    };
}
