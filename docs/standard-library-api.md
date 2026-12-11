# Versioned Standard-Library API

## Design

Every library function is registered through `LibraryContext`. It receives one
`LuaVersion` and one `StandardLibraryOptions` object for the lifetime of that
installation. Version checks are applied while registering functions, not
spread across individual VM call sites.

`apiCatalog()` is the central catalogue for the implemented public surface.
Each `ApiEntry` records:

- library name (`_G`, `table`, `string`, `math`, `utf8`, `package`, `io`, `os`,
  `debug`, or `file` for file-handle methods);
- API field name;
- first supported language version;
- last supported language version (the public structure currently calls this
  `removedAfter`, with an inclusive upper bound);
- host capability required by the entry, when there is one fixed requirement.

The API profile distinguishes language availability from host permission:

| Query | Meaning |
|---|---|
| `profile.has(lib, name)` | The catalogue says the field exists in this Lua version. |
| `profile.enabled(lib, name)` | It exists and the capability declared for that entry is granted. |
| `profile.available()` | All catalogue entries available in this language version. |
| `profile.enabledEntries()` | Entries available and permitted by the supplied capability set. |

`enabled()` is a capability query, not a promise that an optional host callback
has been configured. For callback-backed services, the runtime also checks that
the callback exists when the function is called.

## Version highlights

The catalogue and registration functions encode the following notable changes:

| Lua version | Standard-library differences represented |
|---|---|
| 5.0 | Legacy `string.gfind`, global `unpack`, legacy table helpers, `math.mod`, `_LOADED`/legacy `require` model; no `package` table. |
| 5.1 | `string.gmatch`, `package` table and `package.loaders`, `table.maxn`, `loadstring`, global `unpack`; `math.fmod` replaces the older `math.mod` name. |
| 5.2 | `load`, `package.searchers`, `package.searchpath`, `table.pack`/`table.unpack`, `rawlen`, and `pairs` support for `__pairs`. |
| 5.3 | `utf8`, `string.pack`/`packsize`/`unpack`, `table.move`, integer-aware math functions, and the 5.3 numeric model. |
| 5.4 | `warn`, and indexed userdata debug access (`getiuservalue`/`setiuservalue`) replaces the earlier singular user-value API. |
| 5.5 | `table.create` and the current 5.5 API profile. |

This matrix is a guide to important changes, not a complete list of every
library field in each Lua release. The `apiCatalog()` table is the authoritative
implemented subset in this codebase. Official Lua reference manuals remain the
compatibility source of truth.

## Installing

`installStandardLibraries(interpreter, version, options)` installs the base,
table, string, and math libraries, then installs UTF-8 for Lua 5.3+, package
according to the selected version, and the I/O and OS modules. The debug module
is installed only when `DebugInspection` is granted. Lua 5.0 receives its legacy
`require` and `_LOADED` setup instead of a `package` global.

The coroutine library is intentionally omitted from Stage 14. It requires a VM
that can suspend and resume execution frames and is implemented in Stage 15.
