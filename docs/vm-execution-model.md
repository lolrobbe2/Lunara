# Lunara VM execution model

## Scope

The interpreter executes Lunara's own register-based bytecode. The current
runtime includes the execution, memory-management, type-model and numeric
work described in the corresponding contract documents. This remains an
implementation subset, not a claim of complete Lua 5.0–5.5 conformance.

The interpreter consumes `compiler::BytecodeChunk` and executes its main
`compiler::FunctionPrototype`. It does not read or write official Lua binary
chunk files and does not embed an upstream Lua runtime.

## Runtime values

`runtime::Value` is a tagged value containing:

- nil and boolean;
- signed 64-bit integer and double-precision floating-point values;
- byte strings stored as `std::string`;
- tables, bytecode closures and host native functions through shared handles;
- full userdata and light-userdata values.

For Lua 5.0–5.2, integer-looking numeric constants are represented as floating
point values. For Lua 5.3 and later, integer-looking constants are represented
as signed 64-bit integers, while literals containing a decimal point or
exponent are floating point. This is an implementation model; the numeric
contract documents remaining compatibility work.

Strings are byte strings and may contain embedded zero bytes. The UTF-8
standard library is a separate concern from the runtime string representation.

## Tables and metatables

Tables use a hash map with canonicalized integral floating-point keys. Nil and
NaN keys are rejected by `Table::rawSet`. Assigning nil removes a key. The
current `rawLength()` returns the contiguous one-based array prefix; Lua's
border/length behaviour is not yet fully modelled.

The VM routes normal table access and applicable operators through
`MetamethodDispatcher`. Table-owned `__index` and `__newindex` support function
handlers and table fallback chains. Arithmetic, bitwise, concatenation, length,
equality, ordered comparison and call events are also dispatched.

Each `BytecodeInterpreter` owns a `RuntimeTypeRegistry`. Type-wide metatables
are available for supported value categories, while tables and full userdata
can have per-object metatables. See `docs/metamethod-contract.md` and
`docs/runtime-type-model-contract.md` for the detailed contracts.

## Call frames, registers and results

Each bytecode function invocation creates a frame containing its prototype,
register array, varargs, open-upvalue map, to-be-closed register stack,
program counter and open-result top.

The calling convention follows `docs/bytecode-instruction-contract.md`:

- the function is at call base register A;
- explicit arguments begin at A+1;
- fixed or open argument counts are encoded in B;
- fixed, zero or open result counts are encoded in C;
- open result ranges are tracked by the frame's `top` value.

The root chunk on Lua 5.2 and later receives the interpreter's persistent
_global environment table_ in register zero. The Stage 6 compiler reserves
that register for the initial `_ENV`. Nested closures capture that binding
through normal upvalue descriptors. Lua 5.0 and 5.1 use the legacy dedicated
`GetGlobal`/`SetGlobal` instructions.

## Closures and upvalues

A closure owns a shared function prototype and shared upvalue cells. An
upvalue cell points to a live register while its parent frame is active; when
the register scope closes, the cell copies the value and becomes closed.
Multiple closures capturing the same local share the same cell.

Captured numeric-for and generic-for loop variables are closed before the
register is reused, following the Stage 7 bytecode contract.

## To-be-closed values

`ToBeClosed` registers a table value whose metatable has a callable `__close`
entry. `Close` and function/frame exits invoke registered close methods in
reverse registration order. A close failure does not prevent the interpreter
from attempting to close the remaining registered resources.

The exact Lua error-object propagation and full error-suppression/chaining
semantics remain subject to conformance testing.

## Managed memory and userdata

The managed heap provides explicit tracing collection, weak tables,
Lua 5.2+ ephemerons, table finalizers, userdata finalizers, resurrection
handling, warning capture and interpreter-shutdown finalization. Collection
is manual through `BytecodeInterpreter::collectGarbage()` and must only run at
VM safepoints; automatic and incremental collection are not implemented.

Full userdata is allocated through `BytecodeInterpreter::createUserdata()`,
belongs to the interpreter's managed heap, has an individual metatable and
participates in tracing and finalization. Light userdata is a non-owning host
pointer. Type-wide metatables are stored per interpreter in the runtime type
registry.

Native callback captures and untraced host references can retain objects.
Host-created tables should use `BytecodeInterpreter::createTable()` to join the
interpreter's heap. The interpreter is single-threaded and does not support
concurrent collection or concurrent execution on one state.

## Known limitations and deferred work

- Coroutine/thread values and resumable VM frames are not implemented.
- Standard-library files are not present in the current repository tree,
  despite Stage 14 documentation and the `src/libraries` Premake reference.
  Stage 14 must not be described as integrated until those sources and tests
  are committed.
- Full official Lua 5.0–5.5 conformance, including numeric boundaries and
  standard-library edge cases, still requires differential testing.
- Official Lua bytecode loading, debugger hooks, AOT and JIT are outside the
  current interpreter implementation.
- The CLI currently parses options and reports that runtime execution is not
  implemented; it is not yet a functional script runner.

## Later milestones

1. Stage 14: integrate versioned standard libraries and their tests.
2. Stage 15: resumable Lua coroutine contexts, distinct from host OS threads.
3. Stage 16: end-to-end conformance, fuzzing and Windows/MSVC/Premake CI.
4. Stage 17: JIT backend using the existing AsmJit submodule, after interpreter
   semantics and bytecode contracts stabilise.
5. Stage 18: AOT, debugger, bundler and CLI completion.
6. Stage 19: host-level multithreading, designed after runtime ownership and
   state isolation are stable.
