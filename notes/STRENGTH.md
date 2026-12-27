# Stage 1.3 — strength reduction and pattern analysis

Shipped inside 1.3 tripar. The compiler release is now 1.4. This note is the strength-reduction rung. A hint is a request on one function. Eval runs it after const-fold and before the unread-write drop. No hint means the multiply stays a multiply. A vector is not rewritten by a hint. `vfmadd` stays refused.

`sera5m/ikitaku` is still not a dependency. It is a reasoner over a read-only graph, not a rewrite of these opcodes. The match is a walk of the bytecode, which is the tree the op table already required. `7etsuo/x86` is still a reference sheet, not a library.

## What a typical atom can become

Only `i32` and `i64`. Floats are not shifted. A signed divide by a power of two is not an arithmetic shift. `x * -1` is not a negate, because the lowest signed value has no positive twin.

| source | cheaper form | exact when | rung |
|---|---|---|---|
| `x + 0`, `0 + x`, `x - 0` | move | the 0 is the last write of that slot | 1, `ident` |
| `x * 1`, `1 * x`, `x / 1` | move | same | 1, `ident` |
| `x * 0`, `0 * x` | constant 0 | same. The other slot was already computed | 1, `ident` |
| `x * 2^k`, `2^k * x` | shift by `k` | `k` is 1 .. width-1, and that immediate has no other use | 1, `mul_pow2` |
| `x * 3`, `x * 5`, `x * 9` | shift and add | the add cannot overflow differently from the multiply. Two's complement wraps, so it is exact, but it is two instructions | 2, not built |
| `x / 2^k` unsigned | logical shift | the language's `/` on a signed atom is toward zero, which a bare shift is not | 2, not built |
| `i * c` along a `do` | add `c` each step | `i` is that loop's index and `c` does not change. This is classical strength reduction | 3, not built |
| `x - x`, reassociation, factoring | constant or a shorter tree | needs the same proof as the witness race. Not a local opcode swap | 4, not built |

`@jit_hint[mul_pow2]`, `@jit_hint[ident]`, `@jit_hint[bit]`, `@jit_hint[mul_small]`, `@jit_hint[shift_fold]`, `@jit_hint[induct]`, and `@jit_hint[all]` are the names. `all` is every one of those. Anything else is rejected at bind. The flow line for that function gains `jit_hint` and the name, so a later edit can see which cheat is live.

## Dictionary

Two different things share the name. The catalogs are [Strength reduction](https://en.wikipedia.org/wiki/Strength_reduction) and the signed-division refusal in [lamina's strength_reduction.rs](https://docs.rs/lamina/0.0.10/src/lamina/mir/transform/strength_reduction.rs.html). LLVM splits them into InstCombine, which is a local peephole, and LoopStrengthReduce, which rewrites an induction variable. Cooper, Simpson, and Vick (1995) is the paper the Wikipedia page cites for the loop form. None of those trees are imported.

Wikipedia's own replacement table is not safe to copy. `x / 2` and `x % 2` are listed as a shift and a mask. On a signed atom those are different operations. Lamina states the counter-examples and refuses the rewrite: `-3 / 2` is `-1`, while an arithmetic shift of `-3` is `-2`. `-7 % 4` is `-3`, while `-7 & 3` is `1`. This language's `/` and `%` round toward zero and keep the sign of the dividend. A bare `sar` rounds toward negative infinity. `ui32` and `ui64` have no amd64 arithmetic row, so the unsigned forms, which would be exact, are not available here either.

A row is possible only when the replacement is the same bits on every `i32` or `i64` value, including the lowest signed value, and it does not skip a failure the original would raise.

| family | pattern | verdict here |
|---|---|---|
| identity | `+ 0`, `- 0`, `* 1`, `/ 1`, `* 0` | built. `ident` |
| power-of-two multiply | `* 2^k` to a shift | built. `mul_pow2` |
| multiply by a small constant | `* 3`, `* 5`, `* 9`, `* 15` as a shift and an add or a subtract | built. `mul_small` |
| bitwise identity | `x \| 0`, `x ^ 0`, `x & -1` to a move. `x & 0` to 0. `x \| -1` to -1. `x ^ -1` to `not` | built. `bit` |
| shift of a shift | `(x << a) << b` to `x << (a + b)`, and the same for `>>` | built. `shift_fold`, only when `a + b` is still inside `0 .. width-1` |
| signed divide or remainder by `2^k` | shift, or a mask | not equivalent. Refused |
| unsigned divide or remainder by `2^k` | logical shift, or `and` with `2^k - 1` | exact, and not an atom this listing multiplies |
| division by an invariant | magic multiply, Granlund and Montgomery | can match toward-zero division, including the lowest-value trap. It needs a wider product than the operand. Not a shift, and easy to get wrong. Not built |
| induction | `c * i` along `do`, `i` stepping by 1, `c` unchanged | built. `induct`, and only when the body has no branch |
| exponent along a loop | `x ** i` as a running multiply | the same idea one level up. `**` is already a loop. Not built |
| `y + 1` to an increment | a shorter opcode | this listing's add of 1 is already that instruction. Nothing to rewrite |
| float `* 2` to an add | `x + x` | same result for finite `f64`, and `mulsd` is not a more expensive class than `addsd` here. Not a win |
| float division by a constant | a multiply by a reciprocal | a different rounding. Refused. The op table already forbids contracted `fma` |
| address scale | `i * 8` to a SIB scale | the frame is already `ptr - i*8`. A scale of 16 is not a SIB scale. Not a source rewrite |

The unsigned power-of-two divide, the magic multiply, and `x ** i` along a loop are still not hints. A float divided by a constant stays refused. Copying `x / 2` to a shift is the mistake the dictionary invites.
