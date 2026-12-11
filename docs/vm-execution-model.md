# Lunara VM execution model — Stages 8 through 11

## Scope

Stage 8 introduced the first executable implementation for Lunara's own
register-based bytecode. Stage 9 adds table-owned metamethod dispatch and
callable-table handling. Together, these are still an initial runtime slice,
not a claim of complete Lua 5.0–latest compatibility.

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

The runtime exposes both raw table access and normal Lua-style table access.
The VM routes normal `GetTable`, `SetTable`, field access, and global
environment access through `MetamethodDispatcher`. Table-owned `__index` and
`__newindex` support function handlers and table fallback chains. Arithmetic,
bitwise, concatenation, length, equality, ordered comparison and call events are
also dispatched. See `docs/metamethod-contract.md` for the supported details
and the version-specific rules.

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

Stage 9 accepts `__close` values that are callable tables as well as native
functions and bytecode closures. Error objects are currently represented to
native `__close` callbacks as the runtime error message string; Lua's exact
error-object propagation and full error-suppression/chaining semantics remain
to be implemented and tested.

## Supported execution slice

The Stage 8 interpreter handles the implemented Stage 7 opcodes for:

- constant loading, register movement and upvalue access;
- Lua 5.0–5.1 legacy global instructions and Lua 5.2+ `_ENV` field access;
- table construction, raw access, normal access through `__index`/`__newindex`,
  assignment and `SetList`;
- arithmetic, comparison, concatenation, length and applicable metamethods;
- truthiness and conditional/unconditional jumps;
- calls, tail calls, returns, varargs and multiple results;
- closures and captured upvalues;
- numeric and generic for-loop control;
- close/upvalue cleanup and callable table `__close` handlers.

The interpreter checks the bytecode structurally before execution and supports
configurable maximum call depth and instruction budget limits. Runtime errors
carry a source location and a call-stack snapshot.

## Known limitations and deferred work

- Per-type metatables for strings, numbers, booleans, and functions are not
  implemented; Stage 9 supports table-owned metatables.
- Standard libraries are not installed automatically; host applications can
  register native functions.
- Stages 10–11 add a managed heap with explicit stop-the-world tracing
  collection, weak tables, Lua 5.2+ ephemerons, table finalizers, resurrection,
  warning capture, and interpreter shutdown finalization.
- Collection is manual through `BytecodeInterpreter::collectGarbage()` and must
  only run at VM safepoints. The API rejects collection during an active
  `execute()` call or a finalizer. There is no automatic threshold or
  incremental collection yet.
- Native callback captures and untraced host references are conservative roots;
  they can retain otherwise unreachable objects. Host-created tables should use
  `BytecodeInterpreter::createTable()` to join the interpreter's heap.
- Userdata and its Lua 5.0/5.1 finalizers, thread values, and weak references
  to future userdata/thread objects are not implemented. Table `__gc`
  finalizers are supported from Lua 5.2 onward.
- The complete Lua 5.0–latest numeric coercion and boundary behaviour is not yet
  implemented.
- Runtime values do not yet include threads/coroutines, userdata or light
  userdata.
- The current collector uses `shared_ptr::use_count()` as a migration bridge
  for root discovery. Replace this with explicit root handles and an audited
  object-edge model before optimizing or making collection automatic.
- The interpreter is single-threaded and not designed for concurrent use.
- Calling `execute()` recursively on the same interpreter instance from one
  of its native callbacks is not supported; use a separate interpreter
  instance for nested host-side execution until reentrancy is redesigned.
- Official Lua bytecode loading, debugger hooks, AOT and JIT are outside this
  stage.

## Later milestones

1. Stage 12 runtime type model: type-wide metatables, userdata/light-userdata,
   object identity and explicit native-handle/root ownership.
2. Stage 13 numeric and conversion conformance for Lua 5.0 through latest.
3. Stage 14 versioned standard libraries on stable runtime primitives.
4. Stage 15 resumable Lua coroutine contexts, distinct from host OS threads.
5. Stage 16 end-to-end conformance, fuzzing and Windows/MSVC/Premake CI.
6. Stage 17 JIT backend using the existing AsmJit submodule, after interpreter
   semantics and bytecode contracts stabilise.
7. Stage 18 AOT, debugger, bundler and CLI completion.
8. Stage 19 host-level multithreading, designed after runtime ownership and
   state isolation are stable.

## Stage 12 runtime type registry and userdata

Each `BytecodeInterpreter` owns a `RuntimeTypeRegistry`. The interpreter passes
it to `MetamethodDispatcher`, and uses it when resolving `__call` and `__close`.
Host code can install a primitive/light-userdata metatable with
`setTypeMetatable()` and allocate full userdata through `createUserdata()`.

Full userdata is managed by the interpreter's `ManagedHeap`, has an individual
metatable, participates in tracing and weak-table processing, and can register
`__gc` from Lua 5.0 onward. Light userdata is a non-owning host pointer and
shares the type-wide light-userdata metatable. The `Thread` value category is
reserved; resumable coroutine objects remain a later milestone.
