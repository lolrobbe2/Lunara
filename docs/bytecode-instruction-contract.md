# Lunara Bytecode Instruction Contract

This document specifies the operand layouts emitted by the Stage 7 compiler.
It is the contract for the future bytecode interpreter. Stage 7 produces and
validates bytecode; it does not execute these instructions.

The IR is Lunara's own register-based format. It is not compatible with Lua's
native binary chunks or with the instruction encoding of any Lua implementation.

## Operand types

Each instruction has three typed operands (`A`, `B`, and `C`). An operand is
one of:

- **Register**: index into the current function's virtual register frame.
- **Constant**: index into the current function's constant pool.
- **Upvalue**: index into the current function's upvalue descriptor list.
- **Function**: index into the current function's nested prototype list.
- **Immediate**: signed integer parameter.
- **Jump offset**: signed offset relative to the instruction immediately after
the jump (`target = pc + 1 + offset`).

Unused operands must be empty. Jump targets may point to the instruction just
past the end of the function, representing its implicit exit.

## Function and register conventions

- Registers are zero-based.
- Function parameters occupy the first `parameterCount` registers.
- A nested function's `UpvalueDescriptor` selects either a parent register
  (`isLocal == true`) or an upvalue in the parent function (`isLocal == false`).
- `maxRegisterCount` is the frame size required by the function.
- A **current top** is maintained for open result ranges. It is an exclusive
  end boundary: the open range beginning at register `R` contains `R` through
  `top - 1`.
- An immediate count of `-1` means an open range extending to the current top.
  Non-negative counts are fixed lengths.
- The compiler uses a function register as the base for call arguments and
  results. A call's function is at `A`, and its explicit arguments begin at `A+1`.

The exact storage type used for Lua numbers, integer/float coercion, and values
will be defined by the runtime value model. The IR retains numeric literal
source spelling in its constants for now.

## Data movement and values

| Opcode | Operand contract | Meaning |
|---|---|---|
| `Nop` | no operands | No operation. |
| `LoadNil` | `A=destination register`, `B=count` | Writes nil to `count` consecutive registers beginning at `A`. |
| `LoadBoolean` | `A=destination`, `B=0 or 1` | Writes the boolean value. |
| `LoadConstant` | `A=destination`, `B=constant index` | Loads a constant-pool value. |
| `Move` | `A=destination`, `B=source` | Copies one register value. |
| `MoveRange` | `A=destination`, `B=source`, `C=count` | Copies a fixed or open register range. Open copies are overlap-safe and set the current top to the end of the destination range. |
| `Vararg` | `A=destination`, `B=count` | Copies fixed or all extra arguments of the current variadic function. `B=-1` requests all extras and opens the result range. |
| `VarargCount` | `A=destination` | Writes the number of extra arguments passed to the current variadic function. |
| `NewTable` | `A=destination`, `B=array capacity`, `C=hash capacity` | Creates a table. Capacities are allocation hints, not observable semantic limits. |

## Variables and tables

| Opcode | Operand contract | Meaning |
|---|---|---|
| `GetUpvalue` | `A=destination register`, `B=upvalue index` | Reads an upvalue. |
| `SetUpvalue` | `A=upvalue index`, `B=source register` | Writes an upvalue. |
| `GetGlobal` | `A=destination`, `B=name constant` | Reads a global using the legacy global-environment model (Lua 5.0–5.1). |
| `SetGlobal` | `A=name constant`, `B=source` | Writes a global using the legacy global-environment model (Lua 5.0–5.1). |
| `GetTable` | `A=destination`, `B=table`, `C=key` | Reads `table[key]`. |
| `SetTable` | `A=table`, `B=key`, `C=value` | Writes `table[key] = value`. |
| `GetField` | `A=destination`, `B=table`, `C=string constant` | Reads a named field. |
| `SetField` | `A=table`, `B=string constant`, `C=value` | Writes a named field. |
| `Self` | `A=destination function`, `B=receiver`, `C=method-name constant` | Looks up the method and writes the receiver to `A+1`; used for colon calls. |
| `SetList` | `A=table`, `B=first one-based array index`, `C=first value register` | Writes consecutive values beginning at index `B`. If the current top is open, it consumes `C..top-1` and restores the top to `A+1`. |

For Lua 5.2 and later, global-name operations are emitted as ordinary
`GetField`/`SetField` operations against the semantically resolved lexical
`_ENV` binding. The dedicated `GetGlobal`/`SetGlobal` operations are reserved
for the older global environment model.

## Arithmetic, logic, and comparisons

All arithmetic, bitwise, concatenation, and comparison instructions use:

- `A`: destination register.
- `B`: left operand register.
- `C`: right operand register.

The unary instructions use `A=destination`, `B=source`, with `C` unused.

Binary opcodes are `Add`, `Subtract`, `Multiply`, `Divide`, `FloorDivide`,
`Modulo`, `Power`, `BitwiseAnd`, `BitwiseOr`, `BitwiseXor`, `ShiftLeft`,
`ShiftRight`, `Concatenate`, `Equal`, `NotEqual`, `Less`, `LessEqual`,
`Greater`, and `GreaterEqual`.

Unary opcodes are `Negate`, `LogicalNot`, `BitwiseNot`, `Length`.

These instructions identify the operation, but the runtime must implement the
selected Lua version's numeric model, metamethod lookup, coercions, comparison
rules, and error behaviour. For example, Stage 7 does not yet define the final
integer/float representation or arithmetic overflow policy.

## Control flow

| Opcode | Operand contract | Meaning |
|---|---|---|
| `Jump` | `A=relative jump offset` | Unconditional branch. |
| `JumpIfFalse` | `A=condition register`, `B=relative offset` | Branches when the value is false or nil. |
| `JumpIfTrue` | `A=condition register`, `B=relative offset` | Branches when the value is neither false nor nil. |

Offsets are relative to the instruction after the branch. Logical `and`/`or`
use these conditional branches and preserve the selected operand value rather
than forcing a boolean result.

## Calls, returns, and closures

| Opcode | Operand contract | Meaning |
|---|---|---|
| `Call` | `A=function and result base`, `B=argument count`, `C=result count` | Calls the function in `A`. Arguments begin at `A+1`. `B=-1` consumes arguments through current top. `C=0` discards results; `C=-1` writes all results and leaves an open result range at `A`. |
| `TailCall` | `A=function and argument base`, `B=argument count` | Calls and replaces the current frame; `B=-1` consumes arguments through current top. Must not be emitted while a to-be-closed local is active. |
| `Return` | `A=first result`, `B=result count` | Returns a fixed number of values, or all values through current top when `B=-1`. `B=0` returns no values. |
| `Closure` | `A=destination`, `B=nested function index` | Creates a closure using the child prototype's upvalue descriptors. |

The interpreter must apply the selected Lua version's argument adjustment,
result adjustment, call-frame limits, error propagation, and metamethod call
rules. Tail-call frame replacement must preserve debugging/traceback behaviour
required by Lunara's selected compatibility policy.

## Numeric `for`

The numeric loop uses four consecutive registers beginning at `A`:

| Register | Role |
|---|---|
| `A` | Internal current index. |
| `A+1` | Loop limit. |
| `A+2` | Step. |
| `A+3` | Visible loop variable for the current iteration. |

`NumericForPrepare` and `NumericForLoop` use `A=base`, `B=boolean result
register`, and an unused `C`.

- `NumericForPrepare` converts/validates the initial value, limit, and step
  according to the selected Lua version, initializes the first visible value,
  and writes whether the first iteration should execute.
- `NumericForLoop` closes any captured upvalue for the previous iteration's
  visible variable at `A+3`, advances the index, checks the bound, updates the
  visible value for the next iteration, and writes whether another iteration
  should execute.

The runtime still has to implement the exact version-specific numeric loop
rules, including integer preservation in Lua 5.3+, float conversion, zero-step
errors, and integer overflow termination.

## Generic `for`

The generic loop uses four consecutive control registers beginning at `A`:

| Register | Role |
|---|---|
| `A` | Iterator function. |
| `A+1` | Iterator state. |
| `A+2` | Current control value. |
| `A+3` | Closing value (nil for Lua 5.0–5.3). |
| `A+4...` | Results mapped to loop variables. |

`GenericForCall` uses `A=base`, `B=number of loop variables`, and an unused `C`.
It closes captured loop-variable upvalues from the previous iteration before
calling the iterator with state and control values. It writes the requested
number of results beginning at `A+4`.

`GenericForLoop` uses `A=base`, `B=boolean result register`, and an unused `C`.
If the first result at `A+4` is not nil, it copies that result to the control
register `A+2` and writes true; otherwise it writes false.

Lua 5.4 and later use the fourth control value as a to-be-closed value. The
compiler emits `ToBeClosed A+3` for this value; loop exit, `break`, and normal
scope exit must close it.

## Closing and scope unwinding

| Opcode | Operand contract | Meaning |
|---|---|---|
| `ToBeClosed` | `A=register` | Marks the value in `A` as a to-be-closed value for the current dynamic scope. Requires Lua 5.4+. |
| `Close` | `A=first register to close` | Closes to-be-closed values and captured open upvalues at or above `A`, in reverse declaration order. |
| `CloseUpvalues` | `A=first register to close` | Legacy capture-only close operation retained in the enum; new Stage 7 compiler output uses `Close`. |

`Close` can invoke user-defined close metamethods and can itself fail. The
interpreter must define and implement how close errors interact with an already
active error, how all remaining values are closed after a failure, and how the
error object is supplied to the closing method. Those runtime error-unwinding
rules are not implemented in the compiler stage.

## Structural verifier scope

The Stage 7 `BytecodeVerifier` checks operand references, register/pool indices,
jump destinations, and the principal operand schemas for open-range, call,
loop, list-write, and close operations. It is not yet a full data-flow verifier:
it does not prove register initialization, stack/top correctness on every
control-flow edge, type correctness, or semantic validity of every opcode.

## Versioning and implementation status

`BytecodeChunk::languageVersion` selects Lua language semantics. The independent
`BytecodeFormatVersion` identifies Lunara's internal IR layout. The current
format version is an in-development marker, not a promise of stable persisted
bytecode compatibility. Increment the format version if a later incompatible
change is made after serialization is introduced.
