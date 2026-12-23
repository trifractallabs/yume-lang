#include "tp/arch.hpp"
#include "tp/arith.hpp"
#include "tp/eval.hpp"
#include "tp/vec.hpp"

#include <optional>
#include <vector>

namespace tp {
namespace {

bool folds(Op op) {
  switch (op) {
    case Op::Add:
    case Op::Sub:
    case Op::Mul:
    case Op::Div:
    case Op::Rem:
    case Op::And:
    case Op::Or:
    case Op::Xor:
    case Op::Shl:
    case Op::Shr:
    case Op::Eq:
    case Op::Ne:
    case Op::Lt:
    case Op::Le:
    case Op::Gt:
    case Op::Ge:
    case Op::Pow:
    case Op::FloorDiv:
      return true;
    default:
      return false;
  }
}

/* Pass 1. An opcode whose inputs are already immediates becomes an immediate.
   A label or a jump ends that knowledge. A branch does not, on the fall-through. */
void fold_const(Program& prog, BcFunc& fn, int& folded) {
  std::vector<std::optional<uint64_t>> known(fn.nslots);
  std::vector<Insn> next;
  next.reserve(fn.code.size());
  for (Insn in : fn.code) {
    switch (in.op) {
      case Op::Imm:
        known[in.dst] = in.imm;
        break;
      case Op::Mov:
        if ((in.lhs < fn.flag.size()) && (fn.flag[in.lhs] & (kFlagEphemeral | kFlagMutex))) {
          known[in.dst].reset();
          break;
        }
        if (known[in.lhs]) {
          in.op = Op::Imm;
          in.imm = *known[in.lhs];
          in.lhs = 0;
          in.rhs = 0;
          known[in.dst] = in.imm;
          ++folded;
        } else {
          known[in.dst].reset();
        }
        break;
      case Op::Not:
      case Op::Neg:
      case Op::BitNot:
        if (known[in.lhs]) {
          try {
            in.imm = apply(in.op, *in.atom, *known[in.lhs], 0, "eval");
          } catch (const Fail& err) {
            throw Fail("eval", err.what(), in.line, 0);
          }
          in.op = Op::Imm;
          in.lhs = 0;
          known[in.dst] = in.imm;
          ++folded;
        } else {
          known[in.dst].reset();
        }
        break;
      case Op::Label:
      case Op::Jmp:
        known.assign(fn.nslots, std::nullopt);
        break;
      case Op::Br:
      case Op::BrRange:
      case Op::Ret:
        break;
      case Op::Store:
        known.assign(fn.nslots, std::nullopt);
        break;
      case Op::Addr:
      case Op::Load:
        if (in.dst < fn.nslots) known[in.dst].reset();
        break;
      case Op::Call: {
        bool did = false;
        if (in.imm < prog.fns.size() && in.dst < fn.nslots) {
          const BcFunc& cal = prog.fns[in.imm];
          const Atom* out = cal.shape.outputs.empty() ? nullptr : cal.shape.outputs[0].atom;
          if (cal.comptime && out && out->family != Family::Float && in.args.size() == cal.shape.inputs.size()) {
            std::vector<uint64_t> args;
            bool all = true;
            for (uint32_t a : in.args) {
              if (a >= known.size() || !known[a]) {
                all = false;
                break;
              }
              args.push_back(*known[a]);
            }
            if (all) {
              int64_t v = call_value(prog, static_cast<uint32_t>(in.imm), args);
              in.op = Op::Imm;
              in.imm = static_cast<uint64_t>(v);
              in.lhs = 0;
              in.rhs = 0;
              in.args.clear();
              known[in.dst] = in.imm;
              ++folded;
              did = true;
            } else if (cal.comptime == 2) {
              throw Fail("eval", "compeval wants constants", in.line, 0);
            }
          }
        }
        if (!did) known.assign(fn.nslots, std::nullopt);
        break;
      }
      case Op::Start:
        known.assign(fn.nslots, std::nullopt);
        break;
      case Op::LoadBytes:
      case Op::LoadBmp:
      case Op::SaveBmp:
        known.assign(fn.nslots, std::nullopt);
        break;
      case Op::Threads:
      case Op::Freemem:
        if (in.dst < fn.nslots) known[in.dst].reset();
        break;
      default:
        if (in.atom && in.atom->family == Family::Ternary) {
          if (in.dst < fn.nslots) known[in.dst].reset();
          break;
        }
        if (in.atom && vec_name(in.atom->name)) {
          int n = vec_lanes(in.atom->name);
          for (int k = 0; k < n; ++k) {
            uint32_t s = in.dst + static_cast<uint32_t>(k);
            if (s < known.size()) known[s].reset();
          }
          break;
        }
        if (folds(in.op) && known[in.lhs] && known[in.rhs]) {
          const Atom* numeric = in.src ? in.src : in.atom;
          uint64_t value = 0;
          try {
            value = apply(in.op, *numeric, *known[in.lhs], *known[in.rhs], "eval");
          } catch (const Fail& err) {
            if (std::string(err.what()).find("division by zero") != std::string::npos) {
              if (fn.divzero) {
                value = div_stand_in(*numeric, fn.divzero);
              } else {
                if (in.dst < fn.nslots) known[in.dst].reset();
                break;
              }
            } else {
              throw Fail("eval", err.what(), in.line, 0);
            }
          }
          in.op = Op::Imm;
          in.imm = value;
          in.lhs = 0;
          in.rhs = 0;
          known[in.dst] = value;
          ++folded;
        } else if (in.dst < fn.nslots) {
          known[in.dst].reset();
        }
        break;
    }
    next.push_back(in);
  }
  fn.code = std::move(next);
}

bool has_control(const BcFunc& fn) {
  for (const Insn& in : fn.code) {
    if (in.op == Op::Jmp || in.op == Op::Br || in.op == Op::BrRange || in.op == Op::Label) return true;
  }
  return false;
}

/* Pass 2. Drop a write that no later instruction reads. Ret is a read.
   A branch joins two paths, and this walk is not a graph, so it does not run then. */
void drop_unread(BcFunc& fn, int& dropped) {
  if (has_control(fn)) return;
  for (const Insn& in : fn.code) {
    if (in.atom && vec_name(in.atom->name)) return;
  }
  std::vector<char> used(fn.nslots, 0);
  std::vector<char> keep(fn.code.size(), 0);
  for (size_t n = fn.code.size(); n > 0; --n) {
    const Insn& in = fn.code[n - 1];
    bool writes = in.dst < fn.nslots && in.op != Op::Store;
    bool side = in.op == Op::Ret || in.op == Op::Store || in.op == Op::Call || in.op == Op::Print || in.op == Op::Trap ||
                in.op == Op::StaticInit || in.op == Op::Fork || in.op == Op::Start || in.op == Op::Lock || in.op == Op::Unlock ||
                in.op == Op::Watch || in.op == Op::SaveBmp || in.op == Op::LoadBytes || in.op == Op::LoadBmp ||
                in.op == Op::Mutate || in.op == Op::Replace || in.op == Op::Rollback || in.op == Op::Annot || in.op == Op::Self || in.op == Op::CoReset || in.op == Op::RngNew || in.op == Op::Rand || in.op == Op::Randf ||
                in.op == Op::Dpbusd || in.op == Op::Rel;
    bool live = side || (writes && used[in.dst]);
    if (writes && in.op != Op::Ret) used[in.dst] = 0;
    if (!live) {
      ++dropped;
      continue;
    }
    keep[n - 1] = 1;
    switch (in.op) {
      case Op::Ret:
        used[in.dst] = 1;
        break;
      case Op::Mov:
        used[in.lhs] = 1;
        break;
      case Op::Add:
      case Op::Sub:
      case Op::Mul:
      case Op::Div:
      case Op::Rem:
      case Op::And:
      case Op::Or:
      case Op::Xor:
      case Op::Shl:
      case Op::Shr:
      case Op::Eq:
      case Op::Ne:
      case Op::Lt:
      case Op::Le:
      case Op::Gt:
      case Op::Ge:
        used[in.lhs] = 1;
        used[in.rhs] = 1;
        break;
      case Op::Not:
      case Op::Neg:
      case Op::BitNot:
      case Op::Br:
      case Op::BrRange:
      case Op::Load:
      case Op::Cast:
      case Op::State:
        used[in.lhs] = 1;
        break;
      case Op::Addr:
        /* The address is the first slot. Later slots of the same name are
           the rest of that array or object. A pointer read does not name them. */
        if (in.lhs < fn.nslots) used[in.lhs] = 1;
        if (in.lhs < fn.slot_name.size()) {
          const std::string& name = fn.slot_name[in.lhs];
          for (uint32_t s = in.lhs + 1; s < fn.nslots && s < fn.slot_name.size() && fn.slot_name[s] == name; ++s)
            used[s] = 1;
        }
        break;
      case Op::Pow:
      case Op::FloorDiv:
        used[in.lhs] = 1;
        used[in.rhs] = 1;
        break;
      case Op::Print:
      case Op::Lock:
      case Op::Unlock:
        if (in.lhs < fn.nslots) used[in.lhs] = 1;
        break;
      case Op::Fork:
        if (in.lhs < fn.nslots) used[in.lhs] = 1;
        for (uint32_t arg : in.args)
          if (arg < fn.nslots) used[arg] = 1;
        break;
      case Op::Store:
        used[in.lhs] = 1;
        used[in.rhs] = 1;
        break;
      case Op::Call:
        for (uint32_t arg : in.args) used[arg] = 1;
        break;
      case Op::SaveBmp:
      case Op::LoadBytes:
      case Op::LoadBmp:
        if (in.lhs < fn.nslots) used[in.lhs] = 1;
        for (uint32_t arg : in.args)
          if (arg < fn.nslots) used[arg] = 1;
        break;
      case Op::Imm:
      case Op::Jmp:
      case Op::Label:
      case Op::Threads:
      case Op::Freemem:
      case Op::Mutate:
      case Op::Replace:
      case Op::Trap:
      case Op::Annot:
        if (in.imm == 4) {
          if (in.lhs < fn.nslots) used[in.lhs] = 1;
          if (in.rhs < fn.nslots) used[in.rhs] = 1;
          for (uint32_t arg : in.args)
            if (arg < fn.nslots) used[arg] = 1;
        }
        break;
      case Op::StaticInit:
      case Op::Start:
      case Op::Clock:
        break;
      case Op::Rollback:
        if (in.imm == 1 && in.lhs < fn.nslots) used[in.lhs] = 1;
        break;
      case Op::Self:
        if (in.imm != 2 && in.lhs < fn.nslots) used[in.lhs] = 1;
        for (uint32_t arg : in.args)
          if (arg < fn.nslots) used[arg] = 1;
        break;
      default:
        if (in.lhs < fn.nslots) used[in.lhs] = 1;
        if (in.rhs < fn.nslots) used[in.rhs] = 1;
        for (uint32_t arg : in.args)
          if (arg < fn.nslots) used[arg] = 1;
        break;
    }
  }
  std::vector<Insn> next;
  for (size_t i = 0; i < fn.code.size(); ++i) {
    if (keep[i]) next.push_back(fn.code[i]);
  }
  fn.code = std::move(next);
}

void mark_device(BcFunc& fn) {
  fn.gpu_ops = true;
  fn.scalar_ctrl = false;
  for (Insn& in : fn.code) {
    if (in.op == Op::Jmp || in.op == Op::Br || in.op == Op::BrRange || in.op == Op::Label) fn.scalar_ctrl = true;
    bool ok = false;
    if (in.op == Op::Jmp || in.op == Op::Label) ok = true;
    else if (in.atom && in.atom->family != Family::Pointer) ok = arch_supports(Target::Spirv, in.op, in.atom->name);
    in.gpu = ok;
    if (!ok) fn.gpu_ops = false;
  }
}

bool marked_inlined(const BcFunc& fn) {
  for (Mutator m : fn.shape.mutators) {
    if (m == Mutator::Inlined) return true;
  }
  return false;
}

bool last_imm(const BcFunc& fn, size_t at, uint32_t slot, uint64_t& imm, size_t& def) {
  for (size_t i = at; i-- > 0;) {
    const Insn& in = fn.code[i];
    if (in.dst != slot || in.op == Op::Store) continue;
    if (in.op == Op::Imm && !in.is_float) {
      imm = in.imm;
      def = i;
      return true;
    }
    return false;
  }
  return false;
}

int uses_after(const BcFunc& fn, size_t def, uint32_t slot) {
  int n = 0;
  for (size_t i = def + 1; i < fn.code.size(); ++i) {
    const Insn& in = fn.code[i];
    if (in.lhs == slot || in.rhs == slot) ++n;
    for (uint32_t arg : in.args)
      if (arg == slot) ++n;
    if (in.dst == slot && in.op != Op::Store) break;
  }
  return n;
}

bool power_of_two(uint64_t v, int bits, int& k) {
  if (bits < 2 || v == 0 || (v & (v - 1)) != 0) return false;
  k = 0;
  uint64_t x = v;
  while (x > 1) {
    x >>= 1;
    ++k;
  }
  return k >= 1 && k < bits;
}

bool hint_has(const BcFunc& fn, const char* name) {
  return fn.jit_hint == name || fn.jit_hint == "all";
}

uint64_t all_ones(int bits) {
  if (bits >= 64) return ~uint64_t{0};
  return (uint64_t{1} << bits) - 1ull;
}

uint32_t add_slot(BcFunc& fn) {
  uint32_t id = fn.nslots++;
  if (fn.flag.size() < fn.nslots) fn.flag.resize(fn.nslots, 0);
  if (fn.slot_mark.size() < fn.nslots) fn.slot_mark.resize(fn.nslots, 0);
  if (fn.slot_name.size() < fn.nslots) fn.slot_name.resize(fn.nslots);
  return id;
}

bool last_def(const BcFunc& fn, size_t at, uint32_t slot, size_t& def) {
  for (size_t i = at; i-- > 0;) {
    const Insn& in = fn.code[i];
    if (in.dst != slot || in.op == Op::Store) continue;
    def = i;
    return true;
  }
  return false;
}

uint32_t origin_of(const BcFunc& fn, size_t at, uint32_t slot) {
  for (int guard = 0; guard < 8; ++guard) {
    size_t def = 0;
    if (!last_def(fn, at, slot, def) || fn.code[def].op != Op::Mov) return slot;
    slot = fn.code[def].lhs;
    at = def;
  }
  return slot;
}

/* c * i along a straight do that starts at 0 and steps by 1. The running sum
   starts at 0 and adds c on the latch. A branch in the body would add c on
   iterations that skipped the multiply, so those loops are left alone. */
void reduce_induction(BcFunc& fn, int& reduced) {
  if (!hint_has(fn, "induct")) return;
  struct Loop {
    size_t head = 0;
    size_t body = 0;
    size_t latch = 0;
    uint32_t idx = 0;
  };
  std::vector<Loop> loops;
  for (size_t i = 0; i + 2 < fn.code.size(); ++i) {
    if (fn.code[i].op != Op::Label || fn.code[i + 1].op != Op::Lt || fn.code[i + 2].op != Op::Br) continue;
    const Insn& cmp = fn.code[i + 1];
    if (!cmp.src || cmp.src->name != "i32") continue;
    uint32_t idx = cmp.lhs;
    size_t p = i + 3;
    bool straight = true;
    for (; p < fn.code.size() && fn.code[p].op != Op::Label; ++p) {
      Op op = fn.code[p].op;
      if (op == Op::Br || op == Op::Jmp || op == Op::BrRange || op == Op::Label) straight = false;
      if (fn.code[p].dst == idx && op != Op::Store) straight = false;
    }
    if (!straight || p + 4 >= fn.code.size()) continue;
    const Insn& one = fn.code[p + 1];
    const Insn& add = fn.code[p + 2];
    const Insn& mov = fn.code[p + 3];
    const Insn& jmp = fn.code[p + 4];
    if (one.op != Op::Imm || one.imm != 1 || add.op != Op::Add || add.lhs != idx || add.rhs != one.dst) continue;
    if (mov.op != Op::Mov || mov.dst != idx || mov.lhs != add.dst || jmp.op != Op::Jmp || jmp.imm != fn.code[i].imm) continue;
    bool init = false;
    for (size_t j = i; j-- > 0;) {
      if (fn.code[j].dst != idx || fn.code[j].op == Op::Store) continue;
      init = fn.code[j].op == Op::Imm && fn.code[j].imm == 0;
      break;
    }
    if (!init) continue;
    loops.push_back(Loop{i, i + 3, p + 2, idx});
  }
  for (size_t n = loops.size(); n-- > 0;) {
    Loop loop = loops[n];
    std::vector<size_t> muls;
    for (size_t i = loop.body; i < loop.latch && i < fn.code.size(); ++i) {
      if (fn.code[i].op == Op::Mul) muls.push_back(i);
    }
    int placed = 0;
    for (size_t nmul = muls.size(); nmul-- > 0;) {
      size_t mi = muls[nmul];
      const Insn mul = fn.code[mi];
      if (!mul.atom || mul.atom->name != "i32") continue;
      uint32_t left = origin_of(fn, mi, mul.lhs);
      uint32_t right = origin_of(fn, mi, mul.rhs);
      bool li = left == loop.idx;
      bool ri = right == loop.idx;
      if (li == ri) continue;
      uint32_t cslot = li ? mul.rhs : mul.lhs;
      uint64_t cv = 0;
      size_t cdef = 0;
      if (!last_imm(fn, mi, cslot, cv, cdef)) continue;
      bool dirty = false;
      for (size_t j = cdef + 1; j < loop.latch; ++j) {
        if (fn.code[j].dst == cslot && fn.code[j].op != Op::Store) dirty = true;
      }
      if (dirty) continue;
      uint32_t k = add_slot(fn);
      Insn zero;
      zero.op = Op::Imm;
      zero.atom = mul.atom;
      zero.dst = k;
      zero.imm = 0;
      zero.line = mul.line;
      zero.span = mul.span;
      Insn step;
      step.op = Op::Add;
      step.atom = mul.atom;
      step.dst = k;
      step.lhs = k;
      step.rhs = cslot;
      step.line = mul.line;
      step.span = mul.span;
      size_t at = mi + static_cast<size_t>(placed) + 1;
      fn.code.insert(fn.code.begin() + static_cast<std::ptrdiff_t>(loop.head), zero);
      size_t latch_at = loop.latch + static_cast<size_t>(2 * placed) + 1;
      fn.code.insert(fn.code.begin() + static_cast<std::ptrdiff_t>(latch_at), step);
      Insn& got = fn.code[at];
      got.op = Op::Mov;
      got.lhs = k;
      got.rhs = 0;
      ++placed;
      ++reduced;
    }
  }
}

/* Rung 1 and the exact local rows. A rewrite that changes an immediate
   requires that immediate to have no other use. Induction runs first so a
   loop multiply is not turned into a shift before the latch can see it. */
void strength_reduce(BcFunc& fn, int& reduced) {
  if (fn.jit_hint.empty()) return;
  reduce_induction(fn, reduced);
  for (size_t i = 0; i < fn.code.size(); ++i) {
    Insn& in = fn.code[i];
    if (!in.atom || (in.atom->name != "i32" && in.atom->name != "i64")) continue;
    uint64_t lv = 0;
    uint64_t rv = 0;
    size_t ldef = 0;
    size_t rdef = 0;
    bool lc = last_imm(fn, i, in.lhs, lv, ldef);
    bool rc = last_imm(fn, i, in.rhs, rv, rdef);
    uint64_t ones = all_ones(in.atom->bits);
    auto is_ones = [&](uint64_t v) { return (v & ones) == ones; };
    if (hint_has(fn, "ident")) {
      if ((in.op == Op::Add && ((lc && lv == 0) || (rc && rv == 0))) || (in.op == Op::Sub && rc && rv == 0) ||
          (in.op == Op::Mul && ((lc && lv == 1) || (rc && rv == 1))) || (in.op == Op::Div && rc && rv == 1)) {
        uint32_t src = (in.op == Op::Add && lc && lv == 0) || (in.op == Op::Mul && lc && lv == 1) ? in.rhs : in.lhs;
        in.op = Op::Mov;
        in.lhs = src;
        in.rhs = 0;
        ++reduced;
        continue;
      }
      if (in.op == Op::Mul && ((lc && lv == 0) || (rc && rv == 0))) {
        in.op = Op::Imm;
        in.imm = 0;
        in.lhs = 0;
        in.rhs = 0;
        ++reduced;
        continue;
      }
    }
    if (hint_has(fn, "bit")) {
      if ((in.op == Op::Or && ((lc && lv == 0) || (rc && rv == 0))) || (in.op == Op::Xor && ((lc && lv == 0) || (rc && rv == 0))) ||
          (in.op == Op::And && ((lc && is_ones(lv)) || (rc && is_ones(rv))))) {
        uint32_t src = (lc && (lv == 0 || is_ones(lv))) ? in.rhs : in.lhs;
        in.op = Op::Mov;
        in.lhs = src;
        in.rhs = 0;
        ++reduced;
        continue;
      }
      if (in.op == Op::And && ((lc && lv == 0) || (rc && rv == 0))) {
        in.op = Op::Imm;
        in.imm = 0;
        in.lhs = 0;
        in.rhs = 0;
        ++reduced;
        continue;
      }
      if (in.op == Op::Or && ((lc && is_ones(lv)) || (rc && is_ones(rv)))) {
        in.op = Op::Imm;
        in.imm = ones;
        in.lhs = 0;
        in.rhs = 0;
        ++reduced;
        continue;
      }
      if (in.op == Op::Xor && ((lc && is_ones(lv)) || (rc && is_ones(rv)))) {
        in.op = Op::BitNot;
        in.lhs = (lc && is_ones(lv)) ? in.rhs : in.lhs;
        in.rhs = 0;
        ++reduced;
        continue;
      }
    }
    if (hint_has(fn, "mul_pow2") && in.op == Op::Mul && (lc != rc)) {
      uint64_t c = lc ? lv : rv;
      size_t def = lc ? ldef : rdef;
      uint32_t other = lc ? in.rhs : in.lhs;
      int k = 0;
      if (power_of_two(c, in.atom->bits, k) && uses_after(fn, def, fn.code[def].dst) == 1) {
        fn.code[def].imm = static_cast<uint64_t>(k);
        in.op = Op::Shl;
        in.lhs = other;
        in.rhs = fn.code[def].dst;
        ++reduced;
        continue;
      }
    }
    if (hint_has(fn, "mul_small") && in.op == Op::Mul && (lc != rc)) {
      uint64_t c = lc ? lv : rv;
      size_t def = lc ? ldef : rdef;
      uint32_t other = lc ? in.rhs : in.lhs;
      int k = 0;
      Op which = Op::Add;
      if (c == 3) k = 1;
      else if (c == 5) k = 2;
      else if (c == 9) k = 3;
      else if (c == 15) {
        k = 4;
        which = Op::Sub;
      }
      if (k != 0 && uses_after(fn, def, fn.code[def].dst) == 1) {
        fn.code[def].imm = static_cast<uint64_t>(k);
        uint32_t temp = add_slot(fn);
        uint32_t count = fn.code[def].dst;
        int line = in.line;
        int span = in.span;
        const Atom* atom = in.atom;
        in.op = which;
        in.lhs = temp;
        in.rhs = other;
        Insn shl;
        shl.op = Op::Shl;
        shl.atom = atom;
        shl.dst = temp;
        shl.lhs = other;
        shl.rhs = count;
        shl.line = line;
        shl.span = span;
        fn.code.insert(fn.code.begin() + static_cast<std::ptrdiff_t>(i), shl);
        ++i;
        ++reduced;
        continue;
      }
    }
    if (hint_has(fn, "shift_fold") && (in.op == Op::Shl || in.op == Op::Shr) && rc) {
      size_t inner = 0;
      if (!last_def(fn, i, in.lhs, inner) || fn.code[inner].op != in.op) continue;
      uint64_t k1 = 0;
      size_t k1def = 0;
      if (!last_imm(fn, inner, fn.code[inner].rhs, k1, k1def)) continue;
      if (k1 >= static_cast<uint64_t>(in.atom->bits) || rv >= static_cast<uint64_t>(in.atom->bits)) continue;
      if (k1 + rv >= static_cast<uint64_t>(in.atom->bits)) continue;
      if (uses_after(fn, rdef, fn.code[rdef].dst) != 1) continue;
      fn.code[rdef].imm = k1 + rv;
      in.lhs = fn.code[inner].lhs;
      ++reduced;
    }
  }
}

}  // namespace

Evaluated evaluate(Program prog) {
  int folded = 0;
  int dropped = 0;
  int reduced = 0;
  for (BcFunc& fn : prog.fns) {
    fold_const(prog, fn, folded);
    strength_reduce(fn, reduced);
    drop_unread(fn, dropped);
    mark_device(fn);
  }
  Evaluated out;
  out.prog = std::move(prog);
  out.report = "stage eval\n";
  out.report += "Passes rewrite the bytecode. A backend runs after this, so it prints the folded value and not the arithmetic that produced it.\n";
  out.report += "pass const: folded " + std::to_string(folded) + "\n";
  out.report += "pass dce: dropped " + std::to_string(dropped) + "\n";
  out.report += "pass strength: reduced " + std::to_string(reduced) + "\n";
  for (const BcFunc& fn : out.prog.fns) {
    out.report += "static " + fn.shape.name + " drop=" + std::to_string(fn.drop_n) + " reuse=" + std::to_string(fn.reuse_n) +
                  " inc=" + std::to_string(fn.inc_n) + " range=" + std::to_string(fn.range_n) +
                  " forward=" + std::to_string(fn.forward_n) + " cost=unknown pointers cell=" +
                  (fn.cell_ptr ? "yes" : "-") + " ffi=- inlined=" + (marked_inlined(fn) ? "yes" : "-") +
                  " jit-fn=- jit-var=- neuron=- manager=-\n";
  }
  return out;
}

}  // namespace tp
