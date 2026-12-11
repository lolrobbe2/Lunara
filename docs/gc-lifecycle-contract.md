# Lunara GC lifecycle contract — Stage 11

## Scope

Stage 11 extends the Stage 10 stop-the-world managed heap with Lua-versioned
weak-table behavior, ephemeron processing, table finalizers, resurrection,
finalizer warnings, and interpreter shutdown. Collection remains explicit and
single-threaded. This stage does not add userdata, automatic collection,
incremental/generational collection, or concurrent GC.

## Weak-table mode

Weakness is read from the table's metatable field `__mode` at collection time.
The supported modes are:

- `k`: table keys are weak;
- `v`: table values are weak;
- `kv`: both sides are weak.

Lua 5.0–5.3 use character containment in the `__mode` string. Lua 5.4–5.5
specify exactly `k`, `v`, or `kv`; Lunara recognizes those canonical values.
Other mode strings in Lua 5.4+ currently result in a strong table rather than a
runtime diagnostic, which remains a conformance item.

The runtime stores entries using the existing `shared_ptr`-based `TableKey` and
`Value` representation. To model a weak edge safely in this transitional design,
`Table::traceAll()` reports every physically owned handle for root-count
accounting, while `Table::trace()` omits weak edges from reachability marking.
The collector removes dead weak entries before sweeping unreachable objects.

Only explicitly allocated managed objects can be removed from weak entries in
this implementation: tables, closures, and native functions. Primitive keys,
primitive values, and strings are not managed GC objects and therefore behave
as non-collectable values for weak-table purposes. String interning/collection
is not implemented yet.

## Version-specific weak-key semantics

- Lua 5.0 and 5.1: weak keys do not use ephemeron semantics. Values remain strong
  for the current cycle even when their weak key dies. To emulate the extra
  cycle in a `shared_ptr` runtime, the collector holds those values in a
  collector-owned deferred list until the next collection; the deferred handle
  is not counted as a program root.
- Lua 5.2 and later: weak-key/strong-value tables are ephemeron tables. A value
  is reachable only if its key is reachable. The collector iterates ephemeron
  processing to a fixed point because one ephemeron value can make another
  ephemeron key reachable.
- Weak-value tables do not mark their object values. Weak-key/weak-value tables
  do not mark either object side. If either collectable side dies, the entire
  key/value pair is removed.

The metatable's `__mode` is read for each collection, so mutations take effect
at the next collection rather than changing the current collection halfway
through its marking pass.

## Assigning metatables

Use the explicit version-aware API when assigning a metatable from host code:

```cpp
object->setMetatable(metatable, runtime::LuaVersion::Lua55);
```

The public `Table::metatable` field remains available for compatibility with
existing code, but direct assignment bypasses finalizer registration. A future
runtime type/metatable API should centralize all metatable writes and remove
that bypass.

## Finalizer registration and availability

Lua 5.2 introduced table finalizers. Lua 5.0 and 5.1 finalizers apply to full
userdata through the C API; Lunara does not implement userdata yet, so table
`__gc` finalizers are deliberately unavailable in those versions.

A table becomes registered for finalization when `setMetatable()` installs a
metatable that already has a non-nil `__gc` field and the selected version is
Lua 5.2 or later. Adding `__gc` to an already assigned metatable does not
retroactively register that table. Registration is retained if its metatable
is later changed; the current `__gc` value is read when finalization runs.
Reinstalling a finalizable metatable after its finalizer ran registers a new
finalization generation.

## Collection and finalization sequence

One explicit `ManagedHeap::collect()` performs these phases:

1. Snapshot live managed objects and count all managed-to-managed shared
   handles. Weak table fields are included in this count so they are not
   misclassified as host roots.
2. Discover external roots using the Stage 10 `shared_ptr::use_count()` bridge.
3. Mark strong edges, excluding weak table edges.
4. Process Lua 5.2+ ephemerons repeatedly until no new object becomes marked.
5. Identify unreachable registered finalizable tables. Temporarily retain each
   candidate and its strongly reachable graph for the finalizer phase.
6. Remove weak entries. Weak values referring only to objects pending finalizer
   execution are cleared before callbacks; weak keys to finalizing/resurrected
   objects are preserved until a later collection. A weak table itself being
   finalized is left intact for its callback.
7. Invoke finalizers in reverse registration order, only after the marking and
   weak-entry mutation phases are complete.
8. Treat finalizer candidates as surviving this cycle. If a callback stores its
   object in an ordinary root (for example the global environment), it remains
   reachable in later collections. Otherwise, it becomes collectible on a
   subsequent cycle.
9. Clear references in all other unreachable objects and release temporary
   collector handles.

Finalizers execute through the VM's normal callable path, so bytecode closures,
native functions, and callable tables are supported. A non-nil but non-callable
`__gc` value produces an ordinary call error. The collector records errors as
warnings in `GarbageCollectionStats::finalizerWarnings`; errors do not replace
the program's runtime error or abort the remaining finalizers. `finalizersRun`
counts attempted invocations, including invocations that raised an error.

Finalizers cannot recursively collect the same heap/interpreter. Calls to
`collect()` while a collection is active are rejected. The interpreter also
rejects `collectGarbage()` and top-level `execute()` from a finalizer callback.
Internal bytecode execution of the finalizer itself is allowed through the
interpreter's callable path.

## Runtime shutdown

`BytecodeInterpreter::close()` runs all registered table finalizers, including
those whose objects are still reachable, in reverse registration order. It
then clears all managed references and invalidates the interpreter. Any
resurrection during shutdown has no effect, matching the lifetime boundary of
a closing Lua state. Objects allocated by a shutdown finalizer are included in
the final clear pass, but newly registered finalizers are not recursively added
to the shutdown invocation snapshot yet. Calling `close()` more than once is
safe.

The interpreter destructor calls `close()` automatically. Since destructors
cannot return warnings, applications that need to inspect finalizer failures
should call `close()` explicitly before destroying the interpreter.

After close:

- bytecode execution, native registration, table allocation and collection
  are rejected;
- global reads return nil and global writes return false;
- previously retained host handles may still exist as C++ objects, but their
  managed references have been cleared and they must not be used as live Lua
  values.

## Public API summary

```cpp
runtime::ManagedHeap heap;
auto table = heap.make<runtime::Table>();
table->setMetatable(metatable, runtime::LuaVersion::Lua55);
auto stats = heap.collect(finalizerInvoker);

vm::BytecodeInterpreter interpreter;
auto closeStats = interpreter.close();
```

`ManagedHeap::collect()` without an invoker can detect finalizable tables but
cannot execute language-level finalizers. It returns a warning and keeps the
registered object pending so a later collection with an invoker can run it.
`BytecodeInterpreter::collectGarbage()` always supplies the VM invoker.

## Transitional ownership constraints

The heap still uses `shared_ptr` handles and `use_count()` to infer external
roots. It now has collector-owned strong pins for pending finalizable objects
and for the one-cycle Lua 5.0/5.1 weak-key value behavior. Those pins are
subtracted during root discovery; they are not program roots. `GCObject` keeps
the heap state alive, so the heap destructor explicitly clears managed edges
and pins to break heap/object ownership cycles.

Native `std::function` captures remain opaque and are conservatively treated as
external roots. Host code must allocate objects intended to participate in a
heap through `ManagedHeap::make()` or `BytecodeInterpreter::createTable()`.
Direct metatable field assignment bypasses finalizer registration; use
`Table::setMetatable()` with the correct language version.

This remains a compatibility bridge, not the final high-performance object
model. Before automatic or incremental collection, replace use-count root
inference with explicit root handles and audit all runtime object edges.

## Validation and known limitations

The Stage 11 regression suite includes weak values, weak keys, both-weak pairs,
legacy weak-key behavior, ephemeron cycles/fixed points, version-specific
`__mode` parsing, finalizer registration, version availability, reverse order,
error warnings, callable and non-callable handlers, resurrection,
re-registration, VM invocation, shutdown allocation cleanup, and reentrancy
guards.

Not yet implemented:

- userdata and its Lua 5.0–5.5 finalizer behavior;
- weak thread/userdata values and complete type-wide weak semantics;
- string interning/GC;
- a fully explicit host-root API replacing `use_count()`;
- automatic/incremental/generational GC controls;
- Lua standard-library `collectgarbage` integration.

The collector remains stop-the-world and single-threaded. Host multithreading
and parallel/concurrent GC are separate later milestones.

## Stage 12 extension: full userdata finalization

Stage 12 generalizes finalization through `FinalizableObject`, implemented by
both `Table` and `Userdata`. The managed heap snapshots and orders finalizable
objects through that interface; it no longer assumes every finalizable object
is a table.

Full userdata registers a non-nil `__gc` value when
`Userdata::setMetatable()` installs the metatable. Unlike table finalizers,
full-userdata finalizers are supported from Lua 5.0 onward. Their registration
order, temporary collector pin, resurrection, finalizer warnings and shutdown
handling follow the same heap lifecycle as table finalizers.

The `Userdata` metatable is a strong GC edge. Its `userValues` slots are also
strong GC edges. A userdata's optional host storage destructor runs once when
its managed storage is reclaimed or explicitly cleared; it is separate from the
Lua `__gc` metamethod. The host destructor must not throw, and violations are
suppressed during noexcept sweeping.
