# Lunara managed memory contract — Stage 10

## Scope

Stage 10 introduces the first managed-object heap and an explicit tracing
collector. It integrates with the existing `Value` representation and VM
allocation paths without changing the bytecode format or replacing the public
`std::shared_ptr`-based object handles.

This is an incremental memory-management foundation, not a fully autonomous
Lua garbage collector. Collection is explicit and must be requested at a VM
safepoint. Automatic scheduling, finalizers, weak tables and userdata are later
milestones.

## Managed objects

The following types derive from `runtime::GCObject`:

- `Table`: traces its metatable, table-valued keys, closure-valued keys,
  native-function keys, and all values in its entries.
- `Closure`: traces its captured upvalue cells.
- `UpvalueCell`: traces its closed value. Open upvalue cells point into a live
  frame; those register values are treated as external roots while the frame is
  active.
- `NativeFunction`: its `std::function` callback may contain arbitrary C++
  captures. Those captures are not introspectable, so their referenced objects
  conservatively appear as external roots rather than being traced as heap edges.

VM-created tables, closures, upvalue cells and registered native functions are
allocated through `ManagedHeap::make`. Host code that creates a table intended
to participate in this interpreter's collection should use
`BytecodeInterpreter::createTable()` rather than `std::make_shared<Table>()`.
Objects allocated outside a `ManagedHeap` are not registered or swept by it.

## Root discovery and collection

For compatibility with the current `shared_ptr` Value API, this collector
counts strong references:

1. It locks the weak registry entries and temporarily holds one strong handle
   to every live registered object.
2. Each managed object reports its outgoing managed-object references through
   `GCObject::trace`.
3. For each object, the collector subtracts the number of traced internal
   incoming references and its one temporary collector handle from
   `shared_ptr::use_count()`.
4. Any remaining strong references are treated as external roots.
5. It marks all managed objects reachable from those roots.
6. It calls `clearReferences()` on every unmarked object, breaking cycles among
   unreachable registered objects.
7. After temporary handles are released, objects whose ownership has expired
   are removed from the weak registry.

This is deliberately conservative. References hidden in native callback
captures, in unmanaged C++ objects, or in untraced host structures are treated
as roots. This can retain memory that could theoretically be reclaimed, but it
must not free an object that host code still references.

## VM integration

`BytecodeInterpreter` owns a `runtime::ManagedHeap`. The VM now uses it for:

- the persistent global environment table;
- tables created by `Opcode::NewTable`;
- bytecode closures, including the root chunk closure;
- captured and closed upvalue cells;
- native functions installed through `registerNative`.

Host applications can call:

```cpp
runtime::GarbageCollectionStats stats = interpreter.collectGarbage();
```

`collectGarbage()` must only be called when the interpreter is at a safepoint:
no bytecode instruction or native callback may be executing. The interpreter
rejects a collection request made during `execute()` with `std::logic_error`.
The interpreter is single-threaded, and the collector is not thread-safe. It
does not run automatically during bytecode execution in this stage.

The returned statistics include live objects before collection, external root
count, marked reachable count, objects whose references were cleared, objects
whose shared ownership expired, and remaining live managed objects.

## Lifetime rules

- The heap registry stores weak references and does not itself keep objects
  alive.
- Each managed object retains the heap state so its registration metadata
  remains valid while the object outlives the interpreter wrapper.
- A `Value`, `TablePtr`, `ClosurePtr`, or native handle held by host code is an
  external root while that handle remains alive.
- An object allocated outside the heap is never swept by this heap.
- Native callback captures are conservatively rooted and can prevent cycle
  reclamation. Do not rely on this as a permanent object-lifetime policy; a
  future native-handle/root API should make these references explicit.
- `clearReferences()` must be idempotent and `noexcept`; it must not invoke Lua
  code or finalizers.

## Known limitations

- Collection is explicitly requested; there is no allocation threshold or
  incremental/step collector yet.
- Root inference relies on `shared_ptr::use_count()` and complete tracing of
  managed-to-managed references. This is a migration bridge, not the intended
  long-term representation for a high-performance VM.
- References captured inside `std::function` or hidden in host structures are
  conservatively treated as roots. Such captures can retain otherwise
  unreachable cycles.
- Objects allocated outside the interpreter's heap are not managed by it.
- Finalizers (`__gc`), finalizer ordering/resurrection, weak-value and weak-key
  tables, userdata and thread objects are not implemented.
- The collector is stop-the-world and single-threaded. There are no concurrent
  or parallel GC phases.
- Collection does not make the interpreter reentrant or thread-safe.

## Next memory/runtime milestones

1. Replace `use_count` root inference with explicit root handles and a fully
   audited object-edge graph.
2. Add weak tables and their ephemeron semantics, version by version.
3. Add finalizer registration, `__gc` invocation, object resurrection rules and
   deterministic finalizer queue processing.
4. Introduce userdata and type-wide metatables, then integrate them with GC.
5. Add allocation accounting and automatic collection thresholds; consider
   incremental collection only after stop-the-world semantics are stable.
6. Add stress tests, randomized graph tests, and Lua-version-specific conformance
   tests before changing the collector's scheduling model.

Host-level multithreading remains a later, separate milestone. The collector
must not be treated as thread-safe or parallelized as part of this stage.
