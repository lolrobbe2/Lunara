# Lunara Runtime Type Model — Stage 12

This document defines the Stage 12 runtime value categories, userdata ownership,
and metatable resolution rules. It is an extension of the Stage 8 VM execution,
Stage 9 metamethod, and Stage 10/11 managed-heap contracts.

## Value categories

`Value::type()` reports a `ValueType` category:

| Value storage | Lua-visible category | Managed |
|---|---|---:|
| `NilValue` | `nil` | No |
| `bool` | `boolean` | No |
| `int64_t` / `double` | `number` | No |
| `std::string` | `string` | Not individually collected |
| `TablePtr` | `table` | Yes |
| `ClosurePtr` / `NativeFunctionPtr` | `function` | Yes |
| `UserdataPtr` | `userdata` | Yes |
| `LightUserdata` | `userdata` | No; non-owning host pointer |
| reserved `Thread` category | `thread` | Reserved for coroutine work |

Full and light userdata are distinct internal categories for metatable lookup,
but `valueTypeName()` reports `userdata` for both, matching Lua's `type()`
result. A null host pointer is still represented as light userdata, not nil.

## Metatable resolution

`RuntimeTypeRegistry` belongs to one `BytecodeInterpreter` instance. It stores
type-wide metatables for primitive types and light userdata:

- nil
- boolean
- number (integers and floats share one Lua type)
- string
- function (bytecode closures and native functions share one Lua type)
- light userdata
- thread (reserved for the coroutine milestone)

Tables and full userdata use their per-object metatable. The type registry
rejects `ValueType::Table` and `ValueType::Userdata`; it does not silently apply
a type-wide fallback to these reference types. This keeps full-userdata
metatables instance-specific and keeps light-userdata's shared metatable
separate.

Example host setup:

```cpp
std::shared_ptr<runtime::Table> stringMetatable = interpreter.createTable();
// Populate __index, __add, __concat, etc. on stringMetatable.
interpreter.setTypeMetatable(runtime::ValueType::String, stringMetatable);

std::shared_ptr<runtime::Userdata> handle =
    interpreter.createUserdata(sizeof(HostHandle), "HostHandle");
handle->setMetatable(userdataMetatable, runtime::LuaVersion::Lua55);
```

`BytecodeInterpreter` passes its `RuntimeTypeRegistry` into the
`MetamethodDispatcher`. Consequently regular indexing, assignment, arithmetic,
comparison, length, `__call`, and to-be-closed `__close` lookup can see the
appropriate type-wide metatable. The runtime registry does not execute
metamethods; invocation remains in the VM.

## Full userdata

`Userdata` is a managed opaque allocation. It exposes:

- a zero-initialized byte buffer of the requested size;
- an optional host-facing descriptive `typeName` (not a Lua type name);
- a per-object metatable;
- host-owned `userValues`, whose `Value` references are strong GC edges;
- an optional host destructor callback invoked once when the storage is
  reclaimed or the managed object is explicitly cleared.

The host destructor must not throw. The runtime catches any exception because
GC sweeping is `noexcept`. The callback is only invoked once. After
`clearReferences()`, storage and user values are cleared and the userdata must
not be used as a live host resource.

Full userdata finalizers are registered when `Userdata::setMetatable()` installs
a metatable that already contains non-nil `__gc`. Userdata finalizers are
available in Lua 5.0 and later. The registered userdata is pinned until its
finalizer cycle, uses the same reverse-registration order as table finalizers,
can be resurrected during a regular collection, and produces a warning if its
finalizer fails. Table finalizers remain Lua 5.2+ only.

`BytecodeInterpreter::createUserdata()` allocates through that interpreter's
managed heap. Constructing userdata with `std::make_shared<Userdata>()` does not
register it in an interpreter's collector.

## Light userdata

`LightUserdata` stores a non-owning `void*`. Lunara does not allocate or destroy
the pointed-to host object, trace it, or extend its lifetime. The host must
ensure the pointer remains valid for as long as Lua code can use it.

Light userdata can be used as a table key. Equality and hashing use pointer
identity. Its type-wide metatable is installed through
`setTypeMetatable(ValueType::LightUserdata, ...)`, and its language-visible type
name remains `userdata`.

## Table-key and GC integration

Full userdata pointers and light-userdata pointers are valid table keys. Full
userdata keys participate in the managed heap's trace graph and weak-key/value
processing. Light userdata is non-managed and creates no GC edge. Userdata's
metatable and `userValues` are traced as strong references.

The collector still uses the transitional `shared_ptr::use_count()` root
inference described in `memory-management-contract.md`. Native callback
captures and untraced host references may conservatively retain objects.
Explicit roots/handles and removal of this transitional bridge remain planned
before automatic, incremental, or concurrent collection.

## Compatibility boundaries

- Full userdata and light userdata share Lua's visible `userdata` type name but
  have different ownership and metatable rules.
- Both Lua 5.0-era full userdata finalization and later table finalization are
  represented; table `__gc` remains unavailable before Lua 5.2.
- Type-wide primitive metatables are per interpreter state, never process-global.
- The internal `Thread` type category is reserved only; coroutine values do not
  exist until Stage 15.
- There is not yet a full native binding ABI, userdata allocation accounting,
  automatic collection scheduling, string interning, or explicit host-root
  handle API. Those remain later design work.
- This is not yet a claim of complete Lua 5.0–latest conformance. Versioned
  conformance testing remains Stage 16.

## Threading boundary

The registry, managed heap, userdata, and interpreter remain single-threaded.
Hosts must not mutate values or collect while executing callbacks concurrently.
Stage 19 will define state isolation and cross-thread ownership before any
parallel execution is introduced. AsmJit/JIT remains Stage 17 and is not coupled
to this type model.
