# Lunara managed memory contract — Stages 10–11

## Scope

Stage 10 introduced the first managed-object heap and explicit tracing cycle
collection. Stage 11 extends it with weak tables, Lua 5.2+ ephemeron handling,
table finalizers, resurrection, finalizer warnings, and interpreter shutdown.
The implementation still uses the public `std::shared_ptr`-based object handles;
this is a migration bridge, not the intended high-performance heap design.

Collection is explicit, stop-the-world, single-threaded, and restricted to VM
safepoints. There is no automatic scheduling, incremental/generational mode,
concurrent collection, or host-thread safety.

## Managed objects

The currently managed types are:

- `Table`: traces its metatable and strong table entries. Its `traceAll()` also
  reports weak key/value handles for internal root-count accounting.
- `Closure`: traces captured upvalue cells.
- `UpvalueCell`: traces its closed value. Open cells refer to live registers;
  active frames keep those register values alive.
- `NativeFunction`: callback captures are opaque to the collector and remain
  conservative roots.

VM-created objects and host objects intended to participate in collection must
be created through `ManagedHeap::make()` or a corresponding interpreter factory
such as `BytecodeInterpreter::createTable()`. Objects created independently with
`std::make_shared` are not registered or swept by this heap.

## Root discovery and collection

For compatibility with the current `Value` API, root discovery still relies on
`shared_ptr::use_count()`:

1. Lock the weak registry and retain a temporary handle to every live object.
2. Call `traceAll()` to count every internal managed-to-managed shared handle,
   including weak table entries.
3. Subtract internal references, the temporary snapshot handle, and explicit
   collector-owned pins from each object's use count.
4. Treat any remaining handle as an external root.
5. Mark the strong graph using `trace()`, which excludes weak table edges.
6. Iterate Lua 5.2+ ephemeron tables to a fixed point: a weak-key/strong-value
   entry marks its value only when its key is already reachable.
7. Identify unreachable finalizable tables, retain them and their strong graph,
   and repeat ephemeron processing for those newly retained objects.
8. Clear dead weak entries and invoke eligible finalizers after graph mutation
   is complete.
9. Clear references in other unreachable objects, release temporary handles,
   and prune expired registry entries.

This root model is conservative. References hidden in native callback captures
or untraced host structures can be interpreted as external roots and retain
otherwise unreachable cycles. It must not be used as evidence that the object
model is thread-safe or ready for automatic/concurrent collection.

## Weak tables

Weakness is read from the metatable's `__mode` field at collection time. Weak
keys and weak values are supported for managed tables, table-valued keys,
closures, and native functions. Primitive values are not collected. Strings are
currently byte-string values rather than individually managed heap objects, so
they are not removed as weak values in this implementation.

Version rules:

- Lua 5.0–5.3: `__mode` is interpreted by the presence of the `k` and `v`
  characters, matching those manuals.
- Lua 5.4–5.5: the recognized mode strings are exactly `k`, `v`, and `kv`.
  Other strings currently produce a strong mode; diagnosing invalid `__mode`
  values is still a conformance item.
- Lua 5.0/5.1 weak-key tables retain strong values for the current collection
  cycle. Lunara models the additional lifetime with a collector-owned deferred
  handle that does not count as a program root; it is released during the next
  collection.
- Lua 5.2+ weak-key/strong-value tables are ephemerons. Processing repeats
  until no new value becomes reachable, because one ephemeron value can make a
  key in another ephemeron reachable.
- If either collectable side of a weak-key/weak-value entry dies, the whole pair
  is removed.
- Resurrected/finalizing objects are removed from weak values before their
  finalizers run, but their weak-key entries are retained until a later cycle.
  A weak table itself being finalized is left intact for its callback and may
  only be fully cleaned on a later collection.

Lua 5.4 and 5.5 specify `__mode` as one of the canonical strings `k`, `v`, or
`kv`; Lua 5.0–5.3 manuals describe character containment. See the versioned
manuals before changing this behavior.

## Finalizers

Lua 5.2 introduced table finalizers. Lua 5.0/5.1 finalizers apply to full
userdata through the C API; userdata is not implemented yet, so the current
runtime only supports table `__gc` finalizers from Lua 5.2 onward.

A table is registered when `Table::setMetatable(metatable, version)` assigns a
metatable that already has a non-nil `__gc`. Adding `__gc` to a metatable after
it has been assigned does not retroactively register the table. The current
`__gc` value is read when the callback runs. Reinstalling a finalizable
metatable after a previous finalization registers another generation.

Eligible tables are ordered by reverse registration order. A candidate and its
strongly reachable graph are retained for the finalizer cycle. Weak values to
objects being finalized are removed before callbacks; weak keys to them are
removed only in a later cycle. Finalizers run after the collector has completed
its mark and weak-entry mutation phases, not from inside graph traversal.

Finalizers execute through the VM callable path, including callable-table
`__call` chains. A non-nil but non-callable `__gc` value produces a call error.
Finalizer failures become warnings in
`GarbageCollectionStats::finalizerWarnings`. They do not replace the program's
runtime error or abort remaining finalizers. Reentrant collection is
rejected. The implementation is single-threaded and does not support yielding
from a finalizer.

`BytecodeInterpreter::close()` runs all remaining registered table finalizers
in reverse registration order, including those still reachable, then clears
managed references and invalidates the interpreter. Objects allocated during a
shutdown finalizer are included in the final clear pass, but newly registered
finalizers are not recursively added to the shutdown invocation snapshot; this
is a remaining close-conformance item. Resurrection cannot extend an object's
lifetime beyond runtime shutdown. The destructor calls `close()` automatically,
but applications should call `close()` explicitly to inspect warnings.

## VM integration and public usage

```cpp
runtime::TablePtr table = interpreter.createTable();
runtime::TablePtr metatable = interpreter.createTable();
(void)metatable->rawSet(runtime::Value("__mode"), runtime::Value("kv"));
table->setMetatable(metatable, runtime::LuaVersion::Lua55);

runtime::GarbageCollectionStats stats = interpreter.collectGarbage();
runtime::GarbageCollectionStats closeStats = interpreter.close();
```

Use `setMetatable()` for the selected language version. The legacy public
`Table::metatable` field remains for compatibility, but direct assignment
bypasses finalizer registration and should not be used by new code.

## Known limitations and next work

- Root inference still uses `shared_ptr::use_count()` rather than explicit root
  handles and a fully audited edge graph.
- Native callback captures remain conservative roots.
- Userdata and its Lua 5.0–latest finalizer behavior are not implemented.
- Type-wide metatables, light userdata, thread values, and weak references to
  those future value types are not implemented.
- Strings are not individually managed or collectable objects.
- Invalid Lua 5.4+ `__mode` values are treated as strong mode rather than
  reported as runtime errors.
- Automatic, incremental and generational collection controls, allocation
  thresholds, and standard-library `collectgarbage` are not implemented.
- The collector remains stop-the-world and single-threaded. No concurrent or
  parallel GC phases are implemented.

The next runtime milestone is the complete type model, type-wide metatables and
userdata. After that come numeric/conversion conformance, standard libraries,
Lua coroutines, broad conformance/fuzzing, JIT/AsmJit, tooling, and finally
host-level multithreading. See `roadmap.md` for the dependency order.

## Stage 12 runtime type additions

`Userdata` is a managed `GCObject`. Its per-instance metatable and each
`userValues` entry are strong edges. Full userdata can also be held as a table
key or value and therefore participates in ordinary mark tracing, weak-key and
weak-value processing, finalization pins, and cycle reclamation.

`LightUserdata` is only a non-owning `void*` value. It is not a `GCObject`, is
never traced or freed by Lunara, and must remain valid under host ownership. It
is hashable as a table key by pointer identity. The host remains responsible for
not exposing a dangling pointer to scripts.

`RuntimeTypeRegistry` stores type-wide metatable handles per interpreter.
Those `shared_ptr` handles currently appear as external roots to the
transitional use-count root detector. Tables and full userdata instead use
per-instance metatables, which are traced from their respective managed objects.
