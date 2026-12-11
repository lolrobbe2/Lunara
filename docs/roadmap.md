# Lunara Development Roadmap

This roadmap records the agreed milestone order. Stage completion means the
stage package exists and its documented tests passed in the generation
environment; it does not mean full conformance to every official Lua release
unless differential conformance has also been run.

| Stage | Milestone | Status |
|---:|---|---|
| 1 | Version-aware lexer foundation | Implemented earlier |
| 2 | String literal decoding | Implemented earlier |
| 3 | AST and parser foundation | Implemented earlier |
| 4 | Semantic analysis and name resolution | Implemented earlier |
| 5 | Bytecode IR and builder | Implemented earlier |
| 6 | AST-to-bytecode compiler | Implemented earlier |
| 7 | Bytecode lowering and validation | Implemented earlier |
| 8 | Bytecode interpreter | Implemented earlier |
| 9 | Metamethod dispatch | Implemented earlier |
| 10 | Managed heap and cycle collection foundation | Implemented earlier |
| 11 | Weak tables, ephemerons and finalizer lifecycle | Implemented earlier |
| 12 | Runtime type model and userdata | Implemented earlier |
| 13 | Numeric and conversion semantics | Implemented earlier |
| 14 | Versioned standard-library modules | Initial implementation complete; conformance gaps documented |
| 15 | Lua coroutines and suspended VM frames | Next |
| 16 | Differential conformance, fuzzing and CI | Planned |
| 17 | JIT compiler using the existing AsmJit submodule | Planned |
| 18 | AOT compiler, debugger, bundler and CLI completion | Planned |
| 19 | Host-level multithreading and runtime-state coordination | Planned |

## Ordering constraints

- Do not start the JIT before the bytecode execution contract, runtime value
  semantics, GC safepoints and conformance tests are stable. AsmJit remains
  deferred to Stage 17.
- Lua coroutines are not OS threads. Stage 15 adds resumable VM frames to one
  interpreter; it does not add host-level parallel execution.
- Host-level multithreading remains Stage 19. Before then, mutable VM, heap,
  registry and standard-library state must be treated as single-thread-owned.
- Stage 16 needs differential tests against official Lua 5.0–5.5 executables,
  not just internal unit tests. It should quantify each known library gap and
  prevent compatibility regressions.
- The current `shared_ptr::use_count()` GC-root inference is transitional and
  must be replaced with explicit roots before considering concurrent or
  incremental collection.
