# JIT notes

A short record of the long pass. Not a spec. The running pieces are in USE.md.

## What was said

The AI is not the JIT. It chooses. The JIT knows where the function is. Half the features the AI wants already live in the runtime. The AI uses them.

Snapshots are hashes. A hash already tried is not tried again. Effects are pure, reversible, or irreversible. Only the first two roll back. An irreversible effect waits for a gate. Check a function, not the whole program: same inputs, then a shadow run, then the pointer flip. Salvage one pure function and check it again in the merged state. Cost is a lower bound, an average, an upper bound, or unknown. Counts are sampled and they decay. The useful count is who called whom. Save the tree, not the machine code. The verifier, the scorer, the effect gate, and the snapshot store are not rewritten by a mutation.

Not chosen: a solver on every function, equality saturation, capability pointers, simulated annealing.

The relation table is the graph the AI edits. A `rel` is `{origin, destination, direction, strength, pattern, kind}`. Kind is plain, gated, sealed, or opaque. Writes of a sealed or opaque row fail. A gated write is held. `replace` is still the only way a live function body changes. The table is not a cell pointer.

## The annotation the table has to expose

`compiler/tpcc --flow file.tpth_s` writes `file.tpth_f` and `file.tpth_fh` after eval. The same write runs on every completed compile, not only `--flow`, and again inside the interpreter after `replace` and `rollback`. The index is the bytecode that runs. A row is an edge: a from face, a to face, a family, and a kind that belongs to that family. The families are `branch`, `depend`, `use`, and `call`. `branch.bool_false` and `branch.range_out` are different kinds. Pure, impure, and mutable are the effect attribute of a call, not more kinds. `start` and `run` are impure even when the worker is pure. Counts are bytecode sites, not runs. The records are in [ANALYSIS.md](ANALYSIS.md). Trip counts and the old `O()` pass are not this index.

The graph is rebuilt from bytecode. It is not patched one edge at a time, and a listing does not update it from machine code. The diff text is not loaded back as bytecode. `rollback in["name"]` restores the `BcFunc` that was installed, then clears the native slot (`dirty` off, no code). `rollback in["name", count]` repeats that and returns how many steps moved. A git failure happens before the page flip. A failed check moves the branch back and leaves the old bytecode. A second `replace` of the same name is a child of `fn/<name>`, not a new root. `stem.tpth_d` is rewritten from git after each record, one function at a time, so the summary cannot drift from the branch. The running frame is not replaced and not rolled back. `--rollback` moves the git record only.

The dump is a flat edge list, not a linked list. Nested loops are hidden spans, a tree, and that tree is the variable depth. `replace` and `rollback` rebuild it. They do not splice a node. `--annot ram` keeps that dump and the summary under `/dev/shm/yume-` and does not touch the stored files. `--annot disk` is the default. `--annot both` writes both from the same publish. `annot in["ram"|"disk"|"both"]` is the same switch at run time (`1`, `0`, `2`). Each file starts with `gen N` and `where ram` or `where disk`. One writer, the bytecode, bumps that gen. A lower gen is stale. `flush in[]` writes the stored copies. After a flush, a ram-mode rollback leaves the stored gen behind on purpose.

The bare repo is the history. A commit that no ref reaches is garbage, and a hash written only as text in a blob is not a ref. Before `fn/<name>` moves, the tip being abandoned is parented onto `refs/heads/oplog`. One oplog commit can hold every tip that one operation dropped, so `merge-base --is-ancestor` still finds them after the branch has moved. The reflog is enabled and is not the keeper: reflogs expire. This is not `git worktree` and not Jujutsu. Both add checkouts, which is the disk traffic ram mode is there to avoid. jj cannot use a git worktree, and a colocated jj command imports every git ref. The operation log is the idea that was worth keeping, and it is one ref inside the existing bare repo. There is no language-level redo of an oplog entry. A new `replace` forgets the undone steps. Bytecode is not parsed back out of the diff.

`compiler/tpcc --active file.tpth_s` records call counts and caller edges while the interpreter runs. The old `python3 aot/tpc.py --analyze` command is gone with the Python compiler.

## Levels

`@globaloptimize[01]` is the default passes. `02` selects `01`. `03` tags each function from the locked ikitaku verb list, then runs those passes, then turns an integer multiply by a positive power of two into a shift.

`@inlined` on a pure scalar function: the interpreter compiles it and calls that symbol. A function with a side effect, a pointer, or a method is rejected. The compiler already emits a normal call. `replace in["live", "next"]` is the swap. The hook sets a hold and a warning before any new page exists, and a call of `live` is `jit replace is not ready` until the new page has been checked. The old page is closed after the swap. It is not patched. A different shape is `replace wants the same shape`. The amd64 listing has no JIT, so it rejects the opcode.

`@jit_hint` is stage 1.3, not a second optimizer. The names and the rung table are in [STRENGTH.md](STRENGTH.md). `mul_pow2` and `ident` rewrite that function's bytecode after const-fold. `all` is both. No hint leaves the multiply as a multiply.

## C++ pipeline, 2026-11-07

The compiler is `compiler/tpcc`. The Python compiler has been removed. This tree is release 1.3 tripar. The system is UMMES (pronounced "yu-mees"): the unified multimodal execution system. One program interprets, compiles, and JIT-compiles.

In the working tree, and covered by `make test`: the state-machine lexer, bind against the type map, typed three-address bytecode as the source of truth after bind, const-fold and DCE before any backend, the arch permission table, amd64 and arm64 listings, C++ transpilation, the interpreter as the CPU oracle, control flow, the shift/div/neg failures, `threads` and `freemem`, the static counts, active call edges, the pointer-kind list, and `cell` (`T*`, `&x`, `*p`). `@inlined` on a pure scalar function compiles that function's bytecode to an amd64 listing while the interpreter is still running, checks the native result against that oracle, then flips the dispatch slot. A scalar loop stays on the CPU even when every opcode is one SPIR-V could print.

`compiler/src/emit_spirv.cpp` is an operation listing, and that listing is the SPIR-V backend. There is no Vulkan module in this release. The JIT must not grow a second IR. Bytecode in, one backend out.

The amd64 JIT does turn bytecode into assembly. `emit(Target::Amd64)` prints the `.s`. `gcc -shared` only assembles and links that text. It does not compile C, and it does not see the Toplethos source. Turning that assembly back into bytecode is not implemented. It would be a decompiler of this backend's spelling, and it would not recover the bytecode: constants are already folded, widths are only `eax` versus `rax`, and a `BrRange` is a `sub`/`cmp`/`ja`, not the opcode. The `.s` is not a second source of truth.
