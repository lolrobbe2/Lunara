# Numeric semantics contract

This document defines the Stage 13 number model shared by the lexer, bytecode
compiler and interpreter. It is an implementation contract, not a claim that
all Lua conformance tests have already passed.

## Version model

| Lua version | Runtime number representation | Numeric syntax |
|---|---|---|
| 5.0 | One binary64 floating-point representation | Decimal numerals |
| 5.1 | One binary64 floating-point representation | Decimal and hexadecimal integer numerals |
| 5.2 | One binary64 floating-point representation | Adds hexadecimal floating-point numerals |
| 5.3–5.5 | Signed 64-bit integer and binary64 float subtypes | Integer/float subtype determined by numeral spelling and range |

Lunara models the standard 64-bit integer / binary64 Lua build. Custom Lua
configurations using 32-bit integers or a different floating-point type are not
represented by this numeric profile.

The `LuaVersion::Lua53` profile follows the post-5.3.2 behaviour in which
out-of-range decimal integer numerals are read as floats. The current language
version enum does not encode Lua patch releases, so early Lua 5.3 patch-level
behaviour is not selectable.

## Value normalization

- In Lua 5.0–5.2, integer values entering a VM register or argument slot are
  normalized to binary64. The runtime's tagged `int64_t` storage is an internal
  host convenience, not a Lua-visible integer subtype in those versions.
- In Lua 5.3+, integer and float tags remain distinct.
- `/` and `^` produce floats in Lua 5.3+; integer `+`, `-`, `*`, `//` and `%`
  retain integer results when both operands are integers.
- Mixed integer/float arithmetic uses binary64 conversion.
- Integer addition, subtraction, multiplication and unary negation use
  modulo-2^64 bit-pattern arithmetic.

## Conversion rules

`NumericSemantics::parseLiteral()` consumes the original unsigned numeral
spelling from the compiler constant pool. Unary signs remain bytecode operators.
`parseString()` additionally accepts an optional sign and surrounding ASCII
whitespace.

Core arithmetic string coercion is enabled for Lua 5.0–5.3 and disabled for
Lua 5.4–5.5. Bitwise operations require integer-convertible operands in Lua
5.3+ and are not available in earlier versions.

A float converts to an integer only if it is finite, mathematically integral,
and within the signed 64-bit range. Mixed integer/float comparisons avoid
rounding the integer to binary64 before comparing.

## Integer arithmetic

- Integer overflow wraps modulo 2^64.
- Integer floor division rounds toward negative infinity.
- Integer modulo has the sign of the divisor.
- `INT64_MIN // -1` follows the signed 64-bit wrap rule and yields
  `INT64_MIN`; the corresponding modulo is zero.
- Shifts are logical, fill with zero bits, and reverse direction for negative
  shift counts. A shift count with magnitude at least 64 produces zero.

Floating-point divide-by-zero follows IEEE-754 behaviour. Integer floor
division and modulo by zero report runtime errors.

## Numeric `for` loops

The VM uses the version-selected numeric model for loop control expressions:

- Lua 5.0–5.2 run numeric loops using binary64 values.
- Lua 5.3 uses an integer loop when the initial value and step are integers.
  The limit is converted to an integer using direction-sensitive rounding.
  The hidden integer control index follows the version's wrapping integer
  arithmetic; a float loop is used when the initial value or step is not an
  integer.
- Lua 5.4+ also select the integer loop from an integer initial value and
  integer step, even when the limit is a float. The limit is rounded toward
  the last integer inside the range. A zero step is an error, and an integer
  loop terminates rather than wrapping its hidden control index on overflow.
- Numeric strings used as control expressions are converted during loop
  preparation. This is separate from ordinary arithmetic string coercion,
  which is disabled in core arithmetic from Lua 5.4 onward.

The VM bytecode contract keeps the initial value, limit, step and visible loop
control variable in adjacent registers. `NumericForPrepare` canonicalizes the
controls and decides whether the loop executes; `NumericForLoop` advances the
hidden control index and reports whether the body should repeat. The Stage 16
conformance harness must still compare edge cases against each supported Lua
reference runtime.

## Formatting

`NumericSemantics::format()` uses locale-independent, round-trippable
`std::to_chars` output. Lua does not require this exact formatting, and the
standard `string.format` library is a separate Stage 14 feature. This helper is
not a replacement for full Lua `tostring` formatting conformance.

## Current limitations

- Numeric semantics assume signed 64-bit integers and IEEE-754 binary64.
- Locale-specific decimal separators are not implemented in the parser.
- Patch-level numeric differences are not separately selectable; the 5.3
  profile uses the post-5.3.2 decimal-overflow rule.
- The complete numeric `for` loop boundary behaviour still needs differential
  testing against every supported Lua reference runtime in Stage 16.
- Full `math`, `string`, `tonumber`, `tostring` and `string.format` library
  surfaces are separate versioned standard-library work in Stage 14.
- Integer/float formatting is deterministic and round-trippable, but not a
  byte-for-byte emulation of every Lua build's `printf` configuration.

## Integration invariants

- The lexer identifies numeral token boundaries but does not choose the final
  numeric tag.
- `NumberConstant` retains the source spelling until the VM applies the
  selected version's `NumericSemantics`.
- The bytecode compiler does not embed host `int64_t` or `double` assumptions
  into the source numeral constant pool.
- VM register reads/writes and incoming arguments normalize values to the
  selected Lua version.
- The JIT backend must call or reproduce this exact contract; AsmJit is not
  included in Stage 13.

## Reference materials used

The compatibility rules should be maintained against the versioned official
manuals and reference implementations:

- Lua 5.0 manual: <https://www.lua.org/manual/5.0/>
- Lua 5.1 manual: <https://www.lua.org/manual/5.1/>
- Lua 5.2 manual: <https://www.lua.org/manual/5.2/>
- Lua 5.3 manual: <https://www.lua.org/manual/5.3/manual.html>
- Lua 5.3.6 VM source (`lvm.c`): <https://www.lua.org/source/5.3/lvm.c.html>
- Lua 5.4 manual, especially §3.3.5: <https://www.lua.org/manual/5.4/manual.html>
- Lua 5.4 VM source (`lvm.c`): <https://www.lua.org/source/5.4/lvm.c.html>
- Lua 5.5 manual: <https://www.lua.org/manual/5.5/manual.html>

The 5.4 manual specifies that integer numeric loops are selected when the
initial value and step are integers, that the limit may be non-integral, that
zero steps are errors, and that integer control values do not wrap on overflow.
The Lua 5.3.6 VM source is useful for its integer loop wraparound and limit
conversion details. These references should be used in Stage 16 differential
conformance work; this document is not a substitute for that test harness.
