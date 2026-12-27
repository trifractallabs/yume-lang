# Use guide

This is language spec 1.0. The language is **yume**. The extensions stay `.tpth_s`, `.tpth_f`, and `.tpth_fh`. The compiler release is 1.4. The compiler is `tpcc`. The system is UMMES. The forms in this file run on the interpreter and on the amd64 listing, or both reject them. [notes/1.4.md](notes/1.4.md) records what landed in that release. [notes/1.3.md](notes/1.3.md) is the previous release. [MATRIX.md](MATRIX.md) is older and does not win where they differ. A program with `fn main` is parsed by one front end. A file with no `fn main` is not a program.

`()` groups. It never calls and it never takes an attribute argument. `[]` does.

`//` starts a comment that runs to the end of the line. No space is required. `/*` starts a comment that runs until `*/` and may cross lines. A comment does not nest.

A statement ends with `;`. A brace block does not. `return`, a declaration, a store, and a call used as a statement all end with `;`.

`a + b * c` is `a + (b * c)`. `a - b - c` is `(a - b) - c`. `a = b = c` is `a = (b = c)`. The order is C++ precedence, and only these operators exist:

| order | operators | associativity |
|---|---|---|
| 1 | `.` `in[]` `[index]` `++` `--` | postfix `++` `--` |
| 2 | unary `+` `-` `!` `~` `*` `&` `++` `--`, and `as[T, v]` | |
| 3 | `**` | right |
| 4 | `*` `/` `%` `/_/` | left |
| 5 | `+` `-` | left |
| 6 | `<<` `>>` | left |
| 7 | `<` `>` `<=` `>=` | left |
| 8 | `==` `!=` `$=` `!$=` | left |
| 9 | `&` | left |
| 10 | `^` | left |
| 11 | `\|` | left |
| 12 | `&&` | left, and the right runs only when the left is true |
| 13 | `\|\|` | left, and the right runs only when the left is false |
| 14 | `=` `+=` | right |

`!`, `&&`, and `||` take `bool` and result in `bool`. An integer is not a `bool`. Unary `&` is the address. Binary `&`, `|`, and `^` are bitwise, and so are `~`, `<<`, and `>>`. `$=` is true when a layout `flow` names the left atom as the source and the right atom as the destination. With no such row it is constant false, so `1 $= 2` is false. `!$=` is the opposite, so `1 !$= 2` is true. `^=` is not an operator. The lexer reads `^` and then `=`.

Floor division is the token `/_/`. `a / b` is division toward zero.

## What a variable is

A variable is one cell.

| mark | meaning |
|---|---|
| unmarked | Mutable. Freed when the function returns. Any number of stores. |
| `@ephemeral` | One read. A second use is a failure. `state[name]` looks and does not consume it. |
| `@static` | Life of the process. The initializer runs on the first call. A later call skips it and keeps every element, including an array. |
| `@config` | Life of the process. First store only. A later store is a compile error. |
| `@val` | Frozen after the first store. A later store is a compile error. |
| `@xor` | A copy of the value. |
| `@mut` | Changes nothing on an ordinary cell. On `@val` or `@config` it is a compile error. |
| `@mutex` | After the first store, a read or a store outside `lock` or `hold` is a failure: `outside lock or hold`. |
| `@private` | Hidden from a file that `include`s this one. Default for a local. |

`@public` and `@protected` are not marks in this version. A name declared inside a brace ends at that brace. The same name in that same brace is `already declared`. A parameter lives for the whole function.

States sit on a tracked cell: **absent** (no value), **present** (a store has happened), **empty** (an ephemeral after its one use). `if[state[name]]` looks at the state and does not read the value. A read of an absent or empty value is a failure. An array with no initializer is stored as zeros, not left absent. An uninitialized `@static` array is those zeros. An uninitialized `@static` scalar stays absent until its initializer runs.

## Types

| name | meaning |
|---|---|
| `i4` `i8` `i16` `i32` `i64` | Signed integers. |
| `ui4` `ui8` `ui16` `ui32` `ui64` | Unsigned integers. |
| `f64` | IEEE 754 binary64. |
| `t1` `t8` `t16` `t32` | Balanced ternary. Two bits per trit: `00` is `-1`, `01` is `0`, `10` is `+1`. |
| `i32x8` `i64x4` `f64x4` | AVX vectors. Eight `i32`, four `i64`, or four `f64`. |
| `rng` | A random engine. It is a handle, not an integer you add. |
| `bool` | `true` or `false`. |
| `T*` | A pointer. Kind `cell` is an interpreter index. `*p` loads. `*p = v` stores. |
| `object` | A layout. Not a `struct` keyword. |

`f32`, `char`, `string`, `size`, and the other float widths are not types here. `int` and `long` are not names.

`+` `-` `*` `/` `%` `&` `|` `^` `<<` `>>` `~` and the compares take one atom. Two widths do not add. Integer `/` truncates toward zero. `/` or `%` by zero is a failure. Dividing the lowest signed value by `-1`, or negating it, is a failure. A shift count outside `0` .. width-1 is a failure, and a constant count outside that is a compile error. Integer `+` and `-` wrap. `a/_/b` is floor division. `a ** b` on integers rejects a negative exponent. `0 ** 0` is `1`. A power that does not fit is a failure. Unary `-` binds tighter than `**`, so `-2 ** 2` is `(-2) ** 2`.

`@divzero[0]` makes a zero divisor return `0`. `@divzero[max]` returns the largest finite positive value of that atom. Any other argument is a compile error. The mark is off unless you write it.

`as[T, v]` widens a signed or unsigned integer, or converts an integer to `f64`, or reads an enum as an integer, or converts between an integer and a ternary atom. A narrowing `as` with no row is rejected. Pointer `==` and `!=` compare the address. An ordered compare of pointers is a compile error.

A ternary atom takes `+`, `-`, `==`, and `!=` only. An ordered compare is `ordered compare of ternary`. A trit that is not `00`, `01`, or `10`, or an integer that does not fit the trit count, is a failure. The amd64 listing calls the same helpers the interpreter uses.

A vector takes `+`, `-`, and `*`. Each lane is the element atom. `c[i]` is that element. A brace list is one element per lane. There is no other arithmetic on a vector. A `do` does not become a vector loop. Float multiply and add are not contracted. Signed `/ 2^k` is not a shift. Signed `% 2` is not a mask. If this CPU has no AVX, both hosts fail: `this cpu has no avx`.

`dpbusd in[a, b, acc]` is one dword. `acc` plus the sum of unsigned byte `a[i]` times signed byte `b[i]`, for `i` in `0 .. 3`. The amd64 listing is `vpdpbusd`. It is not BF16 and it is not an NPU operation. If this CPU has no VNNI, both hosts fail: `this cpu has no vnni`.

`rng e = rng[seed]` builds an engine. `rng b = e` clones it. `rand in[e, lo, hi]` is an unbiased integer in `lo .. hi`. `lo > hi` is `rand range`. `randf in[e]` is a `f64` in `[0, 1)`. The engine matches `mt19937_64`. Seed `1` then three `rand in[e, 0, 10]` is `2`, then `1`, then `0`.

The amd64 listing prints arithmetic for `i32`, `i64`, `f64`, `bool`, the ternary atoms, the three vectors, and `rng` moves. `ui32` and `ui64` have no amd64 row. Widths below 32 are slot traffic on that listing so a bitmap writer can read the cells. The interpreter runs every integer width in the table above. Where the two hosts disagree, the row is in [notes/FIXES_NEEDED.md](notes/FIXES_NEEDED.md).

`++` and `--` add or subtract one. The prefix value is the new value. The postfix value is the old value.

## Arrays and enums

An array length is a constant. `i32[0]` is a compile error. A short brace list zero-fills the tail. A long one is a compile error. One pair of brackets is the length. A second `[` is an index.

```text
i32 tape[4] = {1, 2, 3};
i32 cell = tape[0];
i32* p = &tape;
```

`&` takes a name. It does not take an index. `tape` in a pointer hole is the address of element 0.

An enum is a closed set of names, not an integer. Omitted width is 32 bits. The first name is `0` unless you write a value. Two names with the same value are a compile error.

```text
enum Color {
  red,
  green,
  blue = 4
}
Color c = Color::red;
match @total [c] {
  Color::red { }
  Color::green { }
  Color::blue { }
}
```

`match` does not fall through. A missing arm is a no-op. `@total` makes a missing named arm a compile error. `match` of an `i32`, an `i64`, or a `bool` takes constant arms of that atom. `match` is lowered to `if`.

## Objects

An object is a layout in source order. No vptr. One parent, written `@childof`. The parent is a prefix at offset 0. A second `@childof`, a cycle, or a repeated field name is a compile error. An embedded object is a field, not a parent. An object must not embed itself by value. A pointer field may.

```text
object Point {
  i32 x;
  i32 y;
  fn move in[i32 dx, i32 dy] out[] {
    HERE.x = HERE.x + dx;
    HERE.y = HERE.y + dy;
  }
}
object Colored @childof[Point] {
  i32 rgb;
  fn move in[i32 dx, i32 dy] out[] @ismutationof[getfuncidbyname["Point.move"]] {
    HERE.x = HERE.x + dx;
    HERE.rgb = 0;
  }
}
```

A method is a function inside the object. The call is `p.move in[1, 2]`. `HERE` is the cell address of the instance. A child method that reuses a short name needs `@ismutationof[...]`. The pack is not evaluated. The call is chosen from the static type. `as[Parent, &child]` is the parent prefix. A downcast is a compile error. There is no implicit conversion between a child and its parent.

## Functions

```text
fn add in[i32 a] out[i32] {
  return a + 1;
}
fn main in[] out[i32] {
  return add in[41];
}
```

`out[i32]` is the result type. You write it. `out[]` means there is no result. `return` of a value from `out[]` is a compile error. A path out of `out[T]` with no `return` is a compile error. A second `main` is a compile error. `name()` is not a call. The call is `name in[args]`.

`include "file.tpth_s"` loads that file once. A second `include` of the same path is skipped. `@private` in that file stays there. A path ending in `.h`, `.hpp`, `.hh`, `.c`, `.cc`, `.cpp`, or `.cxx` is `a header is rejected`. `include lib` is `include lib is rejected`. An include that is not a string is `include wants a string`. Nesting deeper than 8 is `include is too deep`.

`@require[bool]` traps at run time when the bool is false. `onfail` catches that trap. It does not catch division by zero, and it does not catch a coroutine that is already running.

`@comptime` folds a call whose arguments are constants and whose result is not a float. `@compeval` is the same fold, and a call that is not constant is `compeval wants constants`.

`defer { }` runs when the function returns, last deferred first, before the returned value is read. So `defer { n = n + 4; } return n;` returns the stored `n`. A `defer` inside an `if` or a `loop` does not escape that statement. `faildefer { }` runs only on the failure path, last deferred first, and then the `onfail` body. A `faildefer` does not run on a normal return.

`@inlined` on a pure scalar `i32`, `i64`, or `bool` function asks the interpreter to compile that function, check it against the oracle, and call the native symbol. A call, a print, a watch, a file load or save, or a pointer is rejected. `replace in["live", "next"]` swaps that native page for the body of `next`, which must be the same shape. The hook warns and holds the function first. A call while the hold is set is `jit replace is not ready`. The old page is not patched. The result is `i32` `1` when the new page matches the oracle.

`@time["name"] watch <f64> { }` measures the brace with a monotonic clock and prints `name`, the seconds, and the `f64`. `now in[]` is that same clock as an `f64`, so a program can compare two times itself. `steps in[trial, body, seconds, value, decision]` appends one row to `stepstaken.md` in the current directory. Decision `0` is `reject`, `1` is `take`, `2` is `keep`, `3` is `replace`, and `4` is `install`. Body `0` through `3` are `fast`, `mid`, `slow`, and `bad`.

## Control

`if` takes a `bool`. A missing `else` does nothing.

`loop` runs until `leave`. `leave[name]` ends the loop marked `@name[name]`.

`do n[k]` runs the body `k` times. `i` is `0` through `k - 1`, read-only, and only for that `do`, including a nested `do` and its `onFinished`. Writing `i` is a compile error. `onFinished` runs once after the `do`.

`@vectorize` on that `do`, or on the function, asks both hosts to widen one assignment of the form `c[i] = a[i] + b[i]` (also `-` and `*`). `i` is the index, the three arrays do not overlap, and `k` is a constant of at least one vector: 8 `i32` or 4 `f64`. A remainder stays scalar. Anything else, including a call, a branch, or a reduction, prints `cannot vectorize this` and the `do` stays scalar. A `do` without `@vectorize` is never widened.

`continue` starts the next iteration of the innermost `do` or `loop`. Inside a `do` it still increments `i`. Outside both, the message is `continue is not inside a loop`.

## Runs

`@parallel[n]` marks a worker, or the count is the argument of `fork` or `run`. The worker returns `f64`. The first parameter is the lane, an `i32`. `n` is from 1 to 64. Outside that, both hosts fail: `lane count is outside 1 .. 64`.

```text
fork work in[4];
f64 total = start work;
finish work;
f64 total = run work in[4];
```

`fork` stores the count. It does not enter the body. `start` returns the sum of the `f64` results in lane order `0` through `count - 1`. That order is the result. A floating-point sum is not associative, so the order is part of the language. `finish` does nothing further. `run` is `fork`, then `start`. A second `fork` before `finish` replaces the pending count.

A worker is concurrent when it has exactly one `i32` input, one `f64` result, and neither it nor anything it calls touches a shared cell: no `cell` pointer, no `@static`, no `@mutex`, no print, no lock, no load or store through a pointer, no address, no pause, no fork, no start, no watch, no file operation, and no coroutine reset. Those lanes are operating-system threads. They are joined in lane order. A failure in one lane is raised after the others have finished. It does not cancel them. Any other worker still runs one lane after another on the calling thread, which is how a `@mutex` cell stays a software check instead of a race.

A lane must not `resume` a coroutine that another lane has not returned from. A pure worker cannot `pause`. The coroutine is still one copy.

## Coroutines

A coroutine is one function with no inputs and one result. The process has one copy of it. It is not a value. Two names cannot hold two copies. A namespace function is named `Namespace.fn`, the same way any other function in a namespace is named.

```text
fn step in[] out[i32] {
  i32 n = 1;
  pause n;
  n = n + 1;
  return n;
}
fn main in[] out[i32] {
  initialize step;
  i32 a = resume step;
  resume step;
  return a;
}
```

`initialize name` clears that copy. `resume name` runs it until `pause`, `await`, or `return`. `pause expr` and `await expr` both yield `expr`. They are the same yield. `await` is not a clock, and it does not move the frame to disk. `resume` may be a statement. The yielded value is then dropped.

Every cell of that function survives the yield. That includes the counter of a `do`. A local whose initializer has not run yet still runs it after the yield. `return` yields its value and finishes the coroutine. Another `resume` fails: `coroutine is finished`. A `resume` while that coroutine has not returned to its caller fails: `coroutine is already running`.

A call inside the body runs until that call returns. The callee does not suspend the caller. A pointer in that function is a compile error. A local that is not a scalar is a compile error. More than 254 pauses in one function is a compile error. `initialize` of a template is a compile error. `resume` takes no arguments.

This is closed. 1.3 does not add a second copy, a value sent back into `pause`, or a call stack that stays suspended.

## Pages

A page is 4096 bytes, 512 cells. The interpreter places a frame on the next page when the frame does not fit in the cells left on the current one. The first frame starts at cell 1. An amd64 frame larger than 4096 bytes is rounded up to a page. A `@mutex` static slab is aligned to 64 bytes. A vector is that many consecutive cells. The listing gathers those cells into `ymm`. It does not issue one aligned vector load of the object, and it does not add a second allocator. `@blockinit`, `@blockpack`, and `@paged` are not tokens.

## Relations

A `rel` is a handle into one process-wide table. It is not a `T*` and it is not a capability. A copy names the same row. Handle `0` is absent. The interpreter and the amd64 listing call the same table. Link that listing with `rt_rel.o`. arm64, C++, and SPIR-V reject it: `a rel is an amd64 host table`. A worker that touches a `rel` is not a pure lane.

`ref in["name"]` returns the `i32` node for that name, creating it the first time. The same name is the same node. A node is not a function value. `replace` still swaps a checked function body.

`link in[origin, dest, dir]` returns a `rel`. `dir` is `1` (origin to destination), `2` (both), or `3` (destination to origin). Any other direction is `ref direction`. A missing node is `absent rel`. A new row has strength `1.0`, pattern `0.0`, and kind `0` (plain).

`origin`, `dest`, `dir`, and `kind` read the row as `i32`. `strength` and `pattern` read it as `f64`. `pattern` is the ∂ channel. `walk in[rel, from]` returns the other end when the direction allows that step, and `0` when it does not. A `from` that is neither end is `walk is not on this rel`.

`edit in[rel, origin, dest, dir]` rewrites those three fields and returns `i32` `1`. `setstrength`, `setpattern`, and `setkind` write one field. Kind `1` is gated: a write returns `0` and does not change the row. `admit in[rel]` turns a gated row into plain. Kind `2` is sealed. Kind `3` is opaque. A write of either fails, `sealed rel` or `opaque rel`, and `pattern` can still be read. `seal in[rel]` sets kind `2`. A sealed or opaque row is not admitted.

The segment of a row is the function that executed `link`. The handle is that row's index for the life of the process. The index is not filled again. A write from any other function fails, `rel owned by <name>`. `link` in the other function creates a new row in its own segment. It does not change this one. Nodes stay interned by name for the whole process.

`mutate` and `replace` store that function's rows in the commit, next to the body, under the same ids. `rollback` of that function puts those rows back from the parent commit. A row the function created after that commit is marked absent, and its index stays reserved. A row owned by any other function is left where it is. `--rollback` moves the git record only, the same way it does not restore bytecode.

## Live index

Every completed compile rewrites the call index from the bytecode after eval. A live `replace` or `rollback` rewrites it again. The write is a temporary file renamed into place. The whole graph is rebuilt, so a caller's effect follows the new body. It is not patched one edge at a time. A listing does not rebuild it, and machine code is not read back.

The file is a flat dump of a DAG. Each row is an edge in one family: `branch`, `depend`, `use`, or `call`. Nested loops are a tree of hidden spans inside that dump. That tree is the variable depth. It is not a pointer-chased list. A live edit does not splice a node. `replace` and `rollback` rebuild the dump from the bytecode that now runs.

Where the dump is kept is a choice, so a burst of edits does not have to touch the disk.

| where | meaning |
|---|---|
| `disk` | `stem.tpth_f`, `stem.tpth_fh`, and `stem.tpth_d` only. This is the default. |
| `ram` | the same names under `/dev/shm/yume-`, with every character that is not a letter, a digit, or `.` turned into `_`. The stored paths are not written. |
| `both` | one publish writes the stored file and the ram file. |

`--annot ram`, `--annot disk`, or `--annot both` sets that before the compile. `annot in["ram"]` (or `disk`, or `both`) sets it for later writes in this process and returns `i32` `1`, `0`, or `2`. Anything else is `annot wants ram, disk, or both`. Each publish stamps the same generation on the pair it writes:

```text
gen 4
where ram
```

One writer produces that stamp: the bytecode, then the publish. A lower `gen` is stale. Do not treat it as the program. `flush in[]` writes the stored copies from the bytecode and from the in-memory summary, and returns `1` (`0` when there is no source path). In `ram` mode a later `replace` or `rollback` leaves those stored files where `flush` put them, and the ram `gen` moves ahead. That gap is the stale stored index. It is not a second graph.

`replace` stores the old body and the new body in `file.tpth_s.tpth_fork.git`, on `fn/<name>`, before the native page flips. The subject stays `mutate <name> in N out M rets K`. A second line is `why: replace`. A later change of the same function is a child of that commit. The summary is `stem.tpth_d`, rebuilt from git after each record. One function's section is rebuilt on that function's edit. `--mutate` and `--rollback` rebuild every section.

```text
<<<diff>>>
fn name
commit <hash>
parent <parents>
why: replace
<<<patch>>>
<unified diff>
<<<end>>>
```

The diff text is not loaded back as bytecode. Inside this process the previous body is the `BcFunc` that was installed. After this process is gone, `--rollback` moves the git record only.

`rollback in["name"]` returns `i32` `1` and puts that body back, moves `fn/<name>` to its parent, drops the native page, and rewrites the graph. `rollback in["name", count]` does that `count` times and returns how many steps actually moved. `0` means there was nothing to restore. A new `replace` drops the steps that were undone. The function that is running this call is refused: `rollback of a running function`. `replace` of that same function is `replace of a running function`. `--rollback` only moves every function branch back one commit and prints `rollback N`. It does not change bytecode.

`code in["name", buf]` copies the live bytecode of `name` into an `i32` array, one byte per cell, and returns the length. `code in["name", ptr, count]` writes the same bytes through an `i32*`. `segment` takes the same two shapes and copies that function's live rows, in the snapshot text a commit stores. `index` takes the same two shapes and copies the flow record of that one function: its effect, its callers, its blocks, the `branch` `depend` `use` and `call` edges, the hidden loops it owns, and the attribute marks. After that record it appends the descriptor eval and lower already computed for that body: the `static` line (`drop`, `reuse`, `inc`, `range`, `forward`, `cost=unknown`, the cell pointer, `comptime`, `divzero`, `parallel`, `require`, `onfail`, `gpu`), the `device` line (`run=cpu`, `reason=host|scalar|short`, `gpu-ops`), and the `shape` line. A fact that was not computed is absent. `ffi`, a native page, and a cycle count are not invented. That flow text is the same text a publish writes for those lines. The descriptor is not written into the published file. The read is rebuilt from the bytecode at the read. It does not write a file and it does not carry a `gen` stamp. `flow Name to Name` is a layout row. It is not this read. Any of these reads is allowed while the function is running, and any may name a function this call is not inside. A missing function is a compile error. A buffer shorter than the text is `code does not fit`, `segment does not fit`, or `index does not fit`. The text is the body the interpreter will run, or the index of that body. It is not source, and it is not a program counter. A local array is filled with zeros in that body, so the body is larger than the array. A function reads itself into a buffer it was given.

`halt in["name", "next"]` stages `next` onto `name`. The two functions must have the same inputs and the same outputs. It does not have to be `@inlined`. The same body returns `0` and does not stop. A different body is recorded (`why: halt`), the native page is dropped, and the graph is rewritten. If `name` is the function this call is inside, the old frame is abandoned and that function is entered again from the first instruction with the same arguments. The old body does not continue, and it does not see the result of `halt`. The caller sees the return of the restarted body. If `name` is not on the stack, the new body is installed and `halt` returns `1`. If `name` is on the stack under this call, that is `halt of a running function`. A restart that does not settle is `halt did not settle`.

`compare in["a", "b"]` returns `1` when both `fn/` branches exist and their trees differ, and `0` otherwise. It does not check out either branch. The summary gains a section whose line is `why: compare`. A missing branch is `0`, not a failure.

`merge in["name"]` is a 3-way merge of that function's rows. The base is the parent snapshot, theirs is the branch tip, and ours is the live table. `1` applies it. `0` is a conflict and the live rows stay as they are. A row only one side has comes along. Two edits of the same field disagree, and that is a conflict. A sealed or opaque row is taken whole from the one side that changed it, or it conflicts. It is not merged field by field. The summary line is `why: merge`.

A commit stays alive only while some ref reaches it. Text in a blob does not. Before a branch ref moves, the tip being left behind is made a parent of `refs/heads/oplog`, in the same bare repo. One oplog commit can parent every tip one operation abandoned. A later `git merge-base --is-ancestor <abandoned> refs/heads/oplog` succeeds, so the body is not an orphan for `git gc` to drop. The reflog is also turned on (`core.logAllRefUpdates always`); it is not the thing that keeps the commit. This is not a worktree and it is not Jujutsu. A worktree, or a jj workspace, is another checkout, and that is more disk traffic. jj does not drive git worktrees. A colocated jj repo re-reads every git ref on each command, and that gets slower as the refs grow. The piece worth taking from jj is the operation log: one record of every ref an operation moved, so a selective undo can still see those commits. That record is `refs/heads/oplog`.

`rollback` and `annot` are rejected on every listing: `rollback is a host record`, `annot is a host record`. `code`, `segment`, `index`, and `halt` are the same: `self is a host record`. `replace` has no listing row either.

## Layout flow

A `flow` is a row from one object to another. It is not a template and it does not monomorphize. It is not the call-atom check. That check is still `.tpth_f`.

```text
flow Rgb to Vec {
  r = r;
  g = g;
  b = b;
}
```

Both names must already be objects. A field not named is dropped. `formatconvert in[src]` builds the destination. A named field is copied. An unnamed field is `0`. `$=` asks whether a row from the left atom to the right atom exists.

## Names

A namespace is a prefix on a function, not a value. `.` is the mark, the same mark a method already uses. A namespace does not nest. It may be opened again. Two functions with the same qualified name are a compile error.

```text
namespace Draw {
  fn id in[i32 x] out[i32] { return x; }
}
```

`Draw.id in[4]` is that function. An object method is still `Type.name`. A namespace does not hold a variable.

A template is one function for each list of concrete atoms. The parameters are names in brackets. A call writes the atoms. The compiler builds `name__atom` for each parameter, so one parameter stays `id__i32` and two are `pair__i32__i64`, and typechecks that copy. There is no runtime check, no `number`, and no second body. A coroutine template is one copy per instance name.

```text
fn id[T] in[T x] out[T] { return x; }
fn pair[A, B] in[A x, B y] out[A] { return x; }
```

`id[i32] in[7]` is the `i32` copy. `id[i64] in[7]` is a different function. `pair[i32, i64] in[4, 8]` is `pair__i32__i64`.

`out[here]` is one function-typed parameter, not a function value. The result of the wrapper is the result of that parameter. A call monomorphizes the wrapper onto the callee. Each `return E` in the wrapper becomes `return callee in[E]`.

```text
fn layer in[fn(in[i32] out[i32]) next] out[here] {
  return 1;
}
fn last in[i32 x] out[i32] { return x + 4; }
```

`layer in[last]` is the function `layer__last`. It returns `last in[1]`.

`@gpuparallel` marks a straight function. A branch, a call, a pause, a fork, or a start is `a @gpuparallel function is uniform`. The body runs on the CPU. There is no Vulkan launch. The SPIR-V listing stays a compatibility table and does not launch. `@NoFailTolerance` is rejected on purpose.

## Files

`loadbmp` reads one 24-bit uncompressed bitmap into an `i32` array. The path is a string literal. The array's length must be the file's width times its height. A pixel is `r * 65536 + g * 256 + b`. A file that is missing, compressed, or a different size is a failure. A negative height is top-down. `loadbmp` has no result.

```text
i32 pix[2249868] @static;
loadbmp in["examples/street.bmp", pix];
```

`loadbytes` reads a file into an `i32` array, one byte per cell, and results in the number of bytes stored. A missing file is a failure. A file longer than the array is a failure. Cells past the end of the file are left as they were.

```text
i32 buf[140000] @static;
i32 n = loadbytes in["lipsum-cicero.txt", buf];
```

`loadfile` is the same read. A longer file is cut to the array length, and that length is the result. A missing file is still a failure.

`savebmp` writes one 24-bit uncompressed bottom-up bitmap and has no result. The arguments are a string-literal path, an `i32` array, an `i32` width, and an `i32` height. A pixel is `r * 65536 + g * 256 + b`. A failed write is a failure.

```text
savebmp in["out.bmp", pix, w, h];
```

`saveArrayAsbmp` writes the same kind of file. The first argument is an integer array, or a pointer to a signed or unsigned integer from `i4` through `i64` or `ui4` through `ui64`. Then an `i32` width, an `i32` height, and a string-literal path. The result is `i32` `1` or `0`. It does not raise. Width and height must be in `1` .. `1048576`. `width * height` must fit in the cells of that array from the pointer. If it does not, the result is `0` and nothing is written. A cell of 24 bits or more stores `r * 65536 + g * 256 + b` in the low 24 bits. A cell of 8 .. 23 bits stores grayscale in the low 8 bits. A cell of fewer than 8 bits stores `v * 255 / ((1 << bits) - 1)`. Row 0 of the array is the top row.

```text
i32 pix[4] = {255, 65280, 16711680, 16777215};
i32 ok = saveArrayAsbmp in[pix, 2, 2, "out.bmp"];
```

`print` writes one value and a newline. `threads` is the processor count, an `i32`. `freemem` is available RAM in bytes, an `i64`. If the host cannot answer, that is a failure. It is not `0`.

`min`, `max`, `clamp`, and `abs` take one atom. `abs` of the lowest signed value is a failure. `swap` takes two pointers of one type.

```text
i32 lo = min in[a, b];
i32 hi = clamp in[v, 0, 10];
swap in[&a, &b];
```

## Keywords

| keyword | what it does |
|---|---|
| `fn` | One definition. Called as `name in[args]`. |
| `in[ ]` | The parameters. A value is copied. A pointer is not. |
| `out[ ]` | The result. `out[]` means none. |
| `return` | Yields that result and leaves. |
| `HERE` | The instance, inside a method. |
| `include` | Loads one `.tpth_s` file once. |
| `defer` | Runs on return, last deferred first, before the value is read. |
| `onfail` | The body of an `@require` failure. |
| `faildefer` | Runs only on that failure path, then `onfail`. |
| `flow` | A layout row from one object to another. |
| `formatconvert` | Copies through that row. Unnamed fields are `0`. |
| `object` | One layout. `@childof[Parent]` is the one parent. |
| `if` | Runs the body when the condition is true. |
| `match` | One arm. No fall-through. |
| `do n[k]` | The body, `k` times. |
| `onFinished` | Once, after that `do`. |
| `loop` | Until `leave`. |
| `continue` | Next iteration of the innermost `do` or `loop`. |
| `leave` | Ends that `do` or `loop`. `leave[name]` uses `@name`. |
| `lock` `unlock` | The mutex pair. |
| `hold` | That pair around a block. |
| `fork` | Stores a lane count. Does not enter the body. |
| `start` | Sums `f64` in lane order. A pure worker is threaded. |
| `finish` | The lanes already finished. |
| `run` | `fork`, then `start`. |
| `enum` | A closed set of names. |
| `min` `max` `clamp` `abs` | Arithmetic. Same atom. |
| `swap` | Two pointers, one atom. |
| `as` | A conversion that has a row. |
| `print` `threads` `freemem` | Host facts. |
| `replace` | Swaps one `@inlined` function for another of the same shape. Holds exec until the new page is checked. |
| `rollback` | Restores that body, one step or a count. Host only. |
| `annot` | Chooses `ram`, `disk`, or `both` for the call index. Host only. |
| `flush` | Writes the stored index from the bytecode. Host only. |
| `compare` | `1` when two `fn/` branches differ. Host only. |
| `merge` | 3-way merge of one function's rows. `0` leaves the live rows. Host only. |
| `code` | Copies one live bytecode body into an `i32` array. Host only. |
| `segment` | Copies one live relation segment into an `i32` array. Host only. |
| `halt` | Installs a same-shape body. A running function restarts from the top. Host only. |
| `rng` `rand` `randf` | The engine, an integer draw, a `f64` draw. |
| `dpbusd` | One VNNI dot of bytes into an `i32`. |
| `loadbmp` `loadbytes` `loadfile` `savebmp` `saveArrayAsbmp` | The file operations above. |

`@name` is allowed on `loop` and `do`. An unknown `@` is a compile error.

## Nothing is undefined

A program that compiles has one meaning. A violation is a compile error or a failure. Two hosts that accept a program produce the same result, apart from the rows in [notes/FIXES_NEEDED.md](notes/FIXES_NEEDED.md).

## Compile errors

- `return` of a value when `out[]` has no result type
- a result whose type is not the designated `out` type
- a path out of `out[T]` with no `return`
- a second `main`, or a program with no `main`
- `name()` as a call
- `+` with no row, or a narrowing `as` with no row
- `/` by zero is a failure, for an integer and for `f64`. It is not a compile error
- a constant shift count outside `0` .. width-1
- a second declaration of a name in the same brace
- `continue` outside a `do` or a `loop`
- writing `i` in a `do`
- `if` or `match` used where a `bool` is required and the condition is not `bool`
- a later store to `@val` or `@config`
- `@mut` written on `@val` or `@config`
- `@divzero` with an argument other than `0` or `max`
- an ordered compare of pointers, or of a ternary
- a lane count outside `1 .. 64` is a failure
- `@compeval` of a value that is not constant
- a `@gpuparallel` function that branches, calls, pauses, forks, or starts
- no AVX on this CPU, or no VNNI for `dpbusd`
- `rand` with `lo > hi` is a failure
- `ref direction`, `absent rel`, `sealed rel`, `opaque rel`, `rel kind`, `walk is not on this rel`, or `admit wants a gated rel`
- a namespace with no name, or a nested namespace
- a coroutine with an input, or without exactly one result
- `resume` with arguments, or `initialize` of a template
- a pointer, or a local that is not a scalar, in a coroutine
- more than 254 pauses in one function
- `@NoFailTolerance`
- an unknown `@`
- `include lib`, or `include` of a C or C++ header
- an include deeper than 8
- a second `@childof`, a cycle, or a parent that is not an object
- a child field whose name the parent already uses
- a child method reusing a short name without `@ismutationof`
- an implicit conversion between a child and its parent
- a downcast
- `struct` used as a type
- an object embedding itself by value
- two enumerators with the same value
- a missing match arm when `@total` is set
- `i32[0]`, or an array length that is not a constant
- a brace list longer than the array
- `min`, `max`, or `clamp` of two different atoms
- `loadbmp` or `savebmp` used as a value
- `loadbmp`, `loadbytes`, `loadfile`, or `savebmp` without a named `i32` array

## Not in the language

A program that names one of these is rejected, or the token is not a keyword.

No pipe, no pool, no `push` or `pop`. No `select`, `fatal`, `@retry`, or `STOP`. No function value you can store, and no `fnid`, `instance`, `compose`, `bind`, or `transform`. `out[here]` is a monomorphized wrapper, not a value. A `rel` is a table handle, not a function value and not a `T*`. No Vulkan launch, no XDNA, and no NPU. A `@gpuparallel` function runs on the CPU and cannot diverge. The SPIR-V listing does not launch. No `vfmadd`. No silent vectorization of `do`: only `@vectorize` widens a loop, and a loop it cannot widen is a warning, not a failure. No overload. No multiple inheritance. No vptr. No downcast. No `goto`. No `::`. No nested namespace and no namespace variable. No runtime `number`. No `bf16` arithmetic and no `t64`. `include lib` stays rejected. Coroutines stay one copy. Division by zero is not an `onfail`. There is no undefined behavior. Two atoms do not share a value.
