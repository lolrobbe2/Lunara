# Lunara Runtime Metamethod Contract — Stage 9

This document describes the table-metatable behavior implemented by the Stage 9
runtime and the version-specific rules that the VM must preserve.

## Metatable ownership

This stage supports an individual metatable on each `Table`. Metamethod lookup
uses `Table::rawGet`, so looking up an event never recursively triggers another
metamethod. The VM owns invocation because it must execute both bytecode closures
and host-provided native callbacks while retaining the current source location and
call stack.

Type-wide metatables (for strings, numbers, booleans, and functions) are not yet
implemented. Full/light userdata and thread values are not represented in the
current `Value` variant, so their metamethod behavior is also unavailable.

## Indexing and assignment

### `__index`

A table's raw field is returned when present. Otherwise, Lunara looks up
`__index` in the object's metatable. A table-valued handler continues the lookup
against that table; a function-valued handler is invoked with `(object, key)` and
its first result is used. A missing event returns nil for a table and raises a
runtime error for a non-table value.

The lookup chain is bounded by the dispatcher's maximum chain depth to protect
the host from cyclic table fallbacks.

### `__newindex`

An existing raw field is assigned directly. For an absent key, Lunara looks up
`__newindex`. A table-valued handler continues the assignment against that table;
a function-valued handler is invoked with `(object, key, value)`. When there is no
handler, assignment is performed directly on the original table. A non-table
value without a supported type metatable raises a runtime error.

The assignment chain is also depth-limited. Metamethod handlers are responsible
for using raw assignment themselves when they want to write to the original table
without recursively triggering `__newindex`.

## Operator events

Binary operators search the left operand's metatable first, then the right
operand's metatable. The selected handler is invoked with `(left, right)` and the
first returned value becomes the operation result.

Implemented binary events:

- Arithmetic: `__add`, `__sub`, `__mul`, `__div`, `__idiv`, `__mod`, `__pow`.
- Bitwise (Lua 5.3+): `__band`, `__bor`, `__bxor`, `__shl`, `__shr`.
- Concatenation: `__concat`.

Unary events include `__unm` and, for Lua 5.3+, `__bnot`. Lua 5.2 and later
receive the duplicate second argument for unary minus, length, and bitwise NOT
metamethod calls, matching the VM calling convention described by the reference
manual.

Primitive concatenation accepts strings and numbers. When either operand is
another value type, the VM attempts `__concat`. Concatenation of several operands
is reduced right-to-left to preserve Lua's right-associative grouping.

## Comparisons

`__eq` is considered only for two distinct table values, and only when both
operands expose the same `__eq` value. The returned value is converted using Lua
truthiness, and the final result is boolean.

Ordered comparison selection is version-sensitive:

- Lua 5.0 and 5.1 require both table operands to have the same metamethod value
  for the selected `__lt` or `__le` event.
- Lua 5.2 and later search the left operand first and then the right operand.
- If no `__le` handler is found, the runtime tries `not (right < left)` using
  `__lt`.

The VM also translates `a > b` to `b < a` and `a >= b` to `b <= a`.

## Length

Strings always use their byte length in this runtime slice. Lua 5.0 and 5.1 use
the primitive table-length operation for tables. Lua 5.2 and later allow a table's
`__len` event to override the primitive table length. Other non-string values
without a supported `__len` event produce a runtime error.

## Calls and closing values

A table is callable when its metatable provides `__call`. The VM supports chains
of callable tables and prepends each callable table to the argument list before
continuing to its handler. Every chain is bounded to prevent an infinite cycle.

For Lua 5.4+ to-be-closed locals, the runtime validates that `__close` is
callable. Closing invokes it with `(value, errorObject)` and closes registered
values in reverse registration order. A callable table is accepted as a close
handler as well as a closure or native function.

## Current limitations

This is not yet a complete implementation of Lua's metamethod system:

- Type-wide metatables are not available, so strings, numbers, booleans, and
  functions cannot receive their shared type metatables yet.
- Userdata and thread values are not implemented.
- Stages 10–11 introduce explicit tracing cycle collection, weak tables,
  Lua 5.2+ ephemerons, table `__gc` finalizers, resurrection and shutdown
  finalization for VM-managed objects. See `gc-lifecycle-contract.md`.
- Root discovery currently uses a conservative `shared_ptr::use_count()` bridge;
  references hidden in native callback captures can retain cycles. See
  `memory-management-contract.md`.
- Full version-specific numeric/string coercion and every edge case in error
  propagation still require conformance work.
- Standard libraries are not included in this stage.
- The VM remains single-threaded. No AsmJit/JIT integration is included.

These limitations are deliberate boundaries for this stage. They must not be
confused with complete Lua 5.0–latest compatibility.

## References

The behavior above should be checked against the matching official Lua reference
manual when extending it, especially the version-specific comparison, indexing,
length, and closing rules:

- [Lua 5.0 Reference Manual](https://www.lua.org/ftp/refman-5.0.pdf)
- [Lua 5.1 Reference Manual](https://www.lua.org/manual/5.1/manual.html)
- [Lua 5.2 Reference Manual](https://www.lua.org/manual/5.2/manual.html)
- [Lua 5.3 Reference Manual](https://www.lua.org/manual/5.3/manual.html)
- [Lua 5.4 Reference Manual](https://www.lua.org/manual/5.4/manual.html)
- [Lua 5.5 Reference Manual](https://www.lua.org/manual/5.5/manual.html)

## Stage 12 extension: type-wide metatables

`MetamethodDispatcher` optionally receives a `RuntimeTypeRegistry`. When
present, metamethod lookup resolves table and full-userdata per-instance
metatables, then resolves primitive and light-userdata type-wide metatables
from the interpreter's registry. Table and full-userdata values do not fall
back to a type-wide metatable.

The registry is per interpreter state, not process-global. It supports type-wide
metatables for nil, boolean, number, string, function, light userdata, and the
reserved thread category. Integers and floats share the `number` category;
closures and native callbacks share `function`. Full and light userdata both
report the visible type name `userdata`, but only light userdata uses the
shared type-wide userdata metatable.

The VM remains responsible for invoking handlers. The runtime dispatcher
continues to return a handler request through the supplied VM invoker, keeping
the runtime library independent from compiler and VM execution details.
