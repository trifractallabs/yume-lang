# yume

The language is **yume**. It used to be typed "toplethos". The extensions did not change: a program is still `file.tpth_s`. Language spec **1.0** is [USE.md](USE.md). That file wins. [MATRIX.md](MATRIX.md) is the older decision log. The compiler is `compiler/tpcc`. The system is **UMMES** ("yu-mees"), the unified multimodal execution system: one program interprets the bytecode, compiles it, and JIT-compiles an `@inlined` function from that same bytecode while the interpreter is still running.

```bash
make -C compiler tpcc
compiler/tpcc --run file.tpth_s
compiler/tpcc --asm out.s file.tpth_s
compiler/tpcc --flow file.tpth_s
compiler/tpcc --jit file.tpth_s
```

`python3 conformance/check.py` is the 1.0 suite. A green run is release **1.4**. The forms that landed in 1.3 are in [USE.md](USE.md): concurrent lanes for a pure worker, page placement, SIMD and AVX, `dpbusd` (`vpdpbusd`, not BF16), uniform `@gpuparallel` on the CPU, layout `flow`, generics past one type parameter, `out[here]`, `include` once, balanced ternary, `rng`, `@comptime` / `@compeval`, and `defer` / `onfail` / `faildefer`. 1.4 adds the relation table, a running program reading its own flow, `halt` onto a same-shape body, `now`, and `steps`. What landed is [notes/1.4.md](notes/1.4.md). What stayed cut in 1.3 is [notes/1.3.md](notes/1.3.md). What 1.2 covered is [notes/TRIPAR.md](notes/TRIPAR.md). Coroutines are in the spec and they are closed. A lane must not resume a copy another lane has not returned from.

What the amd64 listing actually runs is [notes/implemented_in_compiler.md](notes/implemented_in_compiler.md). What the interpreter actually runs is [notes/implemented_in_enterpreter.md](notes/implemented_in_enterpreter.md). Behavior that is present and wrong is [notes/FIXES_NEEDED.md](notes/FIXES_NEEDED.md).

The Horner battery is `sh aot/battery.sh`. The mixed-ops checksum is `sh aot/mix.sh`. The other cross-language rows are `sh aot/tasks.sh`. A 1.0 yume program in those scripts is compiled with `tpcc`. The conformance suite is the release gate; those batteries are not.

This repo is the language. It is not the ESP32 watch firmware and not the IDE. The watch links it from [OIRIA_OS_espIDF](https://github.com/sera5m/OIRIA_OS_espIDF). The desktop editor is [toplethos-ide](https://github.com/sera5m/toplethos-ide).
