#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <compiler/bytecode.hpp>
#include <runtime/managed_heap.hpp>
#include <runtime/value.hpp>
#include <runtime/type_registry.hpp>

namespace lunara::vm
{
    /** @brief Runtime error produced while executing Lunara bytecode. */
    struct RuntimeError final
    {
        std::string message;
        compiler::SourceLocation location;
        std::vector<std::string> callStack;
    };

    /** @brief Limits used to bound one interpreter execution. */
    struct InterpreterOptions final
    {
        /** @brief Maximum number of nested bytecode/native calls. */
        std::size_t maximumCallDepth = 256;
        /** @brief Maximum number of executed bytecode instructions; zero is unlimited. */
        std::uint64_t instructionLimit = 10'000'000;
    };

    /** @brief Values returned by a successful protected native or bytecode call. */
    struct NativeCallResult final
    {
        std::vector<runtime::Value> values;
        std::optional<RuntimeError> error;

        /** @brief Returns true when the call completed without a runtime error. */
        [[nodiscard]] bool succeeded() const noexcept;
    };

    /** @brief Values returned by a successful chunk execution. */
    struct ExecutionResult final
    {
        std::vector<runtime::Value> values;
        std::optional<RuntimeError> error;

        /** @brief Returns true when execution completed without a runtime error. */
        [[nodiscard]] bool succeeded() const noexcept;
    };

    /**
     * @brief Executes Lunara's own register-based bytecode.
     *
     * This is a single-threaded, recursive-call interpreter. It executes the
     * bytecode IR emitted by the compiler; it does not load official Lua binary
     * chunks. The supplied chunk selects language semantics through its
     * LuaVersion field.
     *
     * The runtime implements primitive values, tables, table metatables,
     * closures, upvalues, native callbacks, and the core instruction set.
     * Managed tables, closures, native functions and upvalue cells participate
     * in an explicit tracing collection. Table weak modes and table finalizers
     * are supported when metatables are assigned through Table::setMetatable.
     * Full userdata and per-interpreter type-wide metatables are also supported.
     * Collection is manual at VM safepoints; it is not automatically scheduled
     * yet. Coroutine values and resumable VM frames remain future work.
     *
     * Standard-library installation is a separate subsystem. The current
     * repository tree references src/libraries from Premake, but does not
     * contain that directory, so the standard-library stage is not integrated
     * in this repository snapshot.
     */
    class BytecodeInterpreter final
    {
    public:
        /** @brief Constructs an interpreter with execution limits. */
        explicit BytecodeInterpreter(InterpreterOptions options = {});
        ~BytecodeInterpreter() noexcept;

        /**
         * @brief Executes a bytecode chunk's main function.
         * @param chunk Structurally verified bytecode chunk.
         * @param arguments Optional arguments passed to the main function.
         * @return Returned values or a runtime error.
         */
        [[nodiscard]] ExecutionResult execute(
            const compiler::BytecodeChunk& chunk,
            std::span<const runtime::Value> arguments = {});

        /**
         * @brief Finalizes all live managed objects and closes this interpreter.
         *
         * Finalizers run in reverse registration order. Errors are returned as
         * warnings and do not abort shutdown. Resurrection is ignored because
         * all managed objects are invalidated when the interpreter closes.
         * Calling close more than once is safe.
         *
         * @return Finalizer statistics and any finalizer warnings.
         */
        [[nodiscard]] runtime::GarbageCollectionStats close();

        /** @brief Returns whether this interpreter has been closed. */
        [[nodiscard]] bool isClosed() const noexcept;

        /** @brief Registers or replaces a global host function. */
        void registerNative(std::string name, runtime::NativeCallback callback);

        /** @brief Creates a managed native function without inserting it into globals. */
        [[nodiscard]] runtime::Value createNativeFunction(
            std::string name, runtime::NativeCallback callback);

        /**
         * @brief Calls a Lua or native function and returns errors instead of propagating them.
         *
         * This entry point is safe to use from native callbacks such as pcall,
         * xpcall, table.sort comparators, and package loaders. Nested calls share
         * the interpreter's call-depth and instruction limits.
         *
         * @param callable Function or callable value.
         * @param arguments Arguments passed to the callable.
         * @return Call results or the captured runtime error.
         */
        [[nodiscard]] NativeCallResult call(
            const runtime::Value& callable,
            std::span<const runtime::Value> arguments = {});

        /** @brief Requests a full collection at the next VM safepoint. */
        void requestGarbageCollection();

        /** @brief Gets the persistent global environment table. */
        [[nodiscard]] runtime::TablePtr globalEnvironment() const noexcept;

        /** @brief Allocates a table registered with this interpreter's managed heap. */
        [[nodiscard]] runtime::TablePtr createTable();

        /** @brief Allocates full userdata registered with this interpreter's managed heap. */
        [[nodiscard]] runtime::UserdataPtr createUserdata(
            std::size_t size = 0, std::string typeName = {});

        /** @brief Installs a type-wide metatable in this interpreter state. */
        [[nodiscard]] bool setTypeMetatable(
            runtime::ValueType type, runtime::TablePtr metatable) noexcept;

        /** @brief Gets the type-wide metatable for one Lua type. */
        [[nodiscard]] runtime::TablePtr typeMetatable(runtime::ValueType type) const noexcept;

        /** @brief Resolves the effective per-object or type-wide metatable. */
        [[nodiscard]] runtime::TablePtr metatableFor(const runtime::Value& value) const noexcept;

        /** @brief Reads a global value from the persistent environment. */
        [[nodiscard]] runtime::Value getGlobal(const std::string& name) const;

        /** @brief Writes a global value into the persistent environment. */
        [[nodiscard]] bool setGlobal(const std::string& name, runtime::Value value);

        /**
         * @brief Runs a full tracing collection at a VM safepoint.
         *
         * Call only when no bytecode/native callback is executing. Calling this
         * during execute() throws std::logic_error. The interpreter is currently
         * single-threaded; concurrent collection is not supported.
         *
         * @return Statistics for the collection cycle.
         */
        [[nodiscard]] runtime::GarbageCollectionStats collectGarbage();

        /** @brief Returns the current VM/native call stack from outermost to innermost. */
        [[nodiscard]] std::span<const std::string> currentCallStack() const noexcept;

        /** @brief Returns the number of registered managed objects still alive. */
        [[nodiscard]] std::size_t managedObjectCount() const noexcept;

    private:
        struct State;
        InterpreterOptions options_;
        runtime::ManagedHeap heap_;
        runtime::RuntimeTypeRegistry typeRegistry_;
        runtime::TablePtr globals_;
        std::uint64_t remainingInstructions_ = 0;
        std::size_t currentCallDepth_ = 0;
        bool isExecuting_ = false;
        bool isCollecting_ = false;
        bool collectionRequested_ = false;
        bool isClosed_ = false;
        std::vector<std::string> callStack_;

        [[nodiscard]] std::vector<runtime::Value> invoke(
            const runtime::Value& callable,
            const std::vector<runtime::Value>& arguments,
            compiler::SourceLocation location);

        void invokeFinalizer(const runtime::Value& finalizer, const runtime::Value& object);

        [[nodiscard]] std::vector<runtime::Value> executeClosure(
            const runtime::ClosurePtr& closure,
            const std::vector<runtime::Value>& arguments,
            compiler::SourceLocation callLocation,
            bool mainChunk = false);
    };
}
