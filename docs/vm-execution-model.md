# Lunara VM execution model — Stage 8

## Scope

Stage 8 introduces the first executable implementation for Lunara's own
register-based bytecode. It is an initial interpreter slice, not a claim of
complete Lua 5.0–5.5 compatibility.

The interpreter consumes `compiler::BytecodeChunk` and executes its main
`compiler::FunctionPrototype`. It does not read or write official Lua binary
chunk files and does not embed an upstream Lua runtime.

## Runtime values

`runtime::Value` is a tagged value containing:

- nil and boolean;
- signed 64-bit integer and double-precision floating-point values;
- byte strings stored as `std::string`;
- tables, bytecode closures and host native functions through shared handles.

For Lua 5.0–5.2, integer-looking numeric constants are represented as floating
point values. For Lua 5.3 and later, integer-looking constants are represented
as signed 64-bit integers, while literals containing a decimal point or
exponent are floating point. This is an initial numeric model; coercion rules,
integer subtype edge cases and exact floating-point formatting need further
conformance work.

Strings are byte strings and may contain embedded zero bytes. This stage does
not implement a separate UTF-8 string type.

## Tables

Tables use a hash map with canonicalized integral floating-point keys. Nil and
NaN keys are rejected by `Table::rawSet`. Assigning nil removes a key. The
current `rawLength()` returns the contiguous one-based array prefix; Lua's
border/length behaviour is not yet fully modelled.

The interpreter currently performs raw table access. General `__index`,
`__newindex`, arithmetic, comparison, concatenation, length and call
metamethod dispatch are not implemented in this stage. A metatable slot is
available for the limited to-be-closed protocol.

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

This is a first implementation of the protocol. Error objects are currently
represented to native `__close` callbacks as the runtime error message string;
Lua's exact error-object propagation and full error-suppression/chaining
semantics remain to be implemented and tested.

## Supported execution slice

The Stage 8 interpreter handles the implemented Stage 7 opcodes for:

- constant loading, register movement and upvalue access;
- Lua 5.0–5.1 legacy global instructions and Lua 5.2+ `_ENV` field access;
- raw table construction, access, assignment and `SetList`;
- arithmetic, comparisons, truthiness and conditional/unconditional jumps;
- calls, tail calls, returns, varargs and multiple results;
- closures and captured upvalues;
- numeric and generic for-loop control;
- close/upvalue cleanup and the initial table `__close` protocol.

The interpreter checks the bytecode structurally before execution and supports
configurable maximum call depth and instruction budget limits. Runtime errors
carry a source location and a call-stack snapshot.

## Known limitations and deferred work

- General Lua metamethod dispatch is not implemented.
- Standard libraries are not installed automatically; host applications can
  register native functions.
- The complete Lua 5.0–latest numeric coercion and boundary behaviour is not yet
  implemented.
- Runtime values do not yet include threads/coroutines, userdata or light
  userdata.
- Shared ownership is used for tables and closures. Reference cycles can
  therefore retain memory; a tracing garbage collector is a later runtime
  milestone.
- The interpreter is single-threaded and not designed for concurrent use.
- Calling `execute()` recursively on the same interpreter instance from one
  of its native callbacks is not supported; use a separate interpreter
  instance for nested host-side execution until reentrancy is redesigned.
- Official Lua bytecode loading, debugger hooks, AOT and JIT are outside this
  stage.

## Later milestones

1. Runtime conformance: metamethods, complete numeric semantics, error
   semantics and standard libraries.
2. Memory management: tracing garbage collection and cycle handling.
3. Coroutines and other version-specific runtime facilities.
4. JIT backend using the existing AsmJit submodule, after the interpreter and
   bytecode contracts stabilise.
5. AOT and debugger integration.
6. Host-level multithreading and concurrency, designed separately after the
   runtime ownership and state model are stable.
