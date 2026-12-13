# VM benchmark suite

The VM performance benchmarks live in
`tests/vm/benchmarks/interpreter_benchmarks.cpp` and are
discovered by the recursive source glob in `tests/premake5.lua`.

They benchmark already-constructed bytecode so the timed region measures
interpreter execution rather than source parsing or bytecode generation:

| Workload | Main behavior measured |
|---|---|
| Arithmetic and branch loop | Instruction dispatch, integer arithmetic, comparisons and backward branches |
| Numeric-for loop | The specialised numeric-for preparation and iteration opcodes |
| Table access loop | Managed table creation, keyed writes and reads |
| Bytecode function-call loop | Closure invocation and recursive interpreter call dispatch |
| Native callback loop | Native function lookup, argument transfer, callback invocation and result transfer |

Each benchmark validates its expected result once before entering Catch2's
timed benchmark loop. The bytecode and constants are prepared outside that
loop. This keeps benchmark setup out of the measured region while including
per-execution interpreter construction and teardown consistently.

Run the `[benchmark][vm]` test cases in an optimized build and compare results
using the same compiler, build flags, machine and Catch2 benchmark settings.
Do not compare Debug and Release timings or infer a speedup from source-level
changes alone. Keep each workload semantically stable when using it as a
before/after baseline.
