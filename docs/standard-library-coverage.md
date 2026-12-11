# Standard-Library Coverage and Gaps

Stage 14 supplies the following implemented library surface. This document is
intentionally explicit: a module being present does not imply full Lua 5.0–5.5
standard-library compatibility.

## Implemented modules

- **Base:** type and conversion, assertions/errors, raw table access,
  metatable access, iteration helpers, protected calls, `print`, simplified
  garbage-collection control, versioned `select`, versioned `warn`, legacy
  `unpack`, and host-adapted `load`/`loadstring`/`loadfile`/`dofile`.
- **Table:** `concat`, `insert`, `remove`, `sort`; Lua 5.0 legacy
  `getn`/`setn`/`foreach`/`foreachi`; Lua 5.1 `maxn`; Lua 5.2 `pack`/`unpack`;
  Lua 5.3 `move`; Lua 5.5 `create`.
- **String:** byte/string conversion, substring/search, case conversion,
  repetition/reversal, matching, substitution, formatting, iteration, and
  versioned binary pack/unpack. `string.dump` uses a host serializer callback.
- **Math:** common trigonometric/exponential functions, min/max, rounding,
  modular functions, integer introspection and unsigned comparison where
  available, and per-interpreter pseudo-random state.
- **UTF-8:** `char`, `charpattern`, `codes`, `codepoint`, `len`, and `offset` for
  Lua 5.3+.
- **Package:** legacy Lua 5.0 `_LOADED`/`require`; for 5.1+, package tables,
  preload and searcher tables, host module resolution and sandboxed source
  search; `searchpath` for 5.2+; adapter-based `loadlib` for 5.1+.
- **I/O:** sandboxed `open`, file handle `close`/`flush`/`read`/`write`/`seek`/
  `lines`, input/output callback-backed `read`/`write`/`lines`, and `type`.
- **OS:** clock/date/time functions, environment reads, file remove/rename,
  process execution, host exit, locale adapter, and temporary-name adapter.
- **Debug:** restricted metatable, registry, traceback, info, and versioned
  userdata user-value functions; the module is opt-in.

## Known compatibility gaps

### Base and loading

- `load` currently accepts source strings only, not reader functions.
- Binary chunk loading is not supported; mode validation is text-only.
- Custom chunk environments are not supported by the host compiler adapter.
- Legacy environment functions and auxiliary globals not listed in the
  catalogue (for example `getfenv`/`setfenv`/`module`) are not implemented.
- `collectgarbage` exposes the project's current explicit/manual collector
  adapter, not every official Lua GC mode and tuning option.

### String and math

- The Lua pattern engine currently translates a supported pattern subset to
  `std::regex`; `%b` balanced matching and `%f` frontier assertions are not
  implemented. Exact Lua pattern edge cases need differential tests.
- `std::regex` can have poor worst-case complexity. Do not treat it as a
  hardened engine for arbitrary hostile patterns until it is replaced or
  bounded.
- `math.random` uses `std::mt19937_64`; random sequences are not the same as
  official Lua builds and should not be used where deterministic Lua PRNG
  compatibility matters.
- Exact per-version floating formatting and `string.format` compatibility are
  not complete.

### Package, I/O, OS, debug

- `package` has no built-in native C searcher. Dynamic symbol loading is
  delegated to `dynamicLibraryLoader`.
- `io.stdin`, `io.stdout`, `io.stderr`, `io.input`, `io.output`, `io.close`,
  `io.flush`, and `io.tmpfile` are not implemented. The host supplies input and
  output callbacks instead.
- `io.read` currently implements a line-based input adapter, not every Lua
  format (`*n`, `*a`, `*l`, `*L`) for standard input. File-handle read supports a
  limited format subset.
- `debug` is not the complete official debug library. Hooks, local/upvalue
  mutation and stack-level compatibility are not implemented.
- `os.execute`, `os.exit`, `os.setlocale`, and `package.loadlib` require host
  callbacks. They do not execute native host behavior by default.

### Cross-stage runtime work

- Coroutine library functions are Stage 15, after resumable VM frames exist.
- More complete API and behaviour comparison against official Lua 5.0–5.5
  builds belongs to Stage 16's conformance suite.
- JIT/AsmJit remains Stage 17; AOT/debugger/bundler/CLI completion Stage 18;
  host-level multithreading Stage 19.
