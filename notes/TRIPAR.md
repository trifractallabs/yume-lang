# 1.2 tripar

The previous gate. The tree is now 1.3 tripar. `python3 conformance/check.py` prints `1.3 tripar`. This note is what 1.2 ran. The compiler is `compiler/tpcc`. The system is UMMES ("yu-mees"): the unified multimodal execution system. There is no second compiler.

`--run` interprets the bytecode. That interpreter is the oracle. `--asm` and `--target` compile that same bytecode. `--jit` compiles an `@inlined` function from it while the interpreter is still running, checks the native result against the oracle, and flips the dispatch slot. A native result that disagrees is dropped.

The Python compiler is gone. `lang/` has no parser, interpreter, or emitter. `aot/tpc.py` is gone. Those programs do not come back.

The suite is the 1.0 texts in `conformance/check.py`, including the rows that must be rejected. `make -C compiler test` is the battery and stays green. Spec text is still 1.0 in [USE.md](../USE.md). 1.2 was a compiler release, not a new spec. 1.3 is the same spec.

What the two hosts actually run is [implemented_in_compiler.md](implemented_in_compiler.md) and [implemented_in_enterpreter.md](implemented_in_enterpreter.md). [FIXES_NEEDED.md](FIXES_NEEDED.md) is only behavior that is present and wrong. A form that is not in USE is not a backlog.

What 1.2 ran, and only on the interpreter:

- Arithmetic the suite asks for: `**`, `/_/`, `~`, `+=`, `$=`, `!$=`, and `as`.
- `print`. If the program printed, stdout is the prints and there is no `result` line.
- Objects, fields, methods, `@childof`, and `@ismutationof`. A method receives `HERE` as an address. The program still loads and stores only pointer kind `cell`.
- Arrays, `do`, and named `leave`. The index `i` belongs to that `do`, including a nested one, and it is gone after the brace.
- Enums and `match @total`, desugared to `if`.
- `@static` and `@config` stick for the process. `@val` and `@config` reject a later store. `@xor` is a copy.
- `@ephemeral`, `state`, and absent slots.
- `@divzero` stand-in. A bare `1/0` is still division by zero.
- `@require`.
- `fork` / `start` / `finish`, `@mutex`, `lock`, `unlock`, and `hold`. In 1.2 every worker ran one lane after another. 1.3 threads a pure worker. The first store arms a `@mutex` cell. After that, both hosts reject a use outside `lock` or `hold`.
- `include`. The suite writes `/tmp/tp_lib.tpth_s` before that row.
- `saveArrayAsbmp`. The signal is `i32` 1 or 0. The file is a 24-bit bottom-up BMP.

`@NoFailTolerance` was rejected on purpose in 1.2, and it still is. `@gpuparallel` was a bind error in 1.2. In 1.3 a straight `@gpuparallel` function runs on the CPU, and a scalar branch is `a @gpuparallel function is uniform`. `namespace`, templates, and coroutines run on both hosts. The coroutine rules are a section of [USE.md](../USE.md). They are closed. 1.3 does not add a second copy, a value sent into `pause`, or a suspended call stack. A concurrent lane must not `resume` a copy another lane has not returned from. A pure worker cannot `pause`.

1.3 is [1.3.md](1.3.md). It has left the open list. The suite prints `1.3 tripar`.

`tpcc --asm` (amd64, then gcc) also prints the cross-language kernels: `sh aot/mix.sh`, `sh aot/battery.sh`, and `sh aot/tasks.sh` through rdp. That listing has f64 arithmetic, `as`, `print`, `@time["name"] watch`, `saveArrayAsbmp`, `savebmp`, `loadbmp`, `loadbytes`, `continue`, and `do`. `run worker in[n]` is fork then start. In 1.3 a pure worker (one `i32` in, one `f64` out, no shared cell) is threaded and the `f64` sum is still lane order `0 .. n-1`. `aot/battery.sh` and `aot/tasks.sh` link `-pthread`. A worker that takes a pointer, such as `locked`, stays on the calling thread. A `@mutex` cell is armed by its first store. After that, a use outside `lock` or `hold` is a failure on both hosts. `@static` and `@config` live in `.bss`. A guard skips the initializer after the first entry, including every element of an array. The interpreter keeps the same cells in a sticky vector. A call's frame is released when the call returns. `sh aot/battery.sh` also runs `tpcc --run` on the same N=2000000 program. The numbers next to C++ and Rust are the `--asm` rows.

Closed with this release. `emit_spirv.cpp` is an operation listing, and that listing is the SPIR-V backend. The header lists the SPIR-V atoms. The interpreter stamps `gpu=` from that table and does not launch. It is not a Vulkan module. arm64 and the C++ printer keep the older integer rows. They do not print f64, fork, `@time`, `saveArrayAsbmp`, or the file loads. There is no directory walk in the language. The language rows of `sh aot/tasks.sh` match C++ and Rust. The walk row stays C++ and Rust.
