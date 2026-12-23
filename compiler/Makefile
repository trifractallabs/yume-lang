CXX = g++
CXXFLAGS = -std=c++20 -Wall -Wextra -Werror -O2 -Iinclude

SRC = src/diag.cpp src/types.cpp src/lex.cpp src/bind.cpp src/lower.cpp src/arith.cpp src/eval.cpp src/device.cpp \
      src/jit.cpp src/emit.cpp src/emit_amd64.cpp src/emit_arm64.cpp src/emit_cpp.cpp src/emit_spirv.cpp src/flow.cpp \
      src/mutate.cpp src/main.cpp

.PHONY: all test clean

all: tpcc

tpcc: $(SRC) src/rt_rng.c src/rt_rel.c include/tp/diag.hpp include/tp/types.hpp include/tp/token.hpp include/tp/unit.hpp include/tp/bytecode.hpp include/tp/arch.hpp include/tp/pointer.hpp include/tp/arith.hpp include/tp/eval.hpp include/tp/target.hpp include/tp/jit.hpp include/tp/flow.hpp include/tp/mutate.hpp
	gcc -Wall -Wextra -Werror -O2 -c src/rt_rng.c -o rt_rng.o
	gcc -Wall -Wextra -Werror -O2 -c src/rt_rel.c -o rt_rel.o
	$(CXX) $(CXXFLAGS) -o tpcc $(SRC) rt_rng.o rt_rel.o -ldl -pthread

test: tpcc
	./tpcc --run tests/add.tpth_s | grep -qx 'result 42'
	./tpcc --run tests/wide.tpth_s | grep -qx 'result 42'
	./tpcc --dump-bytecode tests/wide.tpth_s | grep -q 'i64 bits=64'
	./tpcc --asm /tmp/tpcc_add.s tests/add.tpth_s
	gcc -o /tmp/tpcc_add /tmp/tpcc_add.s
	set +e; /tmp/tpcc_add; code=$$?; set -e; test $$code -eq 42
	grep -q '$$42' /tmp/tpcc_add.s
	if grep -q ' add ' /tmp/tpcc_add.s; then echo 'asm ran before eval'; exit 1; fi
	./tpcc --target cpp /tmp/tpcc_add.cpp tests/add.tpth_s
	g++ -o /tmp/tpcc_add_cpp /tmp/tpcc_add.cpp
	set +e; /tmp/tpcc_add_cpp; code=$$?; set -e; test $$code -eq 42
	./tpcc --target arm64 /tmp/tpcc_add.arm tests/add.tpth_s
	grep -q '#42' /tmp/tpcc_add.arm
	./tpcc --target spirv /tmp/tpcc_wide.spv tests/wide.tpth_s
	grep -q 'OpConstant %i64 42' /tmp/tpcc_wide.spv
	if grep -q OpIAdd /tmp/tpcc_wide.spv; then echo 'spirv ran before eval'; exit 1; fi
	if ./tpcc --asm /tmp/tpcc_ui.s tests/ui.tpth_s >/tmp/tpcc_ui.err 2>&1; then echo 'amd64 accepted ui32'; exit 1; fi
	grep -q 'no amd64 row for ui32' /tmp/tpcc_ui.err
	./tpcc --target cpp /tmp/tpcc_ui.cpp tests/ui.tpth_s
	grep -q uint32_t /tmp/tpcc_ui.cpp
	./tpcc --run tests/loop.tpth_s | grep -qx 'result 6'
	./tpcc --asm /tmp/tpcc_loop.s tests/loop.tpth_s
	gcc -o /tmp/tpcc_loop /tmp/tpcc_loop.s
	set +e; /tmp/tpcc_loop; code=$$?; set -e; test $$code -eq 6
	./tpcc --target cpp /tmp/tpcc_loop.cpp tests/loop.tpth_s
	g++ -o /tmp/tpcc_loop_cpp /tmp/tpcc_loop.cpp
	set +e; /tmp/tpcc_loop_cpp; code=$$?; set -e; test $$code -eq 6
	./tpcc --target spirv /tmp/tpcc_loop.spv tests/loop.tpth_s
	grep -q OpBranchConditional /tmp/tpcc_loop.spv
	grep -q OpIAdd /tmp/tpcc_loop.spv
	./tpcc --asm /tmp/tpcc_id.s tests/id.tpth_s
	grep -q '%edi' /tmp/tpcc_id.s
	if ./tpcc --run tests/fall.tpth_s >/tmp/tpcc_fall.err 2>&1; then echo 'missing return was accepted'; exit 1; fi
	grep -q 'does not return' /tmp/tpcc_fall.err
	if ./tpcc --run tests/onepath.tpth_s >/tmp/tpcc_one.err 2>&1; then echo 'one path return was accepted'; exit 1; fi
	grep -q 'does not return' /tmp/tpcc_one.err
	if ./tpcc --run tests/shiftbad.tpth_s >/tmp/tpcc_shbad.err 2>&1; then echo 'shift 32 was accepted'; exit 1; fi
	grep -q 'shift count is outside' /tmp/tpcc_shbad.err
	if ./tpcc --run tests/negmin.tpth_s >/tmp/tpcc_negmin.err 2>&1; then echo 'neg min was accepted'; exit 1; fi
	grep -q 'lowest signed value' /tmp/tpcc_negmin.err
	if ./tpcc --run tests/divmin.tpth_s >/tmp/tpcc_divmin.err 2>&1; then echo 'div min was accepted'; exit 1; fi
	grep -q 'lowest signed value divided by -1' /tmp/tpcc_divmin.err
	./tpcc --run tests/shift.tpth_s | grep -qx 'result 8'
	./tpcc --run tests/neg.tpth_s | grep -qx 'result -5'
	./tpcc --run tests/wide_shl.tpth_s | grep -qx 'result 4'
	./tpcc --dump-bytecode tests/wide_shl.tpth_s | grep -q 'i64 bits=64'
	./tpcc --run tests/range.tpth_s | grep -qx 'result 7'
	./tpcc --asm /tmp/tpcc_range.s tests/range.tpth_s
	grep -q ' ja ' /tmp/tpcc_range.s
	if grep -q setge /tmp/tpcc_range.s; then echo 'range if still setcc'; exit 1; fi
	gcc -o /tmp/tpcc_range /tmp/tpcc_range.s
	set +e; /tmp/tpcc_range; code=$$?; set -e; test $$code -eq 7
	./tpcc --target cpp /tmp/tpcc_range.cpp tests/range.tpth_s
	g++ -o /tmp/tpcc_range_cpp /tmp/tpcc_range.cpp
	set +e; /tmp/tpcc_range_cpp; code=$$?; set -e; test $$code -eq 7
	./tpcc --target spirv /tmp/tpcc_range.spv tests/range.tpth_s
	grep -q OpUGreaterThan /tmp/tpcc_range.spv
	./tpcc --run tests/rangeout.tpth_s | grep -qx 'result 9'
	./tpcc --run tests/stored.tpth_s | grep -qx 'result 5'
	./tpcc --asm /tmp/tpcc_stored.s tests/stored.tpth_s
	grep -q setge /tmp/tpcc_stored.s
	./tpcc --run tests/call.tpth_s | grep -qx 'result 42'
	./tpcc --dump-bytecode tests/call.tpth_s | grep -q 'drop=1'
	./tpcc --asm /tmp/tpcc_call.s tests/call.tpth_s
	gcc -o /tmp/tpcc_call /tmp/tpcc_call.s
	set +e; /tmp/tpcc_call; code=$$?; set -e; test $$code -eq 42
	./tpcc --flow tests/loop.tpth_s
	grep -q 'branch.bool_false' tests/loop.tpth_fh
	grep -q 'branch.jump' tests/loop.tpth_fh
	grep -q 'back 1' tests/loop.tpth_fh
	grep -q 'depend.back' tests/loop.tpth_fh
	grep -q '<<<start_loop_annot>>>' tests/loop.tpth_fh
	grep -q 'call.loop' tests/loop.tpth_fh
	grep -q 'fn hidden' tests/loop.tpth_fh
	grep -q 'kind 4 5 loop' tests/loop.tpth_f
	grep -q 'kind 1 1 bool_false' tests/loop.tpth_f
	grep -q 'kind 4 1 call' tests/loop.tpth_f
	grep -q '<<<start_flow_annot>>>' tests/loop.tpth_f
	grep -q '<<<---------break----->>>' tests/loop.tpth_fh
	grep -q '<<<attri_annot>>>' tests/loop.tpth_fh
	rm -f tests/loop.tpth_f tests/loop.tpth_fh
	rm -f tests/add.tpth_f tests/add.tpth_fh /dev/shm/yume-tests_add.tpth_f /dev/shm/yume-tests_add.tpth_fh
	./tpcc --annot disk --flow tests/add.tpth_s
	test -f tests/add.tpth_f
	test ! -e /dev/shm/yume-tests_add.tpth_f
	grep -q '^where disk' tests/add.tpth_f
	rm -f tests/add.tpth_f tests/add.tpth_fh
	rm -f /dev/shm/yume-tests_loop.tpth_f /dev/shm/yume-tests_loop.tpth_fh
	./tpcc --annot ram --flow tests/loop.tpth_s
	test ! -e tests/loop.tpth_f
	test ! -e tests/loop.tpth_fh
	grep -q '^where ram' /dev/shm/yume-tests_loop.tpth_f
	grep -q '^where ram' /dev/shm/yume-tests_loop.tpth_fh
	grep -q 'branch.bool_false' /dev/shm/yume-tests_loop.tpth_fh
	grep -q '<<<start_flow_annot>>>' /dev/shm/yume-tests_loop.tpth_f
	rm -f /dev/shm/yume-tests_loop.tpth_f /dev/shm/yume-tests_loop.tpth_fh
	./tpcc --annot both --flow tests/add.tpth_s
	grep -q '^where disk' tests/add.tpth_f
	grep -q '^where ram' /dev/shm/yume-tests_add.tpth_f
	dgen=$$(awk 'NR==1 && $$1=="gen" { print $$2; exit }' tests/add.tpth_f); rgen=$$(awk 'NR==1 && $$1=="gen" { print $$2; exit }' /dev/shm/yume-tests_add.tpth_f); test -n "$$dgen"; test "$$dgen" = "$$rgen"
	rm -f tests/add.tpth_f tests/add.tpth_fh /dev/shm/yume-tests_add.tpth_f /dev/shm/yume-tests_add.tpth_fh
	./tpcc --flow tests/call.tpth_s
	grep -q 'call.call' tests/call.tpth_fh
	grep -q 'effect pure' tests/call.tpth_fh
	grep -q '@call ann 0' tests/call.tpth_fh
	rm -f tests/call.tpth_f tests/call.tpth_fh
	./tpcc --flow tests/range.tpth_s
	grep -q 'branch.range_out' tests/range.tpth_fh
	grep -q 'kind 1 3 range_out' tests/range.tpth_f
	rm -f tests/range.tpth_f tests/range.tpth_fh
	./tpcc --flow tests/mxout.tpth_s
	grep -q '@mark mutex' tests/mxout.tpth_fh
	grep -q 'fn 0 main effect pure' tests/mxout.tpth_fh
	grep -q '<<<start_attribute_annot>>>' tests/mxout.tpth_f
	rm -f tests/mxout.tpth_f tests/mxout.tpth_fh
	./tpcc --mutate tests/add.tpth_s
	git --git-dir=tests/add.tpth_s.tpth_fork.git log --format=%s fn/main | grep -q '^mutate main'
	git --git-dir=tests/add.tpth_s.tpth_fork.git diff fn/main~1 fn/main | grep -q '42'
	rm -rf tests/add.tpth_s.tpth_fork.git
	./tpcc --run tests/fork.tpth_s | grep -qx 'result 1'
	git --git-dir=tests/fork.tpth_s.tpth_fork.git log --format=%s fn/base | grep -q '^mutate base'
	git --git-dir=tests/fork.tpth_s.tpth_fork.git diff fn/base~1 fn/base | grep -q 'imm 2'
	rm -rf tests/fork.tpth_s.tpth_fork.git
	if ./tpcc --rewrite tests/fork.tpth_s >/tmp/tpcc_rw.err 2>&1; then echo 'disagreeing rewrite was accepted'; exit 1; fi
	grep -q 'rewrite disagrees' /tmp/tpcc_rw.err
	git --git-dir=tests/fork.tpth_s.tpth_fork.git log --format=%s fn/base | grep -q 'origin base'
	git --git-dir=tests/fork.tpth_s.tpth_fork.git log --format=%s fn/base | grep -q 'disagree'
	rm -rf tests/fork.tpth_s.tpth_fork.git
	./tpcc --rewrite tests/same.tpth_s >/tmp/tpcc_same.err
	git --git-dir=tests/same.tpth_s.tpth_fork.git log --format=%s fn/base | grep -q 'origin base'
	git --git-dir=tests/same.tpth_s.tpth_fork.git log --format=%s fn/base | grep -q ' agree '
	rm -rf tests/same.tpth_s.tpth_fork.git
	./tpcc --run tests/pow.tpth_s | grep -qx 'result 32'
	./tpcc --asm /tmp/tpcc_pow.s tests/pow.tpth_s
	gcc -o /tmp/tpcc_pow /tmp/tpcc_pow.s
	set +e; /tmp/tpcc_pow; code=$$?; set -e; test $$code -eq 32
	./tpcc --run tests/floor.tpth_s | grep -qx 'result 7'
	./tpcc --asm /tmp/tpcc_floor.s tests/floor.tpth_s
	gcc -o /tmp/tpcc_floor /tmp/tpcc_floor.s
	set +e; /tmp/tpcc_floor; code=$$?; set -e; test $$code -eq 7
	if ./tpcc --run tests/powbad.tpth_s >/tmp/tpcc_powbad.err 2>&1; then echo 'negative power was accepted'; exit 1; fi
	grep -q 'negative power' /tmp/tpcc_powbad.err
	./tpcc --flow tests/loop.tpth_s
	grep -q 'span ' tests/loop.tpth_fh
	rm -f tests/loop.tpth_f tests/loop.tpth_fh
	./tpcc --run tests/hint.tpth_s | grep -qx 'result 24'
	./tpcc --dump-bytecode tests/hint.tpth_s | grep -q 'shl i32'
	./tpcc --asm /tmp/tpcc_hint.s tests/hint.tpth_s
	gcc -o /tmp/tpcc_hint /tmp/tpcc_hint.s
	set +e; /tmp/tpcc_hint; code=$$?; set -e; test $$code -eq 24
	./tpcc --flow tests/hint.tpth_s
	grep -q 'jit_hint mul_pow2' tests/hint.tpth_fh
	rm -f tests/hint.tpth_f tests/hint.tpth_fh
	./tpcc --run tests/hintid.tpth_s | grep -qx 'result 5'
	./tpcc --dump-bytecode tests/hintid.tpth_s | grep -q 'mov i32'
	if ./tpcc --run tests/hintbad.tpth_s >/tmp/tpcc_hintbad.err 2>&1; then echo 'unknown jit_hint was accepted'; exit 1; fi
	grep -q 'not in this stage' /tmp/tpcc_hintbad.err
	./tpcc --run tests/hintbit.tpth_s | grep -qx 'result 6'
	./tpcc --dump-bytecode tests/hintbit.tpth_s | awk '/^fn id /,/^fn main /' > /tmp/tpcc_hintbit.txt
	if grep -q 'or i32' /tmp/tpcc_hintbit.txt; then echo 'or 0 was left'; exit 1; fi
	./tpcc --run tests/hintnot.tpth_s | grep -qx 'result 1'
	./tpcc --dump-bytecode tests/hintnot.tpth_s | grep -q 'bitnot i32'
	./tpcc --asm /tmp/tpcc_hintnot.s tests/hintnot.tpth_s
	gcc -o /tmp/tpcc_hintnot /tmp/tpcc_hintnot.s
	set +e; /tmp/tpcc_hintnot; code=$$?; set -e; test $$code -eq 1
	./tpcc --run tests/hintmul.tpth_s | grep -qx 'result 45'
	./tpcc --dump-bytecode tests/hintmul.tpth_s | grep -q 'shl i32'
	./tpcc --dump-bytecode tests/hintmul.tpth_s | grep -q 'sub i32'
	./tpcc --asm /tmp/tpcc_hintmul.s tests/hintmul.tpth_s
	gcc -o /tmp/tpcc_hintmul /tmp/tpcc_hintmul.s
	set +e; /tmp/tpcc_hintmul; code=$$?; set -e; test $$code -eq 45
	./tpcc --run tests/hintshift.tpth_s | grep -qx 'result 32'
	./tpcc --dump-bytecode tests/hintshift.tpth_s | grep -q 'imm i32 bits=32 5'
	./tpcc --run tests/hintwide.tpth_s | grep -qx 'result 0'
	./tpcc --dump-bytecode tests/hintwide.tpth_s | grep -q 'imm i32 bits=32 20'
	./tpcc --run tests/hintind.tpth_s | grep -qx 'result 42'
	./tpcc --dump-bytecode tests/hintind.tpth_s | awk '/^fn main /,/^$$/' > /tmp/tpcc_hintind.txt
	if grep -q 'mul i32' /tmp/tpcc_hintind.txt; then echo 'induction left the multiply'; exit 1; fi
	./tpcc --asm /tmp/tpcc_hintind.s tests/hintind.tpth_s
	gcc -o /tmp/tpcc_hintind /tmp/tpcc_hintind.s
	set +e; /tmp/tpcc_hintind; code=$$?; set -e; test $$code -eq 42
	./tpcc --run tests/hintkeep.tpth_s | grep -qx 'result 44'
	./tpcc --dump-bytecode tests/hintkeep.tpth_s | grep -q 'mul i32'
	./tpcc --run tests/coro.tpth_s | grep -qx 'result 3'
	./tpcc --asm /tmp/tpcc_coro.s tests/coro.tpth_s
	gcc -o /tmp/tpcc_coro /tmp/tpcc_coro.s
	set +e; /tmp/tpcc_coro; code=$$?; set -e; test $$code -eq 3
	if ./tpcc --run tests/corodone.tpth_s >/tmp/tpcc_corodone.err 2>&1; then echo 'a finished coroutine resumed'; exit 1; fi
	grep -q 'coroutine is finished' /tmp/tpcc_corodone.err
	./tpcc --run tests/corolater.tpth_s | grep -qx 'result 178'
	./tpcc --asm /tmp/tpcc_corolater.s tests/corolater.tpth_s
	gcc -o /tmp/tpcc_corolater /tmp/tpcc_corolater.s
	set +e; /tmp/tpcc_corolater; code=$$?; set -e; test $$code -eq 178
	./tpcc --run tests/corodo.tpth_s | grep -qx 'result 7'
	./tpcc --asm /tmp/tpcc_corodo.s tests/corodo.tpth_s
	gcc -o /tmp/tpcc_corodo /tmp/tpcc_corodo.s
	set +e; /tmp/tpcc_corodo; code=$$?; set -e; test $$code -eq 7
	./tpcc --run tests/coronest.tpth_s | grep -qx 'result 27'
	./tpcc --asm /tmp/tpcc_coronest.s tests/coronest.tpth_s
	gcc -o /tmp/tpcc_coronest /tmp/tpcc_coronest.s
	set +e; /tmp/tpcc_coronest; code=$$?; set -e; test $$code -eq 27
	./tpcc --run tests/corostmt.tpth_s | grep -qx 'result 2'
	if ./tpcc --run tests/coroself.tpth_s >/tmp/tpcc_coroself.err 2>&1; then echo 'a coroutine resumed itself'; exit 1; fi
	grep -q 'coroutine is already running' /tmp/tpcc_coroself.err
	./tpcc --asm /tmp/tpcc_coroself.s tests/coroself.tpth_s
	gcc -o /tmp/tpcc_coroself /tmp/tpcc_coroself.s
	set +e; /tmp/tpcc_coroself; code=$$?; set -e; test $$code -ne 0
	./tpcc --run tests/corof64.tpth_s | grep -qx 'result 1'
	./tpcc --asm /tmp/tpcc_corof64.s tests/corof64.tpth_s
	gcc -o /tmp/tpcc_corof64 /tmp/tpcc_corof64.s
	set +e; /tmp/tpcc_corof64; code=$$?; set -e; test $$code -eq 1
	./tpcc --run tests/f64cmp.tpth_s | grep -qx 'result 1'
	./tpcc --asm /tmp/tpcc_f64cmp.s tests/f64cmp.tpth_s
	gcc -o /tmp/tpcc_f64cmp /tmp/tpcc_f64cmp.s
	set +e; /tmp/tpcc_f64cmp; code=$$?; set -e; test $$code -eq 1
	./tpcc --run tests/ns.tpth_s | grep -qx 'result 4'
	./tpcc --asm /tmp/tpcc_ns.s tests/ns.tpth_s
	gcc -o /tmp/tpcc_ns /tmp/tpcc_ns.s
	set +e; /tmp/tpcc_ns; code=$$?; set -e; test $$code -eq 4
	./tpcc --run tests/tpl.tpth_s | grep -qx 'result 7'
	./tpcc --run tests/tpli64.tpth_s | grep -qx 'result 7'
	./tpcc --dump-bytecode tests/tpli64.tpth_s | grep -q 'i64 bits=64'
	./tpcc --flow tests/jit.tpth_s
	grep -q '@mark inlined' tests/jit.tpth_fh
	rm -f tests/jit.tpth_f tests/jit.tpth_fh
	./tpcc --target cpp /tmp/tpcc_call.cpp tests/call.tpth_s
	g++ -o /tmp/tpcc_call_cpp /tmp/tpcc_call.cpp
	set +e; /tmp/tpcc_call_cpp; code=$$?; set -e; test $$code -eq 42
	if ./tpcc --target spirv /tmp/tpcc_call.spv tests/call.tpth_s >/tmp/tpcc_callspv.err 2>&1; then echo 'spirv accepted a call'; exit 1; fi
	grep -q 'calling convention' /tmp/tpcc_callspv.err
	./tpcc --run tests/nest.tpth_s | grep -qx 'result 6'
	./tpcc --asm /tmp/tpcc_nest.s tests/nest.tpth_s
	gcc -o /tmp/tpcc_nest /tmp/tpcc_nest.s
	set +e; /tmp/tpcc_nest; code=$$?; set -e; test $$code -eq 6
	./tpcc --target cpp /tmp/tpcc_nest.cpp tests/nest.tpth_s
	g++ -o /tmp/tpcc_nest_cpp /tmp/tpcc_nest.cpp
	set +e; /tmp/tpcc_nest_cpp; code=$$?; set -e; test $$code -eq 6
	./tpcc --dump-bytecode tests/loop.tpth_s | grep -q 'inc=3'
	./tpcc --dump-bytecode tests/loop.tpth_s | grep -q 'forward=1'
	./tpcc --dump-bytecode tests/loop.tpth_s | grep -q 'cost=unknown'
	./tpcc --active tests/active.tpth_s | grep -q 'symbol id calls=2 callers=main'
	./tpcc --active tests/active.tpth_s | grep -q 'symbol main calls=1 callers=-'
	./tpcc --active tests/active.tpth_s | grep -q 'cost=unknown'
	nproc=$$(getconf _NPROCESSORS_ONLN); ./tpcc --run tests/threads.tpth_s | grep -qx "result $$nproc"
	./tpcc --asm /tmp/tpcc_threads.s tests/threads.tpth_s
	gcc -o /tmp/tpcc_threads /tmp/tpcc_threads.s
	set +e; /tmp/tpcc_threads; code=$$?; set -e; test $$code -eq $$(getconf _NPROCESSORS_ONLN)
	./tpcc --target cpp /tmp/tpcc_threads.cpp tests/threads.tpth_s
	g++ -o /tmp/tpcc_threads_cpp /tmp/tpcc_threads.cpp
	set +e; /tmp/tpcc_threads_cpp; code=$$?; set -e; test $$code -eq $$(getconf _NPROCESSORS_ONLN)
	if ./tpcc --target spirv /tmp/tpcc_threads.spv tests/threads.tpth_s >/tmp/tpcc_thspv.err 2>&1; then echo 'spirv accepted threads'; exit 1; fi
	grep -q 'no spirv row' /tmp/tpcc_thspv.err
	./tpcc --run tests/freemem.tpth_s | awk '{ if ($$2+0 < 1048576) exit 1 }'
	./tpcc --dump-bytecode tests/freemem.tpth_s | grep -q freemem
	./tpcc --target cpp /tmp/tpcc_free.cpp tests/freemem.tpth_s
	g++ -o /tmp/tpcc_free /tmp/tpcc_free.cpp
	./tpcc --asm /tmp/tpcc_shlive.s tests/shlive.tpth_s
	grep -q 'jae .Ltp_fail' /tmp/tpcc_shlive.s
	gcc -o /tmp/tpcc_shlive /tmp/tpcc_shlive.s
	set +e; /tmp/tpcc_shlive; code=$$?; set -e; test $$code -eq 8
	./tpcc --dump-types tests/add.tpth_s | grep -q 'ptr cell'
	./tpcc --dump-types tests/add.tpth_s | grep -q 'ptr ffi'
	./tpcc --dump-types tests/add.tpth_s | grep -q 'ptr inlined'
	./tpcc --dump-types tests/add.tpth_s | grep -q 'ptr jit-fn'
	./tpcc --dump-types tests/add.tpth_s | grep -q 'ptr jit-var'
	./tpcc --dump-types tests/add.tpth_s | grep -q 'ptr neuron'
	./tpcc --dump-types tests/add.tpth_s | grep -q 'ptr manager'
	./tpcc --dump-bytecode tests/add.tpth_s | grep -q 'pointers cell=- ffi=- inlined=- jit-fn=- jit-var=- neuron=- manager=-'
	./tpcc --run tests/ptr.tpth_s | grep -qx 'result 3'
	./tpcc --dump-bytecode tests/ptr.tpth_s | grep -q 'pointers cell=yes ffi=- inlined=- jit-fn=- jit-var=- neuron=- manager=-'
	./tpcc --asm /tmp/tpcc_ptr.s tests/ptr.tpth_s
	gcc -o /tmp/tpcc_ptr /tmp/tpcc_ptr.s
	set +e; /tmp/tpcc_ptr; code=$$?; set -e; test $$code -eq 3
	./tpcc --target cpp /tmp/tpcc_ptr.cpp tests/ptr.tpth_s
	g++ -o /tmp/tpcc_ptr_cpp /tmp/tpcc_ptr.cpp
	set +e; /tmp/tpcc_ptr_cpp; code=$$?; set -e; test $$code -eq 3
	./tpcc --target arm64 /tmp/tpcc_ptr.arm tests/ptr.tpth_s
	grep -q 'bl bump' /tmp/tpcc_ptr.arm
	if ./tpcc --target spirv /tmp/tpcc_ptr.spv tests/ptr.tpth_s >/tmp/tpcc_ptrspv.err 2>&1; then echo 'spirv accepted a pointer parameter'; exit 1; fi
	grep -q 'calling convention' /tmp/tpcc_ptrspv.err
	./tpcc --run tests/cell.tpth_s | grep -qx 'result 2'
	./tpcc --asm /tmp/tpcc_cell.s tests/cell.tpth_s
	gcc -o /tmp/tpcc_cell /tmp/tpcc_cell.s
	set +e; /tmp/tpcc_cell; code=$$?; set -e; test $$code -eq 2
	./tpcc --target cpp /tmp/tpcc_cell.cpp tests/cell.tpth_s
	g++ -o /tmp/tpcc_cell_cpp /tmp/tpcc_cell.cpp
	set +e; /tmp/tpcc_cell_cpp; code=$$?; set -e; test $$code -eq 2
	if ./tpcc --target spirv /tmp/tpcc_cell.spv tests/cell.tpth_s >/tmp/tpcc_cellspv.err 2>&1; then echo 'spirv accepted a cell pointer'; exit 1; fi
	grep -q 'no spirv row for cell' /tmp/tpcc_cellspv.err
	grep -q 'shader does not keep a host pointer' /tmp/tpcc_cellspv.err
	if ./tpcc --run tests/ptrord.tpth_s >/tmp/tpcc_ptrord.err 2>&1; then echo 'ordered pointer compare was accepted'; exit 1; fi
	grep -q 'ordered compare of pointers' /tmp/tpcc_ptrord.err
	./tpcc --dump-bytecode tests/jit.tpth_s | grep -q 'device hot run=cpu reason=scalar gpu-ops=yes'
	./tpcc --dump-bytecode tests/jit.tpth_s | grep -q 'add i32 bits=32 t' 
	./tpcc --dump-bytecode tests/jit.tpth_s | grep -q 'gpu=yes'
	./tpcc --dump-bytecode tests/threads.tpth_s | grep -q 'gpu=no'
	./tpcc --dump-bytecode tests/jit.tpth_s | grep -q 'inlined=yes'
	if ./tpcc --jit tests/jitbad.tpth_s >/tmp/tpcc_jitbad.err 2>&1; then echo 'impure inlined was accepted'; exit 1; fi
	grep -q 'not pure (call)' /tmp/tpcc_jitbad.err
	./tpcc --jit tests/jit.tpth_s >/tmp/tpcc_jit.out
	grep -q 'jit hot run=cpu reason=scalar gpu-ops=yes dirty=yes jit-fn=yes check=same' /tmp/tpcc_jit.out
	grep -q 'jit sum_n run=cpu reason=scalar gpu-ops=yes dirty=- jit-fn=- check=-' /tmp/tpcc_jit.out
	grep -qx 'result 0' /tmp/tpcc_jit.out || grep -q '^result 0$$' /tmp/tpcc_jit.out
	awk '/^jit sum_n / { for (i = 1; i <= NF; i++) if ($$i ~ /^interp_us=/) interp = substr($$i, 11) } /^jit hot / { for (i = 1; i <= NF; i++) if ($$i ~ /^native_us=/) native = substr($$i, 11) } END { if (native+0 <= 0 || interp+0 <= native+0) exit 1 }' /tmp/tpcc_jit.out
	rm -rf tests/jitround.tpth_s.tpth_fork.git
	rm -f tests/jitround.tpth_d tests/jitround.tpth_f tests/jitround.tpth_fh
	./tpcc --jit tests/jitround.tpth_s >/tmp/tpcc_jitround.out
	grep -q 'jit hot .*dirty=yes jit-fn=yes check=same hook=replace warn=1' /tmp/tpcc_jitround.out
	grep -qx 'result 0' /tmp/tpcc_jitround.out
	grep -q 'why: replace' tests/jitround.tpth_d
	grep -q 'imm 2' tests/jitround.tpth_d
	grep -q '<<<start_flow_annot>>>' tests/jitround.tpth_f
	set -e; tip=$$(git --git-dir=tests/jitround.tpth_s.tpth_fork.git rev-parse refs/heads/fn/hot); ./tpcc --rollback tests/jitround.tpth_s | grep -qx 'rollback 1'; if grep -q 'why: replace' tests/jitround.tpth_d; then echo 'rollback left the summary'; exit 1; fi; git --git-dir=tests/jitround.tpth_s.tpth_fork.git merge-base --is-ancestor $$tip refs/heads/oplog
	rm -rf tests/jitround.tpth_s.tpth_fork.git
	rm -f tests/jitround.tpth_d tests/jitround.tpth_f tests/jitround.tpth_fh
	./tpcc --run tests/undor.tpth_s | grep -qx 'result 0'
	test -f tests/undor.tpth_d
	if grep -q 'why: replace' tests/undor.tpth_d; then echo 'rolled back diff stayed'; exit 1; fi
	awk '/^fn [0-9]+ hot / { hot = 1; next } /^fn / { hot = 0 } hot && /branch\.bool_false/ { found = 1 } END { exit found ? 1 : 0 }' tests/undor.tpth_fh
	if ./tpcc --asm /tmp/tpcc_undor.s tests/rollhost.tpth_s >/tmp/tpcc_undor.err 2>&1; then echo 'listing accepted rollback'; exit 1; fi
	grep -q 'rollback is a host record' /tmp/tpcc_undor.err
	rm -rf tests/undor.tpth_s.tpth_fork.git
	rm -f tests/undor.tpth_d tests/undor.tpth_f tests/undor.tpth_fh /tmp/tpcc_undor.s
	rm -rf tests/annot.tpth_s.tpth_fork.git
	rm -f tests/annot.tpth_d tests/annot.tpth_f tests/annot.tpth_fh
	rm -f /dev/shm/yume-tests_annot.tpth_d /dev/shm/yume-tests_annot.tpth_f /dev/shm/yume-tests_annot.tpth_fh
	./tpcc --annot ram --run tests/annot.tpth_s | grep -qx 'result 0'
	test -f tests/annot.tpth_f
	grep -q '^where disk' tests/annot.tpth_f
	grep -q '^where ram' /dev/shm/yume-tests_annot.tpth_f
	grep -q '<<<start_flow_annot>>>' tests/annot.tpth_f
	grep -q 'why: replace' tests/annot.tpth_d
	if grep -q 'why: replace' /dev/shm/yume-tests_annot.tpth_d; then echo 'ram summary kept a rolled-back why'; exit 1; fi
	dgen=$$(awk 'NR==1 && $$1=="gen" { print $$2; exit }' tests/annot.tpth_f); rgen=$$(awk 'NR==1 && $$1=="gen" { print $$2; exit }' /dev/shm/yume-tests_annot.tpth_f); test -n "$$dgen"; test "$$rgen" -gt "$$dgen"
	rm -rf tests/annot.tpth_s.tpth_fork.git
	rm -f tests/annot.tpth_d tests/annot.tpth_f tests/annot.tpth_fh
	rm -f /dev/shm/yume-tests_annot.tpth_d /dev/shm/yume-tests_annot.tpth_f /dev/shm/yume-tests_annot.tpth_fh
	rm -rf tests/cmp.tpth_s.tpth_fork.git
	rm -f tests/cmp.tpth_d tests/cmp.tpth_f tests/cmp.tpth_fh
	./tpcc --run tests/cmp.tpth_s | grep -qx 'result 0'
	grep -q 'why: compare' tests/cmp.tpth_d
	if git --git-dir=tests/cmp.tpth_s.tpth_fork.git log --format=%s refs/heads/fn/p | grep -q 'mutate p'; then echo 'rolled-back branch still carries the body'; exit 1; fi
	git --git-dir=tests/cmp.tpth_s.tpth_fork.git log --format=%s refs/heads/oplog | grep -q 'mutate p'
	git --git-dir=tests/cmp.tpth_s.tpth_fork.git log --format=%s refs/heads/fn/q | grep -q 'mutate q'
	rm -rf tests/cmp.tpth_s.tpth_fork.git
	rm -f tests/cmp.tpth_d tests/cmp.tpth_f tests/cmp.tpth_fh
	rm -rf tests/steps.tpth_s.tpth_fork.git
	rm -f tests/steps.tpth_d tests/steps.tpth_f tests/steps.tpth_fh
	./tpcc --run tests/steps.tpth_s | grep -qx 'result 0'
	if git --git-dir=tests/steps.tpth_s.tpth_fork.git log --format=%s refs/heads/fn/hot | grep -q 'mutate hot'; then echo 'two rollbacks left a mutate on the branch'; exit 1; fi
	git --git-dir=tests/steps.tpth_s.tpth_fork.git log --format=%s refs/heads/oplog | grep -q 'mutate hot'
	rm -rf tests/steps.tpth_s.tpth_fork.git
	rm -f tests/steps.tpth_d tests/steps.tpth_f tests/steps.tpth_fh
	if ./tpcc --asm /tmp/tpcc_annothost.s tests/annothost.tpth_s >/tmp/tpcc_annothost.err 2>&1; then echo 'listing accepted annot'; exit 1; fi
	grep -q 'annot is a host record' /tmp/tpcc_annothost.err
	rm -f /tmp/tpcc_annothost.s
	if ./tpcc --jit tests/jitreplbad.tpth_s >/tmp/tpcc_jitreplbad.err 2>&1; then echo 'a different shape was accepted'; exit 1; fi
	grep -q 'replace wants the same shape' /tmp/tpcc_jitreplbad.err
	./tpcc --run tests/mix.tpth_s | grep -qx 'result 0'
	./tpcc --asm /tmp/tpcc_mix.s tests/mix.tpth_s
	gcc -o /tmp/tpcc_mix /tmp/tpcc_mix.s
	set +e; /tmp/tpcc_mix; code=$$?; set -e; test $$code -eq 0
	./tpcc --target cpp /tmp/tpcc_mix.cpp tests/mix.tpth_s
	g++ -o /tmp/tpcc_mix_cpp /tmp/tpcc_mix.cpp
	set +e; /tmp/tpcc_mix_cpp; code=$$?; set -e; test $$code -eq 0
	./tpcc --jit tests/mix.tpth_s >/tmp/tpcc_mixjit.out
	grep -q 'jit hot run=cpu reason=scalar gpu-ops=yes dirty=yes jit-fn=yes check=same' /tmp/tpcc_mixjit.out
	grep -q 'jit mix ' /tmp/tpcc_mixjit.out
	grep -qx 'result 0' /tmp/tpcc_mixjit.out
	awk '/^jit mix / { for (i = 1; i <= NF; i++) if ($$i ~ /^interp_us=/) interp = substr($$i, 11) } /^jit hot / { for (i = 1; i <= NF; i++) if ($$i ~ /^native_us=/) native = substr($$i, 11) } END { if (native+0 <= 0 || interp+0 <= native+0) exit 1 }' /tmp/tpcc_mixjit.out
	./tpcc --dump-tokens tests/add.tpth_s >/tmp/tpcc_tokens.txt
	grep -q 'fn' /tmp/tpcc_tokens.txt
	if ./tpcc --run tests/mxout.tpth_s >/tmp/tpcc_mxout.err 2>&1; then echo 'mutex read was accepted'; exit 1; fi
	grep -q 'outside lock or hold' /tmp/tpcc_mxout.err
	./tpcc --asm /tmp/tpcc_mxout.s tests/mxout.tpth_s
	gcc -o /tmp/tpcc_mxout /tmp/tpcc_mxout.s
	set +e; /tmp/tpcc_mxout; code=$$?; set -e; test $$code -ne 0
	if ./tpcc --run tests/f64div.tpth_s >/tmp/tpcc_f64div.err 2>&1; then echo 'f64/0 was accepted'; exit 1; fi
	grep -q 'division by zero' /tmp/tpcc_f64div.err
	./tpcc --asm /tmp/tpcc_f64div.s tests/f64div.tpth_s
	gcc -o /tmp/tpcc_f64div /tmp/tpcc_f64div.s
	set +e; /tmp/tpcc_f64div; code=$$?; set -e; test $$code -ne 0
	rm -f /tmp/tpcc_past.bmp /tmp/tpcc_fit.bmp
	./tpcc --run tests/bmpfit.tpth_s >/tmp/tpcc_bmpfit.out
	printf '0\n1\n' | cmp -s - /tmp/tpcc_bmpfit.out
	test ! -e /tmp/tpcc_past.bmp
	test -s /tmp/tpcc_fit.bmp
	rm -f /tmp/tpcc_past.bmp /tmp/tpcc_fit.bmp
	./tpcc --asm /tmp/tpcc_bmpfit.s tests/bmpfit.tpth_s
	gcc -o /tmp/tpcc_bmpfit /tmp/tpcc_bmpfit.s
	/tmp/tpcc_bmpfit >/tmp/tpcc_bmpfit.out
	printf '0\n1\n' | cmp -s - /tmp/tpcc_bmpfit.out
	test ! -e /tmp/tpcc_past.bmp
	test -s /tmp/tpcc_fit.bmp
	./tpcc --run tests/tern.tpth_s | grep -qx 'result 2'
	./tpcc --asm /tmp/tpcc_tern.s tests/tern.tpth_s
	gcc -o /tmp/tpcc_tern /tmp/tpcc_tern.s rt_rng.o
	set +e; /tmp/tpcc_tern; code=$$?; set -e; test $$code -eq 2
	./tpcc --run tests/pair.tpth_s | grep -qx 'result 4'
	./tpcc --asm /tmp/tpcc_pair.s tests/pair.tpth_s
	gcc -o /tmp/tpcc_pair /tmp/tpcc_pair.s
	set +e; /tmp/tpcc_pair; code=$$?; set -e; test $$code -eq 4
	./tpcc --run tests/here.tpth_s | grep -qx 'result 5'
	./tpcc --asm /tmp/tpcc_here.s tests/here.tpth_s
	gcc -o /tmp/tpcc_here /tmp/tpcc_here.s
	set +e; /tmp/tpcc_here; code=$$?; set -e; test $$code -eq 5
	./tpcc --run tests/inc.tpth_s | grep -qx 'result 4'
	./tpcc --asm /tmp/tpcc_inc.s tests/inc.tpth_s
	gcc -o /tmp/tpcc_inc /tmp/tpcc_inc.s
	set +e; /tmp/tpcc_inc; code=$$?; set -e; test $$code -eq 4
	if ./tpcc --run tests/inclib.tpth_s >/tmp/tpcc_inclib.err 2>&1; then echo 'include lib was accepted'; exit 1; fi
	grep -q 'include lib is rejected' /tmp/tpcc_inclib.err
	if ./tpcc --run tests/inchdr.tpth_s >/tmp/tpcc_inchdr.err 2>&1; then echo 'a header was accepted'; exit 1; fi
	grep -q 'a header is rejected' /tmp/tpcc_inchdr.err
	./tpcc --run tests/comp.tpth_s | grep -qx 'result 5'
	./tpcc --asm /tmp/tpcc_comp.s tests/comp.tpth_s
	gcc -o /tmp/tpcc_comp /tmp/tpcc_comp.s
	set +e; /tmp/tpcc_comp; code=$$?; set -e; test $$code -eq 5
	if ./tpcc --run tests/compevalbad.tpth_s >/tmp/tpcc_compeval.err 2>&1; then echo 'a runtime compeval was accepted'; exit 1; fi
	grep -q 'compeval wants constants' /tmp/tpcc_compeval.err
	if ./tpcc --asm /tmp/tpcc_compeval.s tests/compevalbad.tpth_s >/tmp/tpcc_compeval.err 2>&1; then echo 'asm accepted a runtime compeval'; exit 1; fi
	grep -q 'compeval wants constants' /tmp/tpcc_compeval.err
	./tpcc --run tests/defer.tpth_s | grep -qx 'result 5'
	./tpcc --asm /tmp/tpcc_defer.s tests/defer.tpth_s
	gcc -o /tmp/tpcc_defer /tmp/tpcc_defer.s
	set +e; /tmp/tpcc_defer; code=$$?; set -e; test $$code -eq 5
	./tpcc --run tests/onfail.tpth_s | grep -qx 'result 7'
	./tpcc --asm /tmp/tpcc_onfail.s tests/onfail.tpth_s
	gcc -o /tmp/tpcc_onfail /tmp/tpcc_onfail.s
	set +e; /tmp/tpcc_onfail; code=$$?; set -e; test $$code -eq 7
	./tpcc --run tests/faildef.tpth_s | grep -qx 'result 7'
	./tpcc --asm /tmp/tpcc_faildef.s tests/faildef.tpth_s
	gcc -o /tmp/tpcc_faildef /tmp/tpcc_faildef.s
	set +e; /tmp/tpcc_faildef; code=$$?; set -e; test $$code -eq 7
	./tpcc --run tests/failok.tpth_s | grep -qx 'result 5'
	./tpcc --asm /tmp/tpcc_failok.s tests/failok.tpth_s
	gcc -o /tmp/tpcc_failok /tmp/tpcc_failok.s
	set +e; /tmp/tpcc_failok; code=$$?; set -e; test $$code -eq 5
	./tpcc --run tests/gpuok.tpth_s | grep -qx 'result 4'
	./tpcc --asm /tmp/tpcc_gpuok.s tests/gpuok.tpth_s
	gcc -o /tmp/tpcc_gpuok /tmp/tpcc_gpuok.s
	set +e; /tmp/tpcc_gpuok; code=$$?; set -e; test $$code -eq 4
	./tpcc --run tests/page.tpth_s | grep -qx 'result 7'
	./tpcc --asm /tmp/tpcc_page.s tests/page.tpth_s
	gcc -o /tmp/tpcc_page /tmp/tpcc_page.s
	set +e; /tmp/tpcc_page; code=$$?; set -e; test $$code -eq 7
	./tpcc --run tests/vec.tpth_s | grep -qx 'result 99'
	./tpcc --asm /tmp/tpcc_vec.s tests/vec.tpth_s
	gcc -o /tmp/tpcc_vec /tmp/tpcc_vec.s
	set +e; /tmp/tpcc_vec; code=$$?; set -e; test $$code -eq 99
	grep -q vpaddd /tmp/tpcc_vec.s
	./tpcc --run tests/i64v.tpth_s | grep -qx 'result 55'
	./tpcc --asm /tmp/tpcc_i64v.s tests/i64v.tpth_s
	gcc -o /tmp/tpcc_i64v /tmp/tpcc_i64v.s
	set +e; /tmp/tpcc_i64v; code=$$?; set -e; test $$code -eq 55
	./tpcc --run tests/f64v.tpth_s | grep -qx 'result 55'
	./tpcc --asm /tmp/tpcc_f64v.s tests/f64v.tpth_s
	gcc -o /tmp/tpcc_f64v /tmp/tpcc_f64v.s
	set +e; /tmp/tpcc_f64v; code=$$?; set -e; test $$code -eq 55
	grep -q vaddpd /tmp/tpcc_f64v.s
	./tpcc --run tests/flow.tpth_s | grep -qx 'result 7'
	./tpcc --asm /tmp/tpcc_flow.s tests/flow.tpth_s
	gcc -o /tmp/tpcc_flow /tmp/tpcc_flow.s
	set +e; /tmp/tpcc_flow; code=$$?; set -e; test $$code -eq 7
	./tpcc --run tests/rng.tpth_s >/tmp/tpcc_rng.out
	printf '2\n1\n0\n0.021024228\n' | cmp -s - /tmp/tpcc_rng.out
	./tpcc --asm /tmp/tpcc_rng.s tests/rng.tpth_s
	gcc -o /tmp/tpcc_rng /tmp/tpcc_rng.s rt_rng.o
	set +e; /tmp/tpcc_rng >/tmp/tpcc_rng.out; code=$$?; set -e; test $$code -eq 3
	printf '2\n1\n0\n0.021024228\n' | cmp -s - /tmp/tpcc_rng.out
	./tpcc --run tests/lane.tpth_s >/tmp/tpcc_lane.out
	printf '10.000000000\n' | cmp -s - /tmp/tpcc_lane.out
	./tpcc --asm /tmp/tpcc_lane.s tests/lane.tpth_s
	gcc -pthread -o /tmp/tpcc_lane /tmp/tpcc_lane.s
	/tmp/tpcc_lane >/tmp/tpcc_lane.out
	printf '10.000000000\n' | cmp -s - /tmp/tpcc_lane.out
	if ./tpcc --run tests/lanebad.tpth_s >/tmp/tpcc_lanebad.err 2>&1; then echo '65 lanes were accepted'; exit 1; fi
	grep -q 'lane count is outside 1 .. 64' /tmp/tpcc_lanebad.err
	./tpcc --asm /tmp/tpcc_lanebad.s tests/lanebad.tpth_s
	gcc -pthread -o /tmp/tpcc_lanebad /tmp/tpcc_lanebad.s
	set +e; /tmp/tpcc_lanebad; code=$$?; set -e; test $$code -ne 0
	./tpcc --run tests/dot.tpth_s | grep -qx 'result 0'
	./tpcc --asm /tmp/tpcc_dot.s tests/dot.tpth_s
	gcc -o /tmp/tpcc_dot /tmp/tpcc_dot.s
	set +e; /tmp/tpcc_dot; code=$$?; set -e; test $$code -eq 0
	grep -q vpdpbusd /tmp/tpcc_dot.s
	if ./tpcc --run tests/ternbad.tpth_s >/tmp/tpcc_ternbad.err 2>&1; then echo 'ordered ternary compare was accepted'; exit 1; fi
	grep -q 'ordered compare of ternary' /tmp/tpcc_ternbad.err
	./tpcc --run tests/regf.tpth_s | grep -qx 'result 36'
	./tpcc --asm /tmp/tpcc_regf.s tests/regf.tpth_s
	gcc -o /tmp/tpcc_regf /tmp/tpcc_regf.s
	set +e; /tmp/tpcc_regf; code=$$?; set -e; test $$code -eq 36
	grep -q 'mulsd %xmm' /tmp/tpcc_regf.s
	./tpcc --run tests/vecok.tpth_s | grep -qx 'result 99'
	./tpcc --asm /tmp/tpcc_vecok.s tests/vecok.tpth_s 2>/tmp/tpcc_vecok.err
	if grep -q 'cannot vectorize this' /tmp/tpcc_vecok.err; then echo 'map was not widened'; exit 1; fi
	grep -q vpaddd /tmp/tpcc_vecok.s
	gcc -o /tmp/tpcc_vecok /tmp/tpcc_vecok.s
	set +e; /tmp/tpcc_vecok; code=$$?; set -e; test $$code -eq 99
	./tpcc --run tests/vecbad.tpth_s >/tmp/tpcc_vecbad.out 2>/tmp/tpcc_vecbad.err
	grep -qx 'result 4' /tmp/tpcc_vecbad.out
	grep -q 'cannot vectorize this' /tmp/tpcc_vecbad.err
	./tpcc --asm /tmp/tpcc_vecbad.s tests/vecbad.tpth_s 2>/tmp/tpcc_vecbad.err
	gcc -o /tmp/tpcc_vecbad /tmp/tpcc_vecbad.s
	set +e; /tmp/tpcc_vecbad; code=$$?; set -e; test $$code -eq 4
	./tpcc --run tests/rel.tpth_s | grep -qx 'result 0'
	./tpcc --asm /tmp/tpcc_rel.s tests/rel.tpth_s
	gcc -o /tmp/tpcc_rel /tmp/tpcc_rel.s rt_rel.o
	set +e; /tmp/tpcc_rel; code=$$?; set -e; test $$code -eq 0
	if ./tpcc --run tests/relseal.tpth_s >/tmp/tpcc_relseal.err 2>&1; then echo 'sealed rel was written'; exit 1; fi
	grep -q 'sealed rel' /tmp/tpcc_relseal.err
	./tpcc --asm /tmp/tpcc_relseal.s tests/relseal.tpth_s
	gcc -o /tmp/tpcc_relseal /tmp/tpcc_relseal.s rt_rel.o
	set +e; /tmp/tpcc_relseal; code=$$?; set -e; test $$code -ne 0
	if ./tpcc --run tests/reldir.tpth_s >/tmp/tpcc_reldir.err 2>&1; then echo 'bad direction was accepted'; exit 1; fi
	grep -q 'ref direction' /tmp/tpcc_reldir.err
	./tpcc --asm /tmp/tpcc_reldir.s tests/reldir.tpth_s
	gcc -o /tmp/tpcc_reldir /tmp/tpcc_reldir.s rt_rel.o
	set +e; /tmp/tpcc_reldir; code=$$?; set -e; test $$code -ne 0
	if ./tpcc --run tests/relopaque.tpth_s >/tmp/tpcc_relopaque.err 2>&1; then echo 'opaque rel was written'; exit 1; fi
	grep -q 'opaque rel' /tmp/tpcc_relopaque.err
	./tpcc --asm /tmp/tpcc_relopaque.s tests/relopaque.tpth_s
	gcc -o /tmp/tpcc_relopaque /tmp/tpcc_relopaque.s rt_rel.o
	set +e; /tmp/tpcc_relopaque; code=$$?; set -e; test $$code -ne 0
	if ./tpcc --run tests/relown.tpth_s >/tmp/tpcc_relown.err 2>&1; then echo 'foreign rel was written'; exit 1; fi
	grep -q 'rel owned by hot' /tmp/tpcc_relown.err
	rm -rf tests/relseg.tpth_s.tpth_fork.git
	./tpcc --run tests/relseg.tpth_s | grep -qx 'result 0'
	rm -rf tests/relseg.tpth_s.tpth_fork.git
	rm -f tests/relseg.tpth_d tests/relseg.tpth_f tests/relseg.tpth_fh
	rm -rf tests/relmerge.tpth_s.tpth_fork.git
	./tpcc --run tests/relmerge.tpth_s | grep -qx 'result 0'
	grep -q 'why: merge' tests/relmerge.tpth_d
	rm -rf tests/relmerge.tpth_s.tpth_fork.git
	rm -f tests/relmerge.tpth_d tests/relmerge.tpth_f tests/relmerge.tpth_fh
	if ./tpcc --asm /tmp/tpcc_mergehost.s tests/mergehost.tpth_s >/tmp/tpcc_mergehost.err 2>&1; then echo 'listing accepted merge'; exit 1; fi
	grep -q 'merge is a host record' /tmp/tpcc_mergehost.err
	rm -f /tmp/tpcc_mergehost.s
	rm -rf tests/selfread.tpth_s.tpth_fork.git
	rm -f tests/selfread.tpth_d tests/selfread.tpth_f tests/selfread.tpth_fh
	./tpcc --run tests/selfread.tpth_s | grep -qx 'result 0'
	grep -q 'why: halt' tests/selfread.tpth_d
	rm -rf tests/selfread.tpth_s.tpth_fork.git
	rm -f tests/selfread.tpth_d tests/selfread.tpth_f tests/selfread.tpth_fh
	./tpcc --run tests/selfidle.tpth_s | grep -qx 'result 0'
	rm -rf tests/selfswap.tpth_s.tpth_fork.git
	rm -f tests/selfswap.tpth_d tests/selfswap.tpth_f tests/selfswap.tpth_fh
	./tpcc --run tests/selfswap.tpth_s | grep -qx 'result 0'
	grep -q 'why: halt' tests/selfswap.tpth_d
	rm -rf tests/selfswap.tpth_s.tpth_fork.git
	rm -f tests/selfswap.tpth_d tests/selfswap.tpth_f tests/selfswap.tpth_fh
	if ./tpcc --run tests/selfbusy.tpth_s >/tmp/tpcc_selfbusy.err 2>&1; then echo 'halted a caller'; exit 1; fi
	grep -q 'halt of a running function' /tmp/tpcc_selfbusy.err
	if ./tpcc --run tests/selfsmall.tpth_s >/tmp/tpcc_selfsmall.err 2>&1; then echo 'short buffer accepted code'; exit 1; fi
	grep -q 'code does not fit' /tmp/tpcc_selfsmall.err
	if ./tpcc --asm /tmp/tpcc_selfhost.s tests/selfhost.tpth_s >/tmp/tpcc_selfhost.err 2>&1; then echo 'listing accepted self'; exit 1; fi
	grep -q 'self is a host record' /tmp/tpcc_selfhost.err
	rm -f /tmp/tpcc_selfhost.s
	./tpcc --run tests/indexread.tpth_s | grep -qx 'result 0'
	rm -f tests/indexread.tpth_f tests/indexread.tpth_fh tests/indexread.tpth_d
	if ./tpcc --run tests/indexsmall.tpth_s >/tmp/tpcc_indexsmall.err 2>&1; then echo 'short buffer accepted index'; exit 1; fi
	grep -q 'index does not fit' /tmp/tpcc_indexsmall.err
	rm -f tests/indexsmall.tpth_f tests/indexsmall.tpth_fh tests/indexsmall.tpth_d
	if ./tpcc --asm /tmp/tpcc_indexhost.s tests/indexhost.tpth_s >/tmp/tpcc_indexhost.err 2>&1; then echo 'listing accepted index'; exit 1; fi
	grep -q 'self is a host record' /tmp/tpcc_indexhost.err
	rm -f /tmp/tpcc_indexhost.s tests/indexhost.tpth_f tests/indexhost.tpth_fh tests/indexhost.tpth_d
	./tpcc --run tests/meta.tpth_s | grep -qx 'result 0'
	rm -f tests/meta.tpth_f tests/meta.tpth_fh tests/meta.tpth_d
	rm -rf tests/opt.tpth_s.tpth_fork.git
	rm -f tests/opt.tpth_d tests/opt.tpth_f tests/opt.tpth_fh
	./tpcc --run tests/opt.tpth_s | grep -qx 'result 0'
	grep -q 'why: halt' tests/opt.tpth_d
	grep -q '| 0 | fast |' stepstaken.md
	grep -q '| reject |' stepstaken.md
	grep -q '| install | fast |' stepstaken.md
	rm -f stepstaken.md
	rm -rf tests/opt.tpth_s.tpth_fork.git
	rm -f tests/opt.tpth_d tests/opt.tpth_f tests/opt.tpth_fh

clean:
	rm -f tpcc
