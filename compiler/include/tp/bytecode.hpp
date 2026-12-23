#pragma once

#include "tp/unit.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace tp {

/* Three-address. The type id is an index into TypeMap, not a comment. */
enum class Op : uint16_t {
  Imm, Mov, Add, Sub, Mul, Div, Rem, And, Or, Xor, Shl, Shr,
  Eq, Ne, Lt, Le, Gt, Ge, Not, Neg, Jmp, Br, BrRange, Label, Ret,
  Call, Threads, Freemem, Addr, Load, Store,
  Pow, FloorDiv, BitNot, Print, Trap, StaticInit, Fork, Start, Lock, Unlock, Cast, State,
  /* SlotAdd is an address plus a slot count. The interpreter adds cells.
     amd64 subtracts bytes (count * 8): the frame grows downward. */
  SlotAdd, Clock, Watch, SaveBmp, LoadBytes, LoadBmp, Mutate, CoReset, Pause,
  RngNew, Rand, Randf, Dpbusd, Replace, Rel, Rollback, Annot, Self
};

/* Slot flags. Tracked scalars can be absent. Ephemeral becomes empty after one read. */
constexpr uint8_t kFlagEphemeral = 1;
constexpr uint8_t kFlagStatic = 2;
constexpr uint8_t kFlagMutex = 4;
constexpr uint8_t kFlagTracked = 8;

struct Insn {
  Op op = Op::Imm;
  const Atom* atom = nullptr;
  const Atom* src = nullptr;
  uint32_t dst = 0;
  uint32_t lhs = 0;
  uint32_t rhs = 0;
  uint64_t imm = 0;
  uint64_t imm_lo = 0;
  uint64_t imm_hi = 0;
  std::vector<uint32_t> args;
  bool is_float = false;
  /* True when this opcode is one SPIR-V can print. Host facts, calls, and
     cell pointers are not. The tag is not a placement: a scalar function
     stays on the CPU even when every opcode is a GPU opcode. */
  bool gpu = false;
  int line = 1;
  /* Statement that lowered this instruction. 0 is not a statement. */
  int span = 0;
  /* Watch label, or the saveArrayAsbmp path. Empty for every other opcode. */
  std::string note;
};

struct BcFunc {
  FnShape shape;
  std::vector<Insn> code;
  uint32_t nslots = 0;
  std::vector<std::string> slot_name;
  /* Source counts. cost is not stored: it is unknown, not a cycle score. */
  int drop_n = 0;
  int reuse_n = 0;
  int inc_n = 0;
  int range_n = 0;
  int forward_n = 0;
  bool cell_ptr = false;
  /* Every opcode is a SPIR-V row. scalar_ctrl means a branch or a jump:
     that shape stays on the CPU. A straight line with no host op is still
     `short`: one scalar result is not a large uniform run. */
  bool gpu_ops = false;
  bool scalar_ctrl = false;
  /* 0 trap, 1 stand-in 0, 2 stand-in max. */
  int divzero = 0;
  int parallel = 0;
  bool require = false;
  /* 0 off, 1 may fold, 2 must fold. */
  int comptime = 0;
  /* Label id of the failure walk, or -1. */
  int onfail_lab = -1;
  bool gpu = false;
  /* Bit n is Mutator n. One mask for the function, one per slot. */
  uint16_t fn_mark = 0;
  std::vector<uint16_t> slot_mark;
  std::vector<uint8_t> flag;
  /* Stage 1.3. Empty means no strength reduction. */
  std::string jit_hint;
};

struct Program {
  std::vector<BcFunc> fns;
  std::vector<std::string> traps;
};

/* Filled while the interpreter runs. Not a rewrite, and not a snapshot. */
struct Active {
  std::vector<uint64_t> calls;
  std::vector<std::vector<std::string>> callers;
};

Program lower(const Unit& unit);
std::string dump_program(const Program& prog);

/* CPU oracle. It runs the bytecode. It does not select instructions.
   active may be null. When it is set, call counts and caller edges are recorded.
   printed is set when the program printed, so the driver does not also print `result`. */
int64_t interpret(Program& prog, const std::string& entry, Active* active = nullptr, std::string* jit_log = nullptr,
                  bool* printed = nullptr, const std::string& fork_src = "");
/* One call, fresh cells. Used to compare two bodies on the same inputs. */
int64_t call_value(Program& prog, uint32_t fn, const std::vector<uint64_t>& args);
std::string active_report(const Program& prog, const Active& active);

}  // namespace tp
