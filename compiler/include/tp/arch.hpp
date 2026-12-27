#pragma once

#include "tp/pointer.hpp"
#include "tp/target.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace tp {

/* Conversion-stage map. A missing cell means that target cannot print the op.
   The interpreter is not this table. It can run a row no backend has yet. */

constexpr uint32_t kOpImm = 1u << 0;
constexpr uint32_t kOpMov = 1u << 1;
constexpr uint32_t kOpAdd = 1u << 2;
constexpr uint32_t kOpSub = 1u << 3;
constexpr uint32_t kOpMul = 1u << 4;
constexpr uint32_t kOpDiv = 1u << 5;
constexpr uint32_t kOpRem = 1u << 6;
constexpr uint32_t kOpAnd = 1u << 7;
constexpr uint32_t kOpOr = 1u << 8;
constexpr uint32_t kOpXor = 1u << 9;
constexpr uint32_t kOpShl = 1u << 10;
constexpr uint32_t kOpShr = 1u << 11;
constexpr uint32_t kOpRet = 1u << 12;
constexpr uint32_t kOpEq = 1u << 13;
constexpr uint32_t kOpNe = 1u << 14;
constexpr uint32_t kOpLt = 1u << 15;
constexpr uint32_t kOpLe = 1u << 16;
constexpr uint32_t kOpGt = 1u << 17;
constexpr uint32_t kOpGe = 1u << 18;
constexpr uint32_t kOpNot = 1u << 19;
constexpr uint32_t kOpBr = 1u << 20;
constexpr uint32_t kOpNeg = 1u << 21;
constexpr uint32_t kOpCall = 1u << 22;
constexpr uint32_t kOpThreads = 1u << 23;
constexpr uint32_t kOpFreemem = 1u << 24;
constexpr uint32_t kOpBrRange = 1u << 25;
constexpr uint32_t kOpAddr = 1u << 26;
constexpr uint32_t kOpLoad = 1u << 27;
constexpr uint32_t kOpStore = 1u << 28;
constexpr uint32_t kOpBitNot = 1u << 29;

struct ArchRow {
  Target target;
  const char* atom;
  uint32_t ops;
};

constexpr uint32_t kIntArith = kOpImm | kOpMov | kOpAdd | kOpSub | kOpMul | kOpDiv | kOpRem | kOpAnd | kOpOr | kOpXor |
                               kOpShl | kOpShr | kOpRet;
constexpr uint32_t kBoolOps = kOpImm | kOpMov | kOpEq | kOpNe | kOpLt | kOpLe | kOpGt | kOpGe | kOpNot | kOpBr;
constexpr uint32_t kCpuInt = kIntArith | kOpNeg | kOpBrRange | kOpCall;
constexpr uint32_t kGpuInt = kIntArith | kOpNeg | kOpBrRange;

inline constexpr ArchRow kArch[] = {
    {Target::Amd64, "i32", kCpuInt | kOpThreads | kOpBitNot},
    {Target::Amd64, "i64", kCpuInt | kOpFreemem | kOpBitNot},
    {Target::Amd64, "bool", kBoolOps | kOpRet | kOpCall},
    {Target::Amd64, "f64", kOpImm | kOpMov | kOpAdd | kOpSub | kOpMul | kOpDiv | kOpNeg | kOpRet | kOpCall | kOpLoad | kOpStore},
    {Target::Amd64, "t1", kOpImm | kOpMov | kOpAdd | kOpSub | kOpNeg | kOpRet | kOpCall},
    {Target::Amd64, "t8", kOpImm | kOpMov | kOpAdd | kOpSub | kOpNeg | kOpRet | kOpCall},
    {Target::Amd64, "t16", kOpImm | kOpMov | kOpAdd | kOpSub | kOpNeg | kOpRet | kOpCall},
    {Target::Amd64, "t32", kOpImm | kOpMov | kOpAdd | kOpSub | kOpNeg | kOpRet | kOpCall},
    {Target::Amd64, "i32x8", kOpImm | kOpAdd | kOpSub | kOpMul | kOpMov},
    {Target::Amd64, "i64x4", kOpImm | kOpAdd | kOpSub | kOpMul | kOpMov},
    {Target::Amd64, "f64x4", kOpImm | kOpAdd | kOpSub | kOpMul | kOpMov},
    {Target::Amd64, "rng", kOpMov | kOpRet | kOpCall},
    {Target::Arm64, "i32", kCpuInt | kOpThreads},
    {Target::Arm64, "i64", kCpuInt | kOpFreemem},
    {Target::Arm64, "bool", kBoolOps},
    {Target::Spirv, "i32", kGpuInt},
    {Target::Spirv, "i64", kGpuInt},
    {Target::Spirv, "bool", kBoolOps},
    {Target::Cpp, "i32", kCpuInt | kOpThreads},
    {Target::Cpp, "i64", kCpuInt | kOpFreemem},
    {Target::Cpp, "bool", kBoolOps},
    {Target::Cpp, "ui32", kIntArith | kOpBrRange | kOpCall},
    {Target::Cpp, "ui64", kIntArith | kOpBrRange | kOpCall},
};

inline uint32_t arch_bit(Op op) {
  switch (op) {
    case Op::Imm:
      return kOpImm;
    case Op::Mov:
      return kOpMov;
    case Op::Add:
      return kOpAdd;
    case Op::Sub:
      return kOpSub;
    case Op::Mul:
      return kOpMul;
    case Op::Div:
      return kOpDiv;
    case Op::Rem:
      return kOpRem;
    case Op::And:
      return kOpAnd;
    case Op::Or:
      return kOpOr;
    case Op::Xor:
      return kOpXor;
    case Op::Shl:
      return kOpShl;
    case Op::Shr:
      return kOpShr;
    case Op::Ret:
      return kOpRet;
    case Op::Eq:
      return kOpEq;
    case Op::Ne:
      return kOpNe;
    case Op::Lt:
      return kOpLt;
    case Op::Le:
      return kOpLe;
    case Op::Gt:
      return kOpGt;
    case Op::Ge:
      return kOpGe;
    case Op::Not:
      return kOpNot;
    case Op::Neg:
      return kOpNeg;
    case Op::BitNot:
      return kOpBitNot;
    case Op::Br:
      return kOpBr;
    case Op::BrRange:
      return kOpBrRange;
    case Op::Call:
      return kOpCall;
    case Op::Threads:
      return kOpThreads;
    case Op::Freemem:
      return kOpFreemem;
    case Op::Addr:
      return kOpAddr;
    case Op::Load:
      return kOpLoad;
    case Op::Store:
      return kOpStore;
    case Op::Jmp:
    case Op::Label:
    case Op::Pow:
    case Op::FloorDiv:
    case Op::Print:
    case Op::Trap:
    case Op::StaticInit:
    case Op::Fork:
    case Op::Start:
    case Op::Lock:
    case Op::Unlock:
    case Op::Cast:
    case Op::State:
    case Op::SlotAdd:
    case Op::Clock:
    case Op::Watch:
    case Op::SaveBmp:
    case Op::LoadBytes:
    case Op::LoadBmp:
    case Op::Mutate:
    case Op::CoReset:
    case Op::Pause:
    case Op::RngNew:
    case Op::Rand:
    case Op::Randf:
    case Op::Dpbusd:
    case Op::Replace:
    case Op::Rel:
    case Op::Rollback:
    case Op::Annot:
    case Op::Self:
      return 0;
  }
  return 0;
}

inline const char* arch_op_name(Op op) {
  switch (op) {
    case Op::Imm:
      return "imm";
    case Op::Mov:
      return "mov";
    case Op::Add:
      return "add";
    case Op::Sub:
      return "sub";
    case Op::Mul:
      return "mul";
    case Op::Div:
      return "div";
    case Op::Rem:
      return "rem";
    case Op::And:
      return "and";
    case Op::Or:
      return "or";
    case Op::Xor:
      return "xor";
    case Op::Shl:
      return "shl";
    case Op::Shr:
      return "shr";
    case Op::Ret:
      return "ret";
    case Op::Eq:
      return "eq";
    case Op::Ne:
      return "ne";
    case Op::Lt:
      return "lt";
    case Op::Le:
      return "le";
    case Op::Gt:
      return "gt";
    case Op::Ge:
      return "ge";
    case Op::Not:
      return "not";
    case Op::Neg:
      return "neg";
    case Op::BitNot:
      return "bitnot";
    case Op::Jmp:
      return "jmp";
    case Op::Br:
      return "br";
    case Op::BrRange:
      return "brrange";
    case Op::Label:
      return "label";
    case Op::Call:
      return "call";
    case Op::Threads:
      return "threads";
    case Op::Freemem:
      return "freemem";
    case Op::Mutate:
      return "mutate";
    case Op::Addr:
      return "addr";
    case Op::Load:
      return "load";
    case Op::Store:
      return "store";
    case Op::Pow:
      return "pow";
    case Op::FloorDiv:
      return "floordiv";
    case Op::Print:
      return "print";
    case Op::Trap:
      return "trap";
    case Op::StaticInit:
      return "static";
    case Op::Fork:
      return "fork";
    case Op::Start:
      return "start";
    case Op::Lock:
      return "lock";
    case Op::Unlock:
      return "unlock";
    case Op::Cast:
      return "cast";
    case Op::State:
      return "state";
    case Op::SlotAdd:
      return "slotadd";
    case Op::Clock:
      return "clock";
    case Op::Watch:
      return "watch";
    case Op::SaveBmp:
      return "savebmp";
    case Op::LoadBytes:
      return "loadbytes";
    case Op::LoadBmp:
      return "loadbmp";
    case Op::Rel:
      return "rel";
    case Op::Rollback:
      return "rollback";
    case Op::Annot:
      return "annot";
    case Op::Self:
      return "self";
    default:
      return "op";
  }
  return "unset";
}

inline bool arch_supports(Target target, Op op, std::string_view atom) {
  if (op == Op::Jmp || op == Op::Label) return true;
  uint32_t bit = arch_bit(op);
  for (const ArchRow& row : kArch) {
    if (row.target == target && atom == row.atom) return (row.ops & bit) != 0;
  }
  return false;
}

inline bool cell_op_ok(Target target, Op op) {
  if (target == Target::Spirv) return false;
  switch (op) {
    case Op::Addr:
    case Op::Load:
    case Op::Store:
    case Op::Mov:
    case Op::Ret:
      return target == Target::Amd64 || target == Target::Arm64 || target == Target::Cpp;
    default:
      return false;
  }
}

inline bool amd64_host_op(Op op) {
  switch (op) {
    case Op::Cast:
    case Op::SlotAdd:
    case Op::Clock:
    case Op::Watch:
    case Op::Fork:
    case Op::Start:
    case Op::Lock:
    case Op::Unlock:
    case Op::Print:
    case Op::StaticInit:
    case Op::BitNot:
    case Op::SaveBmp:
    case Op::LoadBytes:
    case Op::LoadBmp:
    case Op::CoReset:
    case Op::Trap:
    case Op::RngNew:
    case Op::Rand:
    case Op::Randf:
    case Op::Dpbusd:
    case Op::Rel:
      return true;
    default:
      return false;
  }
}

inline void arch_require(Target target, const Insn& in) {
  if (in.op == Op::Jmp || in.op == Op::Label) return;
  if (in.op == Op::Rollback) {
    throw Fail(target_name(target), "rollback is a host record", in.line, 0);
  }
  if (in.op == Op::Annot) {
    const char* why = in.imm == 3 ? "merge is a host record" : in.imm == 4 ? "steps is a host record" : "annot is a host record";
    throw Fail(target_name(target), why, in.line, 0);
  }
  if (in.op == Op::Self) {
    throw Fail(target_name(target), "self is a host record", in.line, 0);
  }
  if (target == Target::Amd64 && amd64_host_op(in.op)) return;
  if (target == Target::Amd64 && in.op == Op::Rel) return;
  if (target == Target::Amd64) {
    bool rel_atom = (in.atom && in.atom->name == "rel") || (in.src && in.src->name == "rel");
    if (rel_atom && (in.op == Op::Mov || in.op == Op::Ret || in.op == Op::Eq || in.op == Op::Ne)) return;
  }
  if (in.op == Op::Rel) {
    throw Fail(target_name(target), "a rel is an amd64 host table", in.line, 0);
  }
  if (in.op == Op::Call && !in.atom) {
    if (target == Target::Spirv) {
      throw Fail("spirv", "a call has no SPIR-V calling convention yet", in.line, 0);
    }
    return;
  }
  const Atom* ptr = nullptr;
  if (in.op == Op::Addr) ptr = in.atom;
  else if (in.op == Op::Load || in.op == Op::Store) ptr = in.src;
  else if (in.atom && in.atom->family == Family::Pointer) ptr = in.atom;
  if (ptr && ptr->family == Family::Pointer) {
    const PtrKind* kind = pointer_kind(ptr->ptr_kind);
    bool ok = kind && std::string(kind->name) == "cell" && kind->program && cell_op_ok(target, in.op);
    if (ok) return;
    std::string why = "no ";
    why += target_name(target);
    why += " row for ";
    why += ptr->ptr_kind ? ptr->ptr_kind : "pointer";
    why += " ";
    why += arch_op_name(in.op);
    why += ". ";
    if (target == Target::Spirv) why += "A shader does not keep a host pointer.";
    else why += "The program loads and stores only cell.";
    throw Fail(target_name(target), why, in.line, 0);
  }
  /* A cell address is an i64 in the bytecode. The interpreter adds slot
     counts. amd64 subtracts bytes, because the frame grows down. */
  if (target == Target::Amd64 && (in.op == Op::Addr || in.op == Op::Load || in.op == Op::Store)) {
    const Atom* held = in.op == Op::Addr ? in.atom : in.src;
    if (held && held->family != Family::Pointer && std::string(held->name) == "i64") return;
  }
  /* Slot traffic for a width that has no arithmetic row. ui32 and ui64 stay
     rejected: a folded ui32 immediate is still "no amd64 row". i32 and i64
     already have rows. saveArrayAsbmp only reads the cells. */
  if (target == Target::Amd64 && in.atom &&
      (in.atom->family == Family::SignedInt || in.atom->family == Family::UnsignedInt) &&
      in.atom->bits >= 1 && in.atom->bits < 32 &&
      (in.op == Op::Imm || in.op == Op::Mov || in.op == Op::Ret)) {
    return;
  }
  if (target == Target::Amd64 && (in.op == Op::Pow || in.op == Op::FloorDiv) && in.atom &&
      (in.atom->name == "i32" || in.atom->name == "i64" || in.atom->name == "f64")) {
    return;
  }
  if (in.atom && arch_supports(target, in.op, in.atom->name)) return;
  std::string why = "no ";
  why += target_name(target);
  why += " row for ";
  why += in.atom ? in.atom->name : "missing atom";
  why += " ";
  why += arch_op_name(in.op);
  why += ". The bytecode still has that atom.";
  throw Fail(target_name(target), why, in.line, 0);
}

}  // namespace tp
