# Relationship index

Built after eval, from the bytecode interpret and emit run. `tpcc --flow file.tpth_s` writes `file.tpth_f` and `file.tpth_fh`. It does not run the program. Bytecode stays the program. The files are an index of that bytecode.

A row is an edge. The face is an endpoint: a function, a block, an instruction, or a slot. The vector is the order of the pair, `from` then `to`. The type is two integers. The first is the family. The second is a kind that is valid only inside that family. The human file prints that as `family.kind`. Attributes of a kind live in that family's table. They are not columns on a wider shared row.

Counts are sites in the bytecode, not runs.

The file is two sections. The flow section is the tables above. The attribute section is the `@` marks, then the call's receiver and argument slots. A call edge stays in the flow section. Its `ann` is the join.

```text
<<<start_flow_annot>>>
<<<end_flow_annot>>>
<<<---------break----->>>
<<<start_attribute_annot>>>
<<<end_attribute_annot>>>
<<<attri_annot>>>
```

In `.tpth_f` each attribute record is one line. The first number is the length. The rest are the bytes. Tag `1` is a mark. Tag `2` is a call. A mark byte is the mutator number: `const` 0, `mutex` 1, `static` 2, `ephemeral` 3, `freeze` 4, `inlined` 5, `val` 6, `config` 7, `xor` 8. `require` is 9, `divzero` is 10, `parallel` is 11. `config` stays `config`. It is not stored as `static`. The human file prints the same records as `@mark` and `@call`.

| family | kind | vector | attributes |
|---|---|---|---|
| `branch` | `bool_false`, `bool_fall`, `range_out`, `range_in`, `jump`, `ret`, `fall` | block to block. `ret` has no destination | condition slot. A range also has `lo` and `hi`. `back` is set when the target begins at or above the branch. `bool_false` is taken when the slot is false. `range_out` is taken when the slot is outside `lo..hi`. `fall` is a block boundary with no condition |
| `depend` | `value`, `order`, `back` | instruction to instruction. A parameter's definition is the function face | slot. `value` is the write a read uses. `order` is a later operation waiting on an earlier one. `back` is either of those crossing a loop. Slot `none` is an effect waiting on an earlier effect |
| `use` | `read`, `write` | a read flows from the slot to the instruction. A write flows from the instruction to the slot | instruction, source line |
| `call` | `call`, `method`, `start`, `run`, `loop` | instruction to the callee. `loop` is the hidden function for a loop body | effect, `ann`, instruction, source line. `ann` is that one invocation. Two calls are two ids |

A call is `method` when the callee's first input is `HERE`. There is no switch kind. `match` is already `if` before this index exists. A loop is not part of the caller's scope. Its body is a hidden function, and the caller has one `call.loop` edge to it. The hidden function is not a name in the program. Its edges are in the loop subsection.

```text
<<<start_loop_annot>>>
<<<end_loop_annot>>>
```

`effect` is an attribute, not a kind. It is `pure`, `impure`, or `mutable`. A store is mutable. A load, a file operation, a lock, a trap, a clock, `threads`, or `freemem` is impure. A print is not. It writes the log and does not change the program. A call takes the callee's effect. Mutable wins over impure, and impure wins over pure. `start` and `run` are impure even when the worker is pure. A function is pure when nothing in it raises that.

`called-by` on the human file is the callers of that function, read off the call edges.

Not in this index: trip counts, an `O()` class, `swap`, `issue`, or `sooner`. `--active` records call counts while the interpreter runs. That is a different record.
