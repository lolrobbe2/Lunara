# Standard-Library Host Capabilities

## Default-deny model

`StandardLibraryOptions::capabilities` defaults to `HostCapability::None`.
Embedding applications should grant only capabilities that scripts actually
need.

| Capability | Used by |
|---|---|
| `FileRead` | `loadfile`, `dofile`, source-based `require`, package search, file reads and named `io.lines`. |
| `FileWrite` | File writes, `io.write`, `os.remove`, `os.rename`, and temporary-name operations. |
| `ProcessExecution` | `os.execute`, through `processExecutor`. |
| `EnvironmentRead` | `os.getenv`. |
| `EnvironmentWrite` | Reserved for environment-mutating APIs; no current public setter is exposed. |
| `DebugInspection` | Installs the restricted `debug` module. |
| `DynamicLibraries` | `package.loadlib`, through `dynamicLibraryLoader`. |
| `LocaleChange` | `os.setlocale`, through `localeHandler`. |
| `HostExit` | `os.exit`, through `exitHandler`. |
| `ChunkCompilation` | `load`, `loadstring`, `loadfile`, `dofile`, and source module loading. |
| `BytecodeDump` | `string.dump`, through `bytecodeDumper`. |

Some operations have parameter-dependent permissions. For example, `io.open`
checks `FileRead` for read modes and `FileWrite` for write modes. The API
catalogue cannot represent an either/or capability requirement for such a
function; the function is present, and the operation checks its requested mode.

## Host adapters

- `output` receives print/write output.
- `input` supplies input lines to input-based I/O and default-input chunk paths.
- `sourceReader` can read source text for file loading and source module search.
- `moduleResolver` can supply already-built host modules.
- `dynamicLibraryLoader` resolves a native library symbol and returns a Lunara
  callable; Lunara does not perform native loading itself.
- `processExecutor` receives the command and returns a host-defined status.
- `exitHandler` receives the requested status; it should not return unless the
  host intends `os.exit` to return.
- `chunkCompiler` converts source text to a Lunara closure or native callable.
- `bytecodeDumper` serializes a closure for `string.dump`.
- `localeHandler` implements a host-approved locale operation without Lunara
  changing the process-wide locale directly.

Callbacks are trusted host code. In particular, a custom `sourceReader` or
`moduleResolver` is not sandboxed by Lunara's filesystem path checks; it must
apply its own policy.

## File sandbox

Without a custom source reader, file access resolves paths against
`fileRoot`, canonicalizes candidate paths, and rejects paths outside the root.
The default root is the process current working directory. Applications should
set it explicitly for sandboxed execution.

The filesystem checks are defense-in-depth, not a substitute for OS-level
sandboxing. Hosts executing hostile code should use operating-system isolation
and restrict the process's filesystem permissions too.

## Deferred

No standard-library function starts an OS process directly, calls `std::exit`,
or mutates the process locale without going through a supplied host callback.
OS-level multithreading remains a later project milestone. Lua coroutines are a
separate feature and remain Stage 15.
