# Implemented in the enterpreter

UMMES, release 1.3 tripar. Pronounced "yu-mees": the unified multimodal execution system. This file is what `tpcc --run` actually does. It is the oracle. The amd64 listing is [implemented_in_compiler.md](implemented_in_compiler.md). A row that is present and wrong is [FIXES_NEEDED.md](FIXES_NEEDED.md), not here.

`yes` means the interpreter runs it. `no` means it does not. `bind` means both hosts reject it with the same message before either runs.

The front end is the same one the compiler uses: tokenize, bind against the type map, lower to bytecode, then const-fold and drop unread writes. The interpreter then steps that bytecode. A cell is one `uint64`. A pointer kind `cell` is an index into that vector. Index 0 is empty.

## Types and arithmetic

| feature | enterpreter |
|---|---|
| `i4` `i8` `i16` `i32` `i64` and `ui4` `ui8` `ui16` `ui32` `ui64` add, sub, mul, and, or, xor, shift, compare | yes. The result is masked to the width. |
| `bool`, `if`, `&&` `\|\|`, `!` | yes |
| `f64` add, sub, mul, div, neg, compare, `**`, `/_/` | yes. A compare with NaN is false, except `!=`, which is true. Another float width is `no row for that atom yet`. |
| `f32`, `f16`, `f8`, `bf16`, unsigned float | no. `dpbusd` is the one VNNI row, not BF16 arithmetic. |
| `t1` `t8` `t16` `t32` | yes. Two bits per trit. `+` `-` `==` `!=` only. `as` to and from an integer. |
| `i32x8` `i64x4` `f64x4` | yes, one element at a time. `+` `-` `*` only. No AVX is `this cpu has no avx`. |
| `char` `string`, `s[i]`, `size in[array]` | no |
| `as` between integer widths that fit, integer to `f64`, enum to integer | yes. A narrowing `as` with no row is rejected. |
| `**` on integers, `/_/` | yes |
| integer `/` `0`, shift count outside the width, unary minus of the lowest signed value | yes, a failure. `@divzero[0]` and `@divzero[max]` stand in. |
| `f64 / 0` | a failure on both hosts. `@divzero` still substitutes. |

## The 1.0 suite

`python3 conformance/check.py` is this host. A green run prints `1.3 tripar`. These rows run:

| feature | enterpreter |
|---|---|
| `print` | yes. If anything printed, there is no `result` line. |
| calls, early `return`, `&&` skipping a call | yes |
| objects, fields, methods, `@childof`, `@ismutationof` | yes. `HERE` is the cell address of the instance. |
| arrays, a short brace zero-fills the tail | yes |
| `do`, `onFinished`, `loop`, `leave`, `leave[name]` | yes |
| `continue` | yes. Inside a `do` the increment of `i` still runs. Outside a `loop` or `do` is `continue is not inside a loop`. |
| a name declared in a brace | yes. It ends at that brace. The same brace cannot declare it twice. |
| `do`'s `i` | yes. Read-only, 0 .. k-1, and the name exists only inside that `do`, including a nested `do` and `onFinished`. |
| `enum`, `match @total` | yes. Lowered to `if`. |
| `@static` `@config` | yes, for the process, scalar and array. A second call skips the initializer and keeps every element. |
| `@val` `@config` later store, `@mut` on `@val` | bind |
| `@xor` | a copy |
| `@ephemeral`, `state[name]`, `absent` `present` `empty` | yes. The state look does not consume an ephemeral. |
| an uninitialized tracked scalar | a read is `absent` |
| `@require` | a trap at run time |
| `min` `max` `clamp` `abs` `swap` | yes. `abs` of the lowest signed value is a failure. |
| `+=`, `a = b = c` | yes |
| `$=` `!$=` | yes. True when a layout `flow` names the left atom and the right atom. No row is false, and `!$=` is the opposite. `1 $= 2` is false. |
| `^=` | no. The lexer emits `^` and then `=`. USE says it is not an operator. |
| `include "file.tpth_s"` | yes, once. `@private` in that file is not visible here. A header is rejected. `include lib` is rejected. Deeper than 8 is `include is too deep`. |
| `fork` `start` `finish` `run` `@parallel[n]` | yes. A pure worker (one `i32` in, one `f64` out, no shared cell in it or its callees) with a count above 1 runs on threads. The sum is lane order `0 .. count-1`. A count outside `1 .. 64` is `lane count is outside 1 .. 64`. Any other worker runs one lane after another on this thread. |
| `rng` `rand` `randf` | yes. `mt19937_64`. A copy clones the engine. `rand` is unbiased. `lo > hi` is `rand range`. |
| `rel` | yes. The segment is the function that created the row. Only that function writes it. The index is not reused. `rollback` restores that segment from the parent snapshot. `merge in["name"]` is the 3-way merge. |
| `replace` | yes. Same shape, `@inlined` only. The fork is recorded before the page flips. The new body is installed, then `.tpth_f` is rebuilt. The commit also stores that function's rows. |
| `rollback` | yes. `rollback in["name"]` restores the installed bytecode when this process installed one, moves `fn/<name>` to its parent, restores that function's rows, and drops the native page. `rollback in["name", count]` returns how many steps moved. `0` when there is nothing to restore. `--rollback` prints `rollback N` and does not restore bytecode or rows. The abandoned tip stays reachable from `refs/heads/oplog`. |
| `annot` `flush` `compare` `merge` | yes. `annot` selects ram, disk, or both. `flush` writes the stored index. `compare` is `1` when two function branches differ. `merge` is `1` when the row merge applies. Ram files live under `/dev/shm/yume-`. |
| `code` `segment` `index` `halt` | yes. `code` and `segment` copy the live body and the live rows into an `i32` array, including the function that is running. `index` copies that function's flow record, rebuilt from the bytecode, then the descriptor eval already stored: `static`, `device`, and `shape`. `cost=unknown`. The published flow file does not gain the descriptor. `halt` of that function leaves the frame and enters the new body from the top with the same arguments. `halt` of a function still under this call is `halt of a running function`. A listing rejects all four: `self is a host record`. |
| `dpbusd` | yes. One dword, unsigned byte times signed byte, added to the accumulator. No VNNI is `this cpu has no vnni`. |
| `@comptime` `@compeval` | yes. A constant non-float call folds. `@compeval` of a non-constant is `compeval wants constants`. |
| `defer` `onfail` `faildefer` | yes. `defer` runs before the returned expression is read, last deferred first. `onfail` catches `@require`. `faildefer` runs only on that path. Division by zero is not caught. |
| `@gpuparallel` | a straight body runs here, on the CPU. A branch, call, pause, fork, or start is `a @gpuparallel function is uniform`. |
| `@mutex`, `lock`, `unlock`, `hold` | yes. The first store arms the cell. After that, a use outside `lock` or `hold` is `outside lock or hold`. The amd64 listing exits the same way. |
| `threads` `freemem` | yes. The OS count, and available RAM in bytes. If the host cannot ask, it is a failure. It does not invent a 0. |
| `@time["name"] watch <f64> { }` | yes. `CLOCK_MONOTONIC`. Prints `name seconds value`. `now in[]` returns that same clock as an `f64`. `step in[trial, body, seconds, value, decision]` appends one row to `stepstaken.md`. |
| `saveArrayAsbmp` | yes. Same pixel rule as the amd64 listing. The signal is `i32` 1 or 0, not a thrown failure. `width * height` must fit in the declared cells from that pointer. Otherwise the result is 0 and nothing is written. |
| `savebmp` | yes. An `i32` array, a path, a width, and a height. No result. A failed write is `savebmp failed`. |
| `loadbmp` | yes. 24-bit uncompressed BMP. The array length must be `width * height`. A pixel is `r * 65536 + g * 256 + b`. A missing, compressed, or wrong-size file is `cannot read` or `bitmap`. Negative height is top-down. |
| `loadbytes` | yes. One byte per cell. The result is the count. A missing file is `cannot read`. A file longer than the array is `file is longer than the array`. Cells past the file stay as they were. |
| `loadfile` | yes. The same read. A longer file is cut to the array, and that length is the result. |
| `--active` | yes. Call counts and caller names. `cost=unknown`. |
| `--jit` on `@inlined` | yes. Compiles that function's bytecode with the amd64 emitter while this interpreter is still running, checks the native result, then calls the native symbol. A pointer, a call, a print, a watch, a save, or a load is not pure and is rejected. |

## Coroutines, namespaces, templates

| feature | enterpreter |
|---|---|
| `initialize`, `pause`, `await`, `resume` | yes. One function, no inputs, one result. `pause` and `await` yield that result and keep every cell, including a `do` counter and a local whose initializer runs after the yield. `return` finishes it. The next `resume` is `coroutine is finished`. A `resume` while that coroutine is still inside itself is `coroutine is already running`. A call inside the body runs to its own return. A pointer in that function is rejected at lower time. |
| `namespace Name { fn ... }` | yes. The function is `Name.fn`. `.` is the call mark. A namespace does not nest. An empty `namespace { }` is `a namespace needs a name`. |
| `fn name[T, U]` | yes. A call `name[i32, i64]` builds `name__i32__i64`. One parameter stays `name__i32`. |
| `out[here]` | yes. One function-typed parameter. The call builds `wrapper__callee` and each `return E` becomes `return callee in[E]`. Not a function value. |
| `flow` `formatconvert` | yes. `$=` is the row. `formatconvert` copies named fields and writes `0` for the rest. |

The frame is still released on `pause`. The cells that survive are the same `@static` cells this host already keeps, plus a hidden state cell and a busy cell. A cell whose initializer has not run is not published by the yield, so the initializer still runs. `initialize` drops those cells for that function. `await` is the same yield as `pause`. It is not a clock and it does not spill the frame. One function is one coroutine. There is no second copy.

## SIMD list

The SIMD compatibility list is the SPIR-V rows of the arch table. `--dump-bytecode` prints `gpu=yes` when that row exists and `gpu=no` when it does not. The interpreter does not launch a shader. A scalar function stays on the CPU.

## Closed

`@NoFailTolerance` is rejected on purpose. An unknown `@` is `is not in this stage`. No pipe, no pool, no Vulkan launch, no `vfmadd`, no silent vectorization of `do`. Pages are the 512-cell bump in [PAGES.md](PAGES.md). The frame is still released on `pause`.

## Limits of this oracle

A call's frame is released when the call returns. There is no step cap. A program that returns on the amd64 listing returns here. glitch and words are still slower here than `--asm`. The checksum next to C++ and Rust is the `--asm` row.
