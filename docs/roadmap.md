# Lunara development roadmap

This roadmap records the intended dependency order. Milestones can overlap only
when their interfaces are stable; later features should not be pulled forward
in a way that destabilizes the interpreter, runtime ownership model or bytecode
contract.

## Current status

- Stages 1–9: lexer, string decoder, AST/parser, semantic analysis, bytecode IR,
  AST-to-bytecode compiler, completed lowering, initial VM, and table-owned
  metamethod dispatch. These stages are integrated incrementally; always use
  the actual repository source as the authority for what is present.
- Stage 10: managed heap and explicit tracing cycle collection. This stage is
  delivered in `lunara-runtime-stage10.zip`; integration into the user's actual
  Visual Studio/Premake workspace remains to be verified.

## Planned sequence

### Stage 11 — GC lifecycle, weak tables and finalizers

- Define Lua-version-specific weak-key and weak-value semantics, including
  ephemeron processing where required.
- Add finalizable-object registration and `__gc` execution.
- Specify finalizer ordering, errors, resurrection and interaction with
  collection before implementing the callback queue.
- Ensure finalizers cannot run from inside a partially mutated collection pass.
- Add deterministic tests for weak references, resurrection, finalizer errors
  and repeated collection.

### Stage 12 — Complete runtime type model and type-wide metatables

- Add the type registry for strings, numbers, booleans, functions and other
  runtime categories where the selected Lua version supports the behavior.
- Add userdata/light-userdata representation where needed by the supported
  language/API surface.
- Define object identity, type conversion and lifetime behavior before exposing
  new host APIs.
- Revisit native callback ownership so its captured references can be rooted
  explicitly instead of relying on conservative `shared_ptr::use_count()`
  inference.

### Stage 13 — Numeric and conversion conformance

- Implement version-specific integer/float representation and conversion.
- Verify overflow, wraparound, integer division, modulo, shifts, bitwise
  operations, mixed numeric comparisons, string-to-number conversion and
  numeral parsing against Lua 5.0 through the latest supported release.
- Keep source numeral spelling until the correct version-specific conversion
  occurs; do not assume one numeric model fits every language version.
- Add boundary/property tests for 32/64-bit limits, NaN, infinities, signed zero
  and large integer/float comparisons.

### Stage 14 — Standard libraries

Implement libraries as versioned modules on stable runtime primitives:

1. Base library and error/assert/protected-call behavior.
2. Coroutine library after coroutine/thread state semantics are specified.
3. Table and string libraries, with version-appropriate behavior.
4. Math library and random-state design.
5. UTF-8 library only for versions that define it, plus package/io/os/debug as
   separately scoped modules with host capability and security boundaries.

Do not expose unsupported functions merely because another Lua release has
those functions. Every library API needs a version availability test.

### Stage 15 — Coroutines and execution-state isolation

- Add Lua coroutines as language/runtime-level resumable execution contexts.
- Define suspended call frames, yieldable native functions, error propagation
  across resume boundaries, and to-be-closed cleanup.
- Keep this distinct from host-level OS threads and parallel execution.
- Ensure VM state can be resumed safely without recursive `execute()` on the
  same interpreter instance.

### Stage 16 — Conformance and end-to-end testing

- Build a versioned test harness for lexer, parser, compiler, VM and standard
  library behavior.
- Compare behavior against official Lua reference runtimes in test-only jobs
  where available; Lunara must not acquire a runtime dependency on upstream Lua.
- Add fuzzing for source parsing, bytecode verification and runtime operations.
- Run Premake/Visual Studio/MSVC builds and sanitizer builds in CI.
- Do not claim a Lua version is supported until its defined test suite passes.

### Stage 17 — JIT backend using AsmJit

- Only begin after interpreter semantics and bytecode contracts are stable.
- Preserve the bytecode interpreter as the reference execution path and fallback.
- Add hotness/profiling counters, trace or function compilation policy, guards,
  deoptimization and runtime helper calls.
- Keep AsmJit behind a dedicated JIT target/backend; do not couple the compiler's
  AST or bytecode IR to AsmJit types.
- Validate JIT results against interpreter results for each supported Lua
  version. AsmJit remains the existing Git submodule dependency.

### Stage 18 — AOT, debugger, bundler and CLI completion

- AOT should consume the stable bytecode/IR or a documented lower-level form.
- Debugger hooks should be designed around VM safepoints and source maps.
- Bundling should define module/resource layout and reproducible output.
- CLI should expose explicit compatibility-version selection and useful
  diagnostics. Keep each tool independently testable.

### Stage 19 — Host-level multithreading

- Design independent interpreter states and ownership boundaries first.
- Decide whether any objects may be shared across states and how messages/values
  cross those boundaries; do not share raw mutable tables by default.
- Specify GC interaction, native callback rules, thread shutdown and error
  propagation before introducing locks or atomics.
- Keep host multithreading separate from Lua coroutines.
- Add stress/race tests and thread sanitizers. Do not retrofit ad-hoc locking
  into the current single-threaded interpreter.

## Architectural guardrails

- Compatibility target remains Lua 5.0 through the latest supported release.
- Language version, patch release and Lunara bytecode format version are
  separate concepts.
- Headers stay beside implementation files under `src/`; Visual Studio filters
  are virtual `vpaths`, not physical header directories.
- Keep the dependency direction `lunara-vm -> lunara-runtime` and
  `lunara-vm -> lunara-compiler`; runtime must not depend on compiler or VM.
- Keep the bytecode IR independent from the JIT backend.
- JIT/AsmJit and host-level multithreading are later milestones, not part of
  current runtime/GC work.
- Every public API should have Doxygen comments and every behavioral addition
  should include Catch2 tests.
- Distinguish tests run with a local test shim from tests run with the actual
  Catch2, Premake, Visual Studio and MSVC toolchain.
