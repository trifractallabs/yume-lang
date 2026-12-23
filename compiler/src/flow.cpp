#include "tp/flow.hpp"

#include "tp/diag.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace tp {
namespace {

AnnotWhere g_where = AnnotWhere::Disk;
int g_gen = 0;

void spit_file(const std::string& path, const std::string& text) {
  std::ofstream out(path);
  if (!out) throw Fail("flow", "cannot write " + path, 0, 0);
  out << text;
  if (!out) throw Fail("flow", "cannot write " + path, 0, 0);
}

constexpr int32_t kBranch = 1;
constexpr int32_t kDepend = 2;
constexpr int32_t kUse = 3;
constexpr int32_t kCall = 4;

constexpr int32_t kBoolFalse = 1;
constexpr int32_t kBoolFall = 2;
constexpr int32_t kRangeOut = 3;
constexpr int32_t kRangeIn = 4;
constexpr int32_t kJump = 5;
constexpr int32_t kRet = 6;
constexpr int32_t kFall = 7;

constexpr int32_t kValue = 1;
constexpr int32_t kOrder = 2;
constexpr int32_t kBack = 3;

constexpr int32_t kRead = 1;
constexpr int32_t kWrite = 2;

constexpr int32_t kCallCall = 1;
constexpr int32_t kCallMethod = 2;
constexpr int32_t kCallStart = 3;
constexpr int32_t kCallRun = 4;
constexpr int32_t kCallLoop = 5;

constexpr int32_t kPure = 1;
constexpr int32_t kImpure = 2;
constexpr int32_t kMutable = 3;

constexpr int32_t kFaceFn = 1;
constexpr int32_t kFaceBlock = 2;
constexpr int32_t kFaceInsn = 3;
constexpr int32_t kFaceSlot = 4;

struct Face {
  int32_t id = 0;
  int32_t kind = 0;
  int32_t fn = 0;
  int32_t ref = 0;
};

struct Block {
  int32_t id = 0;
  int32_t local = 0;
  int32_t fn = 0;
  int32_t first = 0;
  int32_t last = 0;
  int32_t face = 0;
  int32_t first_eff = -1;
  int32_t last_eff = -1;
};

struct Edge {
  int32_t id = 0;
  int32_t fn = 0;
  int32_t family = 0;
  int32_t kind = 0;
  int32_t from = 0;
  int32_t to = 0;
  int32_t attr = 0;
};

struct BrA {
  int32_t edge = 0;
  int32_t cond = -1;
  int64_t lo = 0;
  int64_t hi = 0;
  int32_t back = 0;
  int32_t insn = 0;
  int32_t line = 0;
};

struct DepA {
  int32_t edge = 0;
  int32_t slot = -1;
  int32_t line = 0;
};

struct UseA {
  int32_t edge = 0;
  int32_t insn = 0;
  int32_t line = 0;
};

struct CallA {
  int32_t edge = 0;
  int32_t callee = 0;
  int32_t effect = 0;
  int32_t ann = 0;
  int32_t insn = 0;
  int32_t line = 0;
};

struct Reach {
  int32_t insn = -1;
  bool fwd = false;
  bool back = false;
  bool operator==(const Reach& o) const { return insn == o.insn && fwd == o.fwd && back == o.back; }
};

struct FnIx {
  int32_t face = 0;
  int32_t name = 0;
  std::vector<int32_t> slot_face;
  std::vector<int32_t> slot_name;
  std::vector<int32_t> insn_face;
  std::vector<Block> blocks;
  std::vector<int32_t> block_of;
  int32_t owner = -1;
  bool hidden = false;
};

struct Flow {
  std::vector<std::string> strs;
  std::vector<Face> faces;
  std::vector<FnIx> fns;
  std::vector<int32_t> effect;
  std::vector<Block> blocks;
  std::vector<Edge> edges;
  std::vector<BrA> branch;
  std::vector<DepA> depend;
  std::vector<UseA> use;
  std::vector<CallA> call;
};

int32_t intern(Flow& f, std::unordered_map<std::string, int32_t>& at, const std::string& s) {
  auto it = at.find(s);
  if (it != at.end()) return it->second;
  int32_t id = static_cast<int32_t>(f.strs.size());
  at.emplace(s, id);
  f.strs.push_back(s);
  return id;
}

int32_t add_face(Flow& f, int32_t kind, int32_t fn, int32_t ref) {
  Face face;
  face.id = static_cast<int32_t>(f.faces.size());
  face.kind = kind;
  face.fn = fn;
  face.ref = ref;
  f.faces.push_back(face);
  return face.id;
}

bool slot_is(uint32_t s, uint32_t n) { return s < n; }

void push_slot(std::vector<int32_t>& out, uint32_t s, uint32_t n) {
  if (slot_is(s, n)) out.push_back(static_cast<int32_t>(s));
}

void reads_of(const Insn& in, uint32_t n, std::vector<int32_t>& out) {
  switch (in.op) {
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
    case Op::Store:
    case Op::Watch:
    case Op::SlotAdd:
      push_slot(out, in.lhs, n);
      push_slot(out, in.rhs, n);
      break;
    case Op::Mov:
    case Op::Not:
    case Op::Neg:
    case Op::BitNot:
    case Op::Cast:
    case Op::Br:
    case Op::BrRange:
    case Op::Addr:
    case Op::Load:
    case Op::Lock:
    case Op::Unlock:
    case Op::Fork:
    case Op::Print:
    case Op::State:
      push_slot(out, in.lhs, n);
      break;
    case Op::Ret:
      if (in.dst != 0xffffffffu) push_slot(out, in.dst, n);
      break;
    case Op::Call:
      for (uint32_t arg : in.args) push_slot(out, arg, n);
      break;
    case Op::SaveBmp:
    case Op::LoadBytes:
    case Op::LoadBmp:
      push_slot(out, in.lhs, n);
      for (uint32_t arg : in.args) push_slot(out, arg, n);
      break;
    case Op::StaticInit:
      if (in.imm != 0) push_slot(out, in.dst, n);
      break;
    case Op::Imm:
    case Op::Jmp:
    case Op::Label:
    case Op::Threads:
    case Op::Freemem:
    case Op::Mutate:
    case Op::Replace:
    case Op::Trap:
    case Op::Start:
    case Op::Clock:
    case Op::CoReset:
      break;
    case Op::Rollback:
      if (in.imm == 1) push_slot(out, in.lhs, n);
      break;
    case Op::Annot:
      if (in.imm == 4) {
        push_slot(out, in.lhs, n);
        push_slot(out, in.rhs, n);
        for (uint32_t arg : in.args) push_slot(out, arg, n);
      }
      break;
    case Op::Self:
      if (in.imm != 2) {
        push_slot(out, in.lhs, n);
        for (uint32_t a : in.args) push_slot(out, a, n);
      }
      break;
    case Op::Pause:
      push_slot(out, in.lhs, n);
      break;
    case Op::Rand:
      push_slot(out, in.lhs, n);
      push_slot(out, in.rhs, n);
      for (uint32_t a : in.args) push_slot(out, a, n);
      break;
    case Op::Randf:
    case Op::RngNew:
      push_slot(out, in.lhs, n);
      break;
    case Op::Dpbusd:
      push_slot(out, in.lhs, n);
      push_slot(out, in.rhs, n);
      for (uint32_t a : in.args) push_slot(out, a, n);
      break;
    case Op::Rel:
      push_slot(out, in.lhs, n);
      push_slot(out, in.rhs, n);
      for (uint32_t a : in.args) push_slot(out, a, n);
      break;
  }
}

int32_t write_of(const Insn& in, uint32_t n) {
  auto dst = [&]() -> int32_t {
    if (in.dst == 0xffffffffu || !slot_is(in.dst, n)) return -1;
    return static_cast<int32_t>(in.dst);
  };
  switch (in.op) {
    case Op::Imm:
    case Op::Mov:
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
    case Op::Not:
    case Op::Neg:
    case Op::Pow:
    case Op::FloorDiv:
    case Op::BitNot:
    case Op::Call:
    case Op::Threads:
    case Op::Freemem:
    case Op::Mutate:
    case Op::Replace:
    case Op::Rollback:
    case Op::Annot:
    case Op::Self:
    case Op::Addr:
    case Op::Load:
    case Op::Start:
    case Op::Cast:
    case Op::State:
    case Op::SlotAdd:
    case Op::Clock:
    case Op::SaveBmp:
    case Op::LoadBytes:
    case Op::RngNew:
    case Op::Rand:
    case Op::Randf:
    case Op::Dpbusd:
    case Op::Rel:
      return dst();
    case Op::StaticInit:
      return in.imm == 0 ? dst() : -1;
    case Op::Jmp:
    case Op::Br:
    case Op::BrRange:
    case Op::Label:
    case Op::Ret:
    case Op::Store:
    case Op::Print:
    case Op::Trap:
    case Op::Fork:
    case Op::Lock:
    case Op::Unlock:
    case Op::Watch:
    case Op::LoadBmp:
    case Op::CoReset:
    case Op::Pause:
      return -1;
  }
  return -1;
}

bool host_effect(Op op) {
  switch (op) {
    case Op::Load:
    case Op::Watch:
    case Op::SaveBmp:
    case Op::LoadBmp:
    case Op::LoadBytes:
    case Op::Lock:
    case Op::Unlock:
    case Op::Threads:
    case Op::Freemem:
    case Op::Mutate:
    case Op::Replace:
    case Op::Rollback:
    case Op::Annot:
    case Op::Self:
    case Op::Rel:
    case Op::Trap:
    case Op::StaticInit:
    case Op::Clock:
    case Op::Fork:
    case Op::Start:
    case Op::CoReset:
      return true;
    default:
      return false;
  }
}

int32_t body_floor(const BcFunc& fn) {
  int32_t eff = kPure;
  for (const Insn& in : fn.code) {
    if (in.op == Op::Store) return kMutable;
    if (host_effect(in.op)) eff = kImpure;
  }
  return eff;
}

int32_t stronger(int32_t a, int32_t b) { return a > b ? a : b; }

bool is_method(const BcFunc& fn) { return !fn.shape.inputs.empty() && fn.shape.inputs[0].name == "HERE"; }

const char* effect_name(int32_t e) {
  if (e == kMutable) return "mutable";
  if (e == kImpure) return "impure";
  return "pure";
}

const char* branch_name(int32_t k) {
  switch (k) {
    case kBoolFalse:
      return "bool_false";
    case kBoolFall:
      return "bool_fall";
    case kRangeOut:
      return "range_out";
    case kRangeIn:
      return "range_in";
    case kJump:
      return "jump";
    case kRet:
      return "ret";
    case kFall:
      return "fall";
    default:
      return "?";
  }
}

const char* depend_name(int32_t k) {
  switch (k) {
    case kValue:
      return "value";
    case kOrder:
      return "order";
    case kBack:
      return "back";
    default:
      return "?";
  }
}

const char* call_name(int32_t k) {
  switch (k) {
    case kCallCall:
      return "call";
    case kCallMethod:
      return "method";
    case kCallStart:
      return "start";
    case kCallRun:
      return "run";
    case kCallLoop:
      return "loop";
    default:
      return "?";
  }
}

std::string stem_of(const std::string& path) {
  const std::string ext = ".tpth_s";
  if (path.size() >= ext.size() && path.compare(path.size() - ext.size(), ext.size(), ext) == 0) {
    return path.substr(0, path.size() - ext.size());
  }
  auto slash = path.rfind('/');
  auto dot = path.rfind('.');
  if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) return path.substr(0, dot);
  return path;
}

void absorb(std::vector<Reach>& into, Reach r) {
  for (Reach& have : into) {
    if (have.insn != r.insn) continue;
    have.fwd = have.fwd || r.fwd;
    have.back = have.back || r.back;
    return;
  }
  into.push_back(r);
}

void norm_reach(std::vector<Reach>& v) {
  std::sort(v.begin(), v.end(), [](const Reach& a, const Reach& b) { return a.insn < b.insn; });
}

bool same_slots(const std::vector<std::vector<Reach>>& a, const std::vector<std::vector<Reach>>& b) {
  if (a.size() != b.size()) return false;
  for (size_t s = 0; s < a.size(); ++s) {
    if (a[s].size() != b[s].size()) return false;
    for (size_t i = 0; i < a[s].size(); ++i) {
      if (!(a[s][i] == b[s][i])) return false;
    }
  }
  return true;
}

struct Link {
  int32_t to = 0;
  int32_t back = 0;
};

void outline_loops(const Program& prog, Flow& f);

Flow build(const Program& prog) {
  Flow f;
  std::unordered_map<std::string, int32_t> pool;
  const int32_t nfn = static_cast<int32_t>(prog.fns.size());
  f.effect.assign(static_cast<size_t>(nfn), kPure);
  std::vector<int32_t> floor(static_cast<size_t>(nfn), kPure);
  std::vector<std::vector<std::pair<int32_t, Op>>> calls(static_cast<size_t>(nfn));
  for (int32_t fi = 0; fi < nfn; ++fi) {
    floor[static_cast<size_t>(fi)] = body_floor(prog.fns[static_cast<size_t>(fi)]);
    f.effect[static_cast<size_t>(fi)] = floor[static_cast<size_t>(fi)];
    for (const Insn& in : prog.fns[static_cast<size_t>(fi)].code) {
      if (in.op != Op::Call && in.op != Op::Start && in.op != Op::Fork) continue;
      if (in.imm >= static_cast<uint64_t>(nfn)) continue;
      calls[static_cast<size_t>(fi)].push_back({static_cast<int32_t>(in.imm), in.op});
    }
  }
  bool raised = true;
  int guard = 0;
  while (raised) {
    raised = false;
    if (++guard > nfn * nfn + 2) throw Fail("flow", "effect did not settle", 0, 0);
    for (int32_t fi = 0; fi < nfn; ++fi) {
      int32_t eff = floor[static_cast<size_t>(fi)];
      for (const auto& site : calls[static_cast<size_t>(fi)]) {
        if (site.second == Op::Start || site.second == Op::Fork) {
          eff = stronger(eff, kImpure);
        } else {
          eff = stronger(eff, f.effect[static_cast<size_t>(site.first)]);
        }
      }
      if (eff != f.effect[static_cast<size_t>(fi)]) {
        f.effect[static_cast<size_t>(fi)] = eff;
        raised = true;
      }
    }
  }

  f.fns.resize(static_cast<size_t>(nfn));
  for (int32_t fi = 0; fi < nfn; ++fi) {
    const BcFunc& fn = prog.fns[static_cast<size_t>(fi)];
    FnIx& ix = f.fns[static_cast<size_t>(fi)];
    ix.name = intern(f, pool, fn.shape.name);
    ix.face = add_face(f, kFaceFn, fi, fi);
    const int32_t nins = static_cast<int32_t>(fn.code.size());
    ix.slot_face.assign(fn.nslots, -1);
    ix.slot_name.resize(fn.nslots);
    std::vector<char> touched(fn.nslots, 0);
    for (int32_t i = 0; i < nins; ++i) {
      std::vector<int32_t> rd;
      reads_of(fn.code[static_cast<size_t>(i)], fn.nslots, rd);
      for (int32_t s : rd) touched[static_cast<size_t>(s)] = 1;
      int32_t w = write_of(fn.code[static_cast<size_t>(i)], fn.nslots);
      if (w >= 0) touched[static_cast<size_t>(w)] = 1;
    }
    uint32_t nparam = static_cast<uint32_t>(fn.shape.inputs.size());
    if (nparam > fn.nslots) nparam = fn.nslots;
    for (uint32_t s = 0; s < nparam; ++s) touched[s] = 1;
    for (uint32_t s = 0; s < fn.nslots; ++s) {
      const std::string name = s < fn.slot_name.size() ? fn.slot_name[s] : "";
      ix.slot_name[s] = intern(f, pool, touched[s] ? name : "");
      if (touched[s]) ix.slot_face[s] = add_face(f, kFaceSlot, fi, static_cast<int32_t>(s));
    }
    ix.insn_face.resize(static_cast<size_t>(nins));
    for (int32_t i = 0; i < nins; ++i) ix.insn_face[static_cast<size_t>(i)] = add_face(f, kFaceInsn, fi, i);

    std::vector<char> leader(static_cast<size_t>(nins), 0);
    std::unordered_map<uint64_t, int32_t> label_at;
    if (nins > 0) leader[0] = 1;
    for (int32_t i = 0; i < nins; ++i) {
      const Insn& in = fn.code[static_cast<size_t>(i)];
      if (in.op == Op::Label) {
        leader[static_cast<size_t>(i)] = 1;
        label_at[in.imm] = i;
      }
      if (in.op == Op::Br || in.op == Op::BrRange || in.op == Op::Jmp || in.op == Op::Ret || in.op == Op::Trap) {
        if (i + 1 < nins) leader[static_cast<size_t>(i + 1)] = 1;
      }
    }
    for (const auto& lab : label_at) {
      if (lab.second >= 0 && lab.second < nins) leader[static_cast<size_t>(lab.second)] = 1;
    }
    ix.block_of.assign(static_cast<size_t>(nins), -1);
    for (int32_t i = 0; i < nins;) {
      Block b;
      b.id = static_cast<int32_t>(f.blocks.size());
      b.local = static_cast<int32_t>(ix.blocks.size());
      b.fn = fi;
      b.first = i;
      b.last = i;
      ++i;
      while (i < nins && !leader[static_cast<size_t>(i)]) {
        b.last = i;
        ++i;
      }
      b.face = add_face(f, kFaceBlock, fi, b.local);
      for (int32_t n = b.first; n <= b.last; ++n) ix.block_of[static_cast<size_t>(n)] = b.local;
      ix.blocks.push_back(b);
      f.blocks.push_back(b);
    }
  }

  auto edge_to = [&](Flow& flow, int32_t fn, int32_t family, int32_t kind, int32_t from, int32_t to) {
    Edge e;
    e.id = static_cast<int32_t>(flow.edges.size());
    e.fn = fn;
    e.family = family;
    e.kind = kind;
    e.from = from;
    e.to = to;
    flow.edges.push_back(e);
    return e.id;
  };

  std::vector<std::vector<std::vector<Link>>> succ_b(static_cast<size_t>(nfn));
  for (int32_t fi = 0; fi < nfn; ++fi) {
    succ_b[static_cast<size_t>(fi)].resize(f.fns[static_cast<size_t>(fi)].blocks.size());
  }

  int32_t ann = 0;
  for (int32_t fi = 0; fi < nfn; ++fi) {
    const BcFunc& fn = prog.fns[static_cast<size_t>(fi)];
    FnIx& ix = f.fns[static_cast<size_t>(fi)];
    const int32_t nins = static_cast<int32_t>(fn.code.size());
    std::unordered_map<uint64_t, int32_t> label_at;
    for (int32_t i = 0; i < nins; ++i) {
      if (fn.code[static_cast<size_t>(i)].op == Op::Label) label_at[fn.code[static_cast<size_t>(i)].imm] = i;
    }
    auto dest_block = [&](uint64_t imm) -> int32_t {
      auto it = label_at.find(imm);
      if (it == label_at.end()) return -1;
      int32_t at = it->second;
      if (at < 0 || at >= nins) return -1;
      return ix.block_of[static_cast<size_t>(at)];
    };
    for (int32_t i = 0; i < nins; ++i) {
      const Insn& in = fn.code[static_cast<size_t>(i)];
      const int32_t local = ix.block_of[static_cast<size_t>(i)];
      if (local < 0) continue;
      const Block& blk = ix.blocks[static_cast<size_t>(local)];
      if (i != blk.last) continue;
      auto link = [&](int32_t kind, int32_t to_local, int32_t cond, int64_t lo, int64_t hi) {
        if (to_local < 0 && kind != kRet) return;
        int32_t to_face = -1;
        int32_t back = 0;
        if (to_local >= 0) {
          const Block& dst = ix.blocks[static_cast<size_t>(to_local)];
          to_face = dst.face;
          back = dst.first <= i ? 1 : 0;
          succ_b[static_cast<size_t>(fi)][static_cast<size_t>(local)].push_back({to_local, back});
        }
        int32_t id = edge_to(f, fi, kBranch, kind, blk.face, to_face);
        f.edges.back().attr = static_cast<int32_t>(f.branch.size());
        BrA row;
        row.edge = id;
        row.cond = cond;
        row.lo = lo;
        row.hi = hi;
        row.back = back;
        row.insn = i;
        row.line = in.line;
        f.branch.push_back(row);
      };
      if (in.op == Op::Br) {
        int32_t cond = slot_is(in.lhs, fn.nslots) ? static_cast<int32_t>(in.lhs) : -1;
        int32_t taken = dest_block(in.imm);
        int32_t fall = (i + 1 < nins) ? ix.block_of[static_cast<size_t>(i + 1)] : -1;
        link(kBoolFalse, taken, cond, 0, 0);
        link(kBoolFall, fall, cond, 0, 0);
      } else if (in.op == Op::BrRange) {
        int32_t cond = slot_is(in.lhs, fn.nslots) ? static_cast<int32_t>(in.lhs) : -1;
        int32_t taken = dest_block(in.imm);
        int32_t fall = (i + 1 < nins) ? ix.block_of[static_cast<size_t>(i + 1)] : -1;
        link(kRangeOut, taken, cond, static_cast<int64_t>(in.imm_lo), static_cast<int64_t>(in.imm_hi));
        link(kRangeIn, fall, cond, static_cast<int64_t>(in.imm_lo), static_cast<int64_t>(in.imm_hi));
      } else if (in.op == Op::Jmp) {
        link(kJump, dest_block(in.imm), -1, 0, 0);
      } else if (in.op == Op::Ret) {
        link(kRet, -1, -1, 0, 0);
      } else if (in.op != Op::Trap && i + 1 < nins) {
        link(kFall, ix.block_of[static_cast<size_t>(i + 1)], -1, 0, 0);
      }
    }

    for (int32_t i = 0; i < nins; ++i) {
      const Insn& in = fn.code[static_cast<size_t>(i)];
      std::vector<int32_t> slots;
      reads_of(in, fn.nslots, slots);
      int32_t w = write_of(in, fn.nslots);
      auto use_row = [&](int32_t kind, int32_t from, int32_t to) {
        int32_t id = edge_to(f, fi, kUse, kind, from, to);
        f.edges.back().attr = static_cast<int32_t>(f.use.size());
        UseA row;
        row.edge = id;
        row.insn = i;
        row.line = in.line;
        f.use.push_back(row);
      };
      for (int32_t s : slots) {
        if (ix.slot_face[static_cast<size_t>(s)] < 0) continue;
        use_row(kRead, ix.slot_face[static_cast<size_t>(s)], ix.insn_face[static_cast<size_t>(i)]);
      }
      if (w >= 0 && ix.slot_face[static_cast<size_t>(w)] >= 0) {
        use_row(kWrite, ix.insn_face[static_cast<size_t>(i)], ix.slot_face[static_cast<size_t>(w)]);
      }

      int32_t callee = -1;
      int32_t ckind = 0;
      int32_t ceff = 0;
      if (in.op == Op::Call || in.op == Op::Start || in.op == Op::Fork) {
        if (in.imm < static_cast<uint64_t>(nfn)) {
          callee = static_cast<int32_t>(in.imm);
          if (in.op == Op::Start) {
            ckind = kCallStart;
            ceff = kImpure;
          } else if (in.op == Op::Fork) {
            ckind = kCallRun;
            ceff = kImpure;
          } else if (is_method(prog.fns[static_cast<size_t>(callee)])) {
            ckind = kCallMethod;
            ceff = f.effect[static_cast<size_t>(callee)];
          } else {
            ckind = kCallCall;
            ceff = f.effect[static_cast<size_t>(callee)];
          }
        }
      }
      if (callee >= 0) {
        int32_t id = edge_to(f, fi, kCall, ckind, ix.insn_face[static_cast<size_t>(i)], f.fns[static_cast<size_t>(callee)].face);
        f.edges.back().attr = static_cast<int32_t>(f.call.size());
        CallA row;
        row.edge = id;
        row.callee = callee;
        row.effect = ceff;
        row.ann = ann++;
        row.insn = i;
        row.line = in.line;
        f.call.push_back(row);
      }
    }
  }

  std::set<std::tuple<int32_t, int32_t, int32_t, int32_t>> seen_dep;
  auto depend_row = [&](int32_t fn, int32_t kind, int32_t from, int32_t to, int32_t slot, int32_t line) {
    if (from == to) return;
    auto key = std::make_tuple(kind, from, to, slot);
    if (!seen_dep.insert(key).second) return;
    int32_t id = edge_to(f, fn, kDepend, kind, from, to);
    f.edges.back().attr = static_cast<int32_t>(f.depend.size());
    DepA row;
    row.edge = id;
    row.slot = slot;
    row.line = line;
    f.depend.push_back(row);
  };

  for (int32_t fi = 0; fi < nfn; ++fi) {
    const BcFunc& fn = prog.fns[static_cast<size_t>(fi)];
    FnIx& ix = f.fns[static_cast<size_t>(fi)];
    const int32_t nb = static_cast<int32_t>(ix.blocks.size());
    const uint32_t ns = fn.nslots;
    const int32_t nins = static_cast<int32_t>(fn.code.size());
    struct Pred {
      int32_t src = 0;
      int32_t back = 0;
    };
    std::vector<std::vector<Pred>> pred(static_cast<size_t>(nb));
    for (int32_t b = 0; b < nb; ++b) {
      for (const Link& hop : succ_b[static_cast<size_t>(fi)][static_cast<size_t>(b)]) {
        if (hop.to >= 0 && hop.to < nb) pred[static_cast<size_t>(hop.to)].push_back({b, hop.back});
      }
    }
    std::vector<int32_t> slot_map(ns, -1);
    std::vector<int32_t> live;
    auto note_live = [&](int32_t s) {
      if (s < 0 || static_cast<uint32_t>(s) >= ns) return;
      if (slot_map[static_cast<size_t>(s)] >= 0) return;
      slot_map[static_cast<size_t>(s)] = static_cast<int32_t>(live.size());
      live.push_back(s);
    };
    for (int32_t i = 0; i < nins; ++i) {
      std::vector<int32_t> rd;
      reads_of(fn.code[static_cast<size_t>(i)], ns, rd);
      for (int32_t s : rd) note_live(s);
      note_live(write_of(fn.code[static_cast<size_t>(i)], ns));
    }
    const uint32_t nparam = static_cast<uint32_t>(fn.shape.inputs.size());
    uint32_t lim = nparam < ns ? nparam : ns;
    for (uint32_t s = 0; s < lim; ++s) note_live(static_cast<int32_t>(s));
    const uint32_t nl = static_cast<uint32_t>(live.size());
    std::vector<std::vector<std::vector<Reach>>> in(static_cast<size_t>(nb)), out(static_cast<size_t>(nb));
    for (int32_t b = 0; b < nb; ++b) {
      in[static_cast<size_t>(b)].resize(nl);
      out[static_cast<size_t>(b)].resize(nl);
    }
    auto compute_in = [&](int32_t b) {
      std::vector<std::vector<Reach>> got(nl);
      if (b == 0) {
        for (uint32_t s = 0; s < lim; ++s) {
          int32_t c = slot_map[s];
          if (c >= 0) absorb(got[static_cast<size_t>(c)], Reach{-1, true, false});
        }
      }
      for (const Pred& hop : pred[static_cast<size_t>(b)]) {
        for (uint32_t c = 0; c < nl; ++c) {
          for (const Reach& r : out[static_cast<size_t>(hop.src)][c]) {
            if (hop.back) absorb(got[c], Reach{r.insn, false, true});
            else absorb(got[c], Reach{r.insn, r.fwd, r.back});
          }
        }
      }
      for (auto& row : got) norm_reach(row);
      return got;
    };
    auto compute_out = [&](int32_t b, const std::vector<std::vector<Reach>>& got_in) {
      std::vector<int32_t> last(nl, -2);
      const Block& blk = ix.blocks[static_cast<size_t>(b)];
      for (int32_t i = blk.first; i <= blk.last; ++i) {
        int32_t w = write_of(fn.code[static_cast<size_t>(i)], ns);
        if (w < 0) continue;
        int32_t c = slot_map[static_cast<size_t>(w)];
        if (c >= 0) last[static_cast<size_t>(c)] = i;
      }
      auto got = got_in;
      for (uint32_t c = 0; c < nl; ++c) {
        if (last[c] < 0) continue;
        got[c].clear();
        got[c].push_back(Reach{last[c], true, false});
      }
      return got;
    };
    bool changed = true;
    int spins = 0;
    while (changed) {
      changed = false;
      if (++spins > nb * (nins + 2) * static_cast<int>(nl + 1) + 4) {
        throw Fail("flow", "dependence did not settle", 0, 0);
      }
      for (int32_t b = 0; b < nb; ++b) {
        auto nin = compute_in(b);
        auto nout = compute_out(b, nin);
        if (!same_slots(nin, in[static_cast<size_t>(b)]) || !same_slots(nout, out[static_cast<size_t>(b)])) {
          in[static_cast<size_t>(b)] = std::move(nin);
          out[static_cast<size_t>(b)] = std::move(nout);
          changed = true;
        }
      }
    }

    auto face_of_def = [&](int32_t insn) {
      if (insn < 0) return ix.face;
      return ix.insn_face[static_cast<size_t>(insn)];
    };
    for (int32_t b = 0; b < nb; ++b) {
      const Block& blk = ix.blocks[static_cast<size_t>(b)];
      std::vector<int32_t> local(nl, -2);
      std::vector<std::vector<int32_t>> pending(nl);
      for (int32_t i = blk.first; i <= blk.last; ++i) {
        const Insn& ins = fn.code[static_cast<size_t>(i)];
        std::vector<int32_t> slots;
        reads_of(ins, ns, slots);
        int32_t w = write_of(ins, ns);
        for (int32_t s : slots) {
          int32_t c = slot_map[static_cast<size_t>(s)];
          if (c < 0) continue;
          if (local[static_cast<size_t>(c)] >= -1 && local[static_cast<size_t>(c)] != -2) {
            depend_row(fi, kValue, face_of_def(local[static_cast<size_t>(c)]), ix.insn_face[static_cast<size_t>(i)], s, ins.line);
          } else {
            for (const Reach& r : in[static_cast<size_t>(b)][static_cast<size_t>(c)]) {
              if (r.fwd) depend_row(fi, kValue, face_of_def(r.insn), ix.insn_face[static_cast<size_t>(i)], s, ins.line);
              if (r.back) depend_row(fi, kBack, face_of_def(r.insn), ix.insn_face[static_cast<size_t>(i)], s, ins.line);
            }
          }
          if (s != w) pending[static_cast<size_t>(c)].push_back(i);
        }
        if (w >= 0) {
          int32_t c = slot_map[static_cast<size_t>(w)];
          if (c >= 0) {
            for (int32_t r : pending[static_cast<size_t>(c)]) {
              if (r != i) depend_row(fi, kOrder, ix.insn_face[static_cast<size_t>(r)], ix.insn_face[static_cast<size_t>(i)], w, ins.line);
            }
            pending[static_cast<size_t>(c)].clear();
            local[static_cast<size_t>(c)] = i;
          }
        }
        bool eff = false;
        if (ins.op == Op::Call && ins.imm < static_cast<uint64_t>(nfn)) {
          eff = f.effect[static_cast<size_t>(ins.imm)] != kPure;
        } else if (host_effect(ins.op) || ins.op == Op::Store) {
          eff = true;
        }
        if (eff) {
          Block& mut = ix.blocks[static_cast<size_t>(b)];
          if (mut.first_eff < 0) mut.first_eff = i;
          if (mut.last_eff >= 0) depend_row(fi, kOrder, ix.insn_face[static_cast<size_t>(mut.last_eff)], ix.insn_face[static_cast<size_t>(i)], -1, ins.line);
          mut.last_eff = i;
          f.blocks[static_cast<size_t>(mut.id)].first_eff = mut.first_eff;
          f.blocks[static_cast<size_t>(mut.id)].last_eff = mut.last_eff;
        }
      }
    }
    for (int32_t b = 0; b < nb; ++b) {
      const Block& blk = ix.blocks[static_cast<size_t>(b)];
      if (blk.last_eff < 0) continue;
      for (const Link& hop : succ_b[static_cast<size_t>(fi)][static_cast<size_t>(b)]) {
        if (hop.to < 0 || hop.to >= nb) continue;
        const Block& dst = ix.blocks[static_cast<size_t>(hop.to)];
        if (dst.first_eff < 0) continue;
        int32_t kind = hop.back ? kBack : kOrder;
        int32_t line = fn.code[static_cast<size_t>(dst.first_eff)].line;
        depend_row(fi, kind, ix.insn_face[static_cast<size_t>(blk.last_eff)], ix.insn_face[static_cast<size_t>(dst.first_eff)], -1, line);
      }
    }
  }
  outline_loops(prog, f);
  return f;
}

int32_t edge_insn(const Flow& f, const Edge& e) {
  auto insn_of = [&](int32_t face) -> int32_t {
    if (face < 0 || face >= static_cast<int32_t>(f.faces.size())) return -1;
    if (f.faces[static_cast<size_t>(face)].kind != kFaceInsn) return -1;
    return f.faces[static_cast<size_t>(face)].ref;
  };
  if (e.family == kBranch) return f.branch[static_cast<size_t>(e.attr)].insn;
  if (e.family == kUse) return f.use[static_cast<size_t>(e.attr)].insn;
  if (e.family == kCall) return f.call[static_cast<size_t>(e.attr)].insn;
  if (e.family == kDepend) {
    int32_t to = insn_of(e.to);
    if (to >= 0) return to;
    return insn_of(e.from);
  }
  return -1;
}

int32_t span_effect(const Program& prog, const Flow& f, int32_t owner, int32_t begin, int32_t end) {
  int32_t eff = kPure;
  const BcFunc& fn = prog.fns[static_cast<size_t>(owner)];
  for (int32_t i = begin; i <= end && i < static_cast<int32_t>(fn.code.size()); ++i) {
    const Insn& in = fn.code[static_cast<size_t>(i)];
    if (in.op == Op::Store) return kMutable;
    if (host_effect(in.op)) eff = kImpure;
    if (in.op != Op::Call && in.op != Op::Start && in.op != Op::Fork) continue;
    if (in.imm >= static_cast<uint64_t>(f.effect.size())) continue;
    if (in.op == Op::Call) eff = stronger(eff, f.effect[static_cast<size_t>(in.imm)]);
    else eff = stronger(eff, kImpure);
  }
  return eff;
}

void outline_loops(const Program& prog, Flow& f) {
  const int32_t nsource = static_cast<int32_t>(f.fns.size());
  struct Span {
    int32_t owner = 0;
    int32_t begin = 0;
    int32_t end = 0;
    int32_t header = 0;
    int32_t parent = -1;
    int32_t hid = -1;
  };
  std::vector<Span> spans;
  for (int32_t fi = 0; fi < nsource; ++fi) {
    const FnIx& ix = f.fns[static_cast<size_t>(fi)];
    std::unordered_map<int32_t, int32_t> end_at;
    std::unordered_map<int32_t, int32_t> head_at;
    for (const BrA& row : f.branch) {
      if (!row.back) continue;
      const Edge& e = f.edges[static_cast<size_t>(row.edge)];
      if (e.fn != fi || e.to < 0) continue;
      const Block* header = nullptr;
      for (const Block& b : ix.blocks) {
        if (b.face == e.to) header = &b;
      }
      if (!header) continue;
      int32_t& end = end_at[header->first];
      if (row.insn > end) end = row.insn;
      head_at[header->first] = header->first;
    }
    for (const auto& it : end_at) {
      if (it.second < it.first) continue;
      Span span;
      span.owner = fi;
      span.begin = it.first;
      span.end = it.second;
      span.header = head_at[it.first];
      spans.push_back(span);
    }
  }
  for (int32_t i = 0; i < static_cast<int32_t>(spans.size()); ++i) {
    int32_t best = -1;
    int32_t best_len = 0x7fffffff;
    for (int32_t j = 0; j < static_cast<int32_t>(spans.size()); ++j) {
      if (i == j || spans[static_cast<size_t>(j)].owner != spans[static_cast<size_t>(i)].owner) continue;
      int32_t len = spans[static_cast<size_t>(j)].end - spans[static_cast<size_t>(j)].begin;
      int32_t mine = spans[static_cast<size_t>(i)].end - spans[static_cast<size_t>(i)].begin;
      if (len <= mine) continue;
      if (spans[static_cast<size_t>(j)].begin <= spans[static_cast<size_t>(i)].begin &&
          spans[static_cast<size_t>(i)].end <= spans[static_cast<size_t>(j)].end && len < best_len) {
        best = j;
        best_len = len;
      }
    }
    spans[static_cast<size_t>(i)].parent = best;
  }
  int32_t hidden_name = -1;
  for (int32_t i = 0; i < static_cast<int32_t>(f.strs.size()); ++i) {
    if (f.strs[static_cast<size_t>(i)] == "hidden") hidden_name = i;
  }
  if (hidden_name < 0) {
    hidden_name = static_cast<int32_t>(f.strs.size());
    f.strs.push_back("hidden");
  }
  std::vector<int32_t> order(spans.size());
  for (int32_t i = 0; i < static_cast<int32_t>(spans.size()); ++i) order[static_cast<size_t>(i)] = i;
  std::sort(order.begin(), order.end(), [&](int32_t a, int32_t b) {
    return (spans[static_cast<size_t>(a)].end - spans[static_cast<size_t>(a)].begin) <
           (spans[static_cast<size_t>(b)].end - spans[static_cast<size_t>(b)].begin);
  });
  for (int32_t id : order) {
    Span& span = spans[static_cast<size_t>(id)];
    FnIx hid;
    hid.hidden = true;
    hid.owner = span.owner;
    hid.name = hidden_name;
    int32_t hi = static_cast<int32_t>(f.fns.size());
    hid.face = add_face(f, kFaceFn, hi, 0);
    f.fns.push_back(std::move(hid));
    f.effect.push_back(span_effect(prog, f, span.owner, span.begin, span.end));
    span.hid = hi;
  }
  for (int32_t id : order) {
    const Span& span = spans[static_cast<size_t>(id)];
    if (span.parent < 0) continue;
    int32_t parent = spans[static_cast<size_t>(span.parent)].hid;
    f.effect[static_cast<size_t>(parent)] = stronger(f.effect[static_cast<size_t>(parent)], f.effect[static_cast<size_t>(span.hid)]);
  }
  auto home = [&](int32_t owner, int32_t insn) -> int32_t {
    int32_t best = owner;
    int32_t best_len = 0x7fffffff;
    for (const Span& span : spans) {
      if (span.owner != owner || insn < span.begin || insn > span.end) continue;
      int32_t len = span.end - span.begin;
      if (len < best_len) {
        best = span.hid;
        best_len = len;
      }
    }
    return best;
  };
  for (Edge& e : f.edges) {
    if (e.fn < 0 || e.fn >= nsource) continue;
    if (e.family == kCall && e.kind == kCallLoop) continue;
    int32_t at = edge_insn(f, e);
    if (at < 0) continue;
    e.fn = home(e.fn, at);
  }
  for (int32_t fi = 0; fi < nsource; ++fi) {
    FnIx& ix = f.fns[static_cast<size_t>(fi)];
    std::vector<Block> keep;
    for (Block b : ix.blocks) {
      int32_t dest = home(fi, b.first);
      if (dest == fi) {
        keep.push_back(b);
        continue;
      }
      b.fn = dest;
      f.blocks[static_cast<size_t>(b.id)].fn = dest;
      f.fns[static_cast<size_t>(dest)].blocks.push_back(b);
    }
    ix.blocks.swap(keep);
  }
  for (const Span& span : spans) {
    int32_t parent = span.parent < 0 ? span.owner : spans[static_cast<size_t>(span.parent)].hid;
    const FnIx& owner = f.fns[static_cast<size_t>(span.owner)];
    Edge e;
    e.id = static_cast<int32_t>(f.edges.size());
    e.fn = parent;
    e.family = kCall;
    e.kind = kCallLoop;
    e.from = owner.insn_face[static_cast<size_t>(span.header)];
    e.to = f.fns[static_cast<size_t>(span.hid)].face;
    f.edges.push_back(e);
    CallA row;
    row.edge = e.id;
    row.callee = span.hid;
    row.effect = f.effect[static_cast<size_t>(span.hid)];
    row.ann = static_cast<int32_t>(f.call.size());
    row.insn = span.header;
    row.line = prog.fns[static_cast<size_t>(span.owner)].code[static_cast<size_t>(span.header)].line;
    f.edges.back().attr = static_cast<int32_t>(f.call.size());
    f.call.push_back(row);
  }
}

std::string slot_word(const Program& prog, const Flow& f, int32_t fn, int32_t slot) {
  if (slot < 0) return "none";
  int32_t src = fn;
  if (fn >= 0 && fn < static_cast<int32_t>(f.fns.size()) && f.fns[static_cast<size_t>(fn)].hidden) {
    src = f.fns[static_cast<size_t>(fn)].owner;
  }
  const FnIx& ix = f.fns[static_cast<size_t>(src)];
  std::string out = "s" + std::to_string(slot);
  if (slot < static_cast<int32_t>(ix.slot_name.size())) {
    const std::string& name = f.strs[static_cast<size_t>(ix.slot_name[static_cast<size_t>(slot)])];
    if (!name.empty()) {
      out += " ";
      out += name;
    }
  }
  (void)prog;
  return out;
}

std::string face_word(const Program& prog, const Flow& f, int32_t id) {
  if (id < 0) return "none";
  const Face& face = f.faces[static_cast<size_t>(id)];
  if (face.kind == kFaceFn) {
    if (face.fn >= 0 && face.fn < static_cast<int32_t>(f.fns.size()) && f.fns[static_cast<size_t>(face.fn)].hidden) return "fn hidden";
    if (face.fn >= 0 && face.fn < static_cast<int32_t>(prog.fns.size())) return "fn " + prog.fns[static_cast<size_t>(face.fn)].shape.name;
    return "fn ?";
  }
  if (face.kind == kFaceBlock) return "block " + std::to_string(face.ref);
  if (face.kind == kFaceInsn) return "insn " + std::to_string(face.ref);
  if (face.kind == kFaceSlot) return slot_word(prog, f, face.fn, face.ref);
  return "?";
}

int32_t span_of(const Program& prog, const Flow& f, int32_t fn, int32_t insn) {
  if (fn < 0 || fn >= static_cast<int32_t>(f.fns.size())) return 0;
  int32_t src = f.fns[static_cast<size_t>(fn)].hidden ? f.fns[static_cast<size_t>(fn)].owner : fn;
  if (src < 0 || src >= static_cast<int32_t>(prog.fns.size())) return 0;
  const std::vector<Insn>& code = prog.fns[static_cast<size_t>(src)].code;
  if (insn < 0 || insn >= static_cast<int32_t>(code.size())) return 0;
  return code[static_cast<size_t>(insn)].span;
}

std::string dump_h(const Program& prog, const Flow& f, int32_t only) {
  std::ostringstream o;
  o << "tpth_fh 1\n";
  o << "family.kind is two fields. The dot is not one name.\n";
  std::vector<std::vector<int32_t>> callers(f.fns.size());
  for (const CallA& row : f.call) {
    if (row.callee < 0 || row.callee >= static_cast<int32_t>(f.fns.size())) continue;
    const Edge& e = f.edges[static_cast<size_t>(row.edge)];
    callers[static_cast<size_t>(row.callee)].push_back(e.fn);
  }
  auto who = [&](int32_t c) -> std::string {
    if (c >= 0 && c < static_cast<int32_t>(f.fns.size()) && f.fns[static_cast<size_t>(c)].hidden) return "hidden";
    if (c >= 0 && c < static_cast<int32_t>(prog.fns.size())) return prog.fns[static_cast<size_t>(c)].shape.name;
    return "?";
  };
  bool in_loops = false;
  for (int32_t fi = 0; fi < static_cast<int32_t>(f.fns.size()); ++fi) {
    const FnIx& ix = f.fns[static_cast<size_t>(fi)];
    if (only >= 0) {
      if (ix.hidden) {
        if (ix.owner != only) continue;
      } else if (fi != only) {
        continue;
      }
    }
    if (ix.hidden && !in_loops) {
      o << "<<<start_loop_annot>>>\n";
      in_loops = true;
    }
    if (ix.hidden) {
      o << "fn " << fi << " hidden owner fn " << ix.owner << " " << who(ix.owner) << " effect "
        << effect_name(f.effect[static_cast<size_t>(fi)]) << "\n";
    } else {
      o << "fn " << fi << " " << prog.fns[static_cast<size_t>(fi)].shape.name << " effect "
        << effect_name(f.effect[static_cast<size_t>(fi)]);
      if (!prog.fns[static_cast<size_t>(fi)].jit_hint.empty()) o << " jit_hint " << prog.fns[static_cast<size_t>(fi)].jit_hint;
      o << "\n";
    }
    std::vector<int32_t> from = callers[static_cast<size_t>(fi)];
    std::sort(from.begin(), from.end());
    from.erase(std::unique(from.begin(), from.end()), from.end());
    for (int32_t c : from) o << "called-by fn " << c << " " << who(c) << "\n";
    for (const Block& b : ix.blocks) {
      o << "block " << b.local << " insn " << b.first << ".." << b.last << "\n";
    }
    for (const Edge& e : f.edges) {
      if (e.fn != fi) continue;
      if (e.family == kBranch) {
        const BrA& row = f.branch[static_cast<size_t>(e.attr)];
        o << "branch." << branch_name(e.kind) << " " << face_word(prog, f, e.from) << " -> " << face_word(prog, f, e.to);
        if (row.cond >= 0) o << " cond " << slot_word(prog, f, fi, row.cond);
        if (e.kind == kRangeOut || e.kind == kRangeIn) o << " lo " << row.lo << " hi " << row.hi;
        o << " insn " << row.insn << " line " << row.line << " back " << row.back << " span "
          << span_of(prog, f, fi, row.insn) << "\n";
      } else if (e.family == kUse) {
        const UseA& row = f.use[static_cast<size_t>(e.attr)];
        o << "use." << (e.kind == kWrite ? "write" : "read") << " " << face_word(prog, f, e.from) << " -> "
          << face_word(prog, f, e.to) << " insn " << row.insn << " line " << row.line << " span "
          << span_of(prog, f, fi, row.insn) << "\n";
      } else if (e.family == kDepend) {
        const DepA& row = f.depend[static_cast<size_t>(e.attr)];
        int32_t at = -1;
        if (e.to >= 0 && e.to < static_cast<int32_t>(f.faces.size()) && f.faces[static_cast<size_t>(e.to)].kind == kFaceInsn) {
          at = f.faces[static_cast<size_t>(e.to)].ref;
        }
        o << "depend." << depend_name(e.kind) << " " << face_word(prog, f, e.from) << " -> " << face_word(prog, f, e.to)
          << " slot " << slot_word(prog, f, fi, row.slot) << " line " << row.line << " span " << span_of(prog, f, fi, at)
          << "\n";
      } else if (e.family == kCall) {
        const CallA& row = f.call[static_cast<size_t>(e.attr)];
        o << "call." << call_name(e.kind) << " " << face_word(prog, f, e.from) << " -> " << face_word(prog, f, e.to)
          << " effect " << effect_name(row.effect) << " ann " << row.ann << " insn " << row.insn << " line " << row.line
          << " span " << span_of(prog, f, fi, row.insn) << "\n";
      }
    }
  }
  if (in_loops) o << "<<<end_loop_annot>>>\n";
  else o << "<<<start_loop_annot>>>\n<<<end_loop_annot>>>\n";
  return o.str();
}

std::string dump_f(const Program& prog, const Flow& f) {
  (void)prog;
  std::ostringstream o;
  o << "TPTHF 1\n";
  o << "family 1 branch\n";
  o << "family 2 depend\n";
  o << "family 3 use\n";
  o << "family 4 call\n";
  o << "kind 1 1 bool_false\n";
  o << "kind 1 2 bool_fall\n";
  o << "kind 1 3 range_out\n";
  o << "kind 1 4 range_in\n";
  o << "kind 1 5 jump\n";
  o << "kind 1 6 ret\n";
  o << "kind 1 7 fall\n";
  o << "kind 2 1 value\n";
  o << "kind 2 2 order\n";
  o << "kind 2 3 back\n";
  o << "kind 3 1 read\n";
  o << "kind 3 2 write\n";
  o << "kind 4 1 call\n";
  o << "kind 4 2 method\n";
  o << "kind 4 3 start\n";
  o << "kind 4 4 run\n";
  o << "kind 4 5 loop\n";
  o << "effect 1 pure\n";
  o << "effect 2 impure\n";
  o << "effect 3 mutable\n";
  o << "facekind 1 fn\n";
  o << "facekind 2 block\n";
  o << "facekind 3 insn\n";
  o << "facekind 4 slot\n";
  o << "str " << f.strs.size() << "\n";
  for (int32_t i = 0; i < static_cast<int32_t>(f.strs.size()); ++i) {
    o << i << " " << f.strs[static_cast<size_t>(i)].size() << " " << f.strs[static_cast<size_t>(i)] << "\n";
  }
  o << "face " << f.faces.size() << "\n";
  for (const Face& face : f.faces) {
    o << face.id << " " << face.kind << " " << face.fn << " " << face.ref << "\n";
  }
  auto is_hidden = [&](int32_t fn) {
    return fn >= 0 && fn < static_cast<int32_t>(f.fns.size()) && f.fns[static_cast<size_t>(fn)].hidden;
  };
  auto edge_hidden = [&](int32_t edge) { return is_hidden(f.edges[static_cast<size_t>(edge)].fn); };
  std::unordered_set<uint64_t> source_slot;
  auto keep_slot = [&](int32_t fn, int32_t slot) {
    if (fn < 0 || slot < 0 || is_hidden(fn)) return;
    source_slot.insert((static_cast<uint64_t>(static_cast<uint32_t>(fn)) << 32) | static_cast<uint32_t>(slot));
  };
  for (const Edge& e : f.edges) {
    if (is_hidden(e.fn)) continue;
    if (e.family == kDepend) keep_slot(e.fn, f.depend[static_cast<size_t>(e.attr)].slot);
    else if (e.family == kBranch) keep_slot(e.fn, f.branch[static_cast<size_t>(e.attr)].cond);
    else if (e.family == kUse) {
      for (int32_t face : {e.from, e.to}) {
        if (face < 0 || f.faces[static_cast<size_t>(face)].kind != kFaceSlot) continue;
        keep_slot(e.fn, f.faces[static_cast<size_t>(face)].ref);
      }
    }
  }
  int32_t nsource = 0;
  for (const FnIx& ix : f.fns)
    if (!ix.hidden) ++nsource;
  o << "fn " << nsource << "\n";
  for (int32_t fi = 0; fi < static_cast<int32_t>(f.fns.size()); ++fi) {
    const FnIx& ix = f.fns[static_cast<size_t>(fi)];
    if (ix.hidden) continue;
    int32_t nkeep = 0;
    for (int32_t s = 0; s < static_cast<int32_t>(ix.slot_face.size()); ++s) {
      if (ix.slot_face[static_cast<size_t>(s)] < 0) continue;
      uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(fi)) << 32) | static_cast<uint32_t>(s);
      if (source_slot.count(key)) ++nkeep;
    }
    o << fi << " " << ix.name << " " << f.effect[static_cast<size_t>(fi)] << " " << nkeep << "\n";
  }
  int32_t nblock = 0;
  for (const Block& b : f.blocks)
    if (!is_hidden(b.fn)) ++nblock;
  o << "block " << nblock << "\n";
  for (const Block& b : f.blocks) {
    if (is_hidden(b.fn)) continue;
    o << b.id << " " << b.fn << " " << b.first << " " << b.last << " " << b.face << "\n";
  }
  int32_t nslot = 0;
  for (int32_t fi = 0; fi < static_cast<int32_t>(f.fns.size()); ++fi) {
    if (is_hidden(fi)) continue;
    const FnIx& ix = f.fns[static_cast<size_t>(fi)];
    for (int32_t s = 0; s < static_cast<int32_t>(ix.slot_face.size()); ++s) {
      if (ix.slot_face[static_cast<size_t>(s)] < 0) continue;
      uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(fi)) << 32) | static_cast<uint32_t>(s);
      if (source_slot.count(key)) ++nslot;
    }
  }
  o << "slot " << nslot << "\n";
  for (int32_t fi = 0; fi < static_cast<int32_t>(f.fns.size()); ++fi) {
    if (is_hidden(fi)) continue;
    const FnIx& ix = f.fns[static_cast<size_t>(fi)];
    for (int32_t s = 0; s < static_cast<int32_t>(ix.slot_face.size()); ++s) {
      if (ix.slot_face[static_cast<size_t>(s)] < 0) continue;
      uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(fi)) << 32) | static_cast<uint32_t>(s);
      if (!source_slot.count(key)) continue;
      o << fi << " " << s << " " << ix.slot_name[static_cast<size_t>(s)] << " " << ix.slot_face[static_cast<size_t>(s)] << "\n";
    }
  }
  int32_t nedge = 0;
  for (const Edge& e : f.edges)
    if (!is_hidden(e.fn)) ++nedge;
  o << "edge " << nedge << "\n";
  for (const Edge& e : f.edges) {
    if (is_hidden(e.fn)) continue;
    o << e.id << " " << e.family << " " << e.kind << " " << e.from << " " << e.to << "\n";
  }
  int32_t nbranch = 0;
  for (const BrA& row : f.branch)
    if (!edge_hidden(row.edge)) ++nbranch;
  o << "branch " << nbranch << "\n";
  for (const BrA& row : f.branch) {
    if (edge_hidden(row.edge)) continue;
    o << row.edge << " " << row.cond << " " << row.lo << " " << row.hi << " " << row.back << " " << row.insn << " " << row.line
      << "\n";
  }
  int32_t ndepend = 0;
  for (const DepA& row : f.depend)
    if (!edge_hidden(row.edge)) ++ndepend;
  o << "depend " << ndepend << "\n";
  for (const DepA& row : f.depend) {
    if (edge_hidden(row.edge)) continue;
    o << row.edge << " " << row.slot << " " << row.line << "\n";
  }
  int32_t nuse = 0;
  for (const UseA& row : f.use)
    if (!edge_hidden(row.edge)) ++nuse;
  o << "use " << nuse << "\n";
  for (const UseA& row : f.use) {
    if (edge_hidden(row.edge)) continue;
    o << row.edge << " " << row.insn << " " << row.line << "\n";
  }
  int32_t ncall = 0;
  for (const CallA& row : f.call)
    if (!edge_hidden(row.edge)) ++ncall;
  o << "call " << ncall << "\n";
  for (const CallA& row : f.call) {
    if (edge_hidden(row.edge)) continue;
    o << row.edge << " " << row.callee << " " << row.effect << " " << row.ann << " " << row.insn << " " << row.line << "\n";
  }
  o << "<<<start_loop_annot>>>\n";
  int32_t nhidden = static_cast<int32_t>(f.fns.size()) - nsource;
  o << "fn " << nhidden << "\n";
  for (int32_t fi = 0; fi < static_cast<int32_t>(f.fns.size()); ++fi) {
    const FnIx& ix = f.fns[static_cast<size_t>(fi)];
    if (!ix.hidden) continue;
    o << fi << " " << ix.name << " " << f.effect[static_cast<size_t>(fi)] << " " << ix.owner << "\n";
  }
  o << "block " << (static_cast<int32_t>(f.blocks.size()) - nblock) << "\n";
  for (const Block& b : f.blocks) {
    if (!is_hidden(b.fn)) continue;
    o << b.id << " " << b.fn << " " << b.first << " " << b.last << " " << b.face << "\n";
  }
  o << "edge " << (static_cast<int32_t>(f.edges.size()) - nedge) << "\n";
  for (const Edge& e : f.edges) {
    if (!is_hidden(e.fn)) continue;
    o << e.id << " " << e.family << " " << e.kind << " " << e.from << " " << e.to << "\n";
  }
  o << "branch " << (static_cast<int32_t>(f.branch.size()) - nbranch) << "\n";
  for (const BrA& row : f.branch) {
    if (!edge_hidden(row.edge)) continue;
    o << row.edge << " " << row.cond << " " << row.lo << " " << row.hi << " " << row.back << " " << row.insn << " " << row.line
      << "\n";
  }
  o << "depend " << (static_cast<int32_t>(f.depend.size()) - ndepend) << "\n";
  for (const DepA& row : f.depend) {
    if (!edge_hidden(row.edge)) continue;
    o << row.edge << " " << row.slot << " " << row.line << "\n";
  }
  o << "use " << (static_cast<int32_t>(f.use.size()) - nuse) << "\n";
  for (const UseA& row : f.use) {
    if (!edge_hidden(row.edge)) continue;
    o << row.edge << " " << row.insn << " " << row.line << "\n";
  }
  o << "call " << (static_cast<int32_t>(f.call.size()) - ncall) << "\n";
  for (const CallA& row : f.call) {
    if (!edge_hidden(row.edge)) continue;
    o << row.edge << " " << row.callee << " " << row.effect << " " << row.ann << " " << row.insn << " " << row.line << "\n";
  }
  o << "<<<end_loop_annot>>>\n";
  return o.str();
}

constexpr uint8_t kTagMark = 1;
constexpr uint8_t kTagCall = 2;
constexpr uint8_t kOwnerFn = 1;
constexpr uint8_t kOwnerSlot = 2;
constexpr uint8_t kMarkRequire = 9;
constexpr uint8_t kMarkDivzero = 10;
constexpr uint8_t kMarkParallel = 11;
constexpr uint16_t kNoSlot = 0xffff;

const char* mark_name(uint8_t mark) {
  switch (mark) {
    case 0:
      return "const";
    case 1:
      return "mutex";
    case 2:
      return "static";
    case 3:
      return "ephemeral";
    case 4:
      return "freeze";
    case 5:
      return "inlined";
    case 6:
      return "val";
    case 7:
      return "config";
    case 8:
      return "xor";
    case kMarkRequire:
      return "require";
    case kMarkDivzero:
      return "divzero";
    case kMarkParallel:
      return "parallel";
    default:
      return "?";
  }
}

void put_u16(std::vector<uint8_t>& rec, uint16_t v) {
  rec.push_back(static_cast<uint8_t>(v & 0xff));
  rec.push_back(static_cast<uint8_t>((v >> 8) & 0xff));
}

std::vector<uint8_t> mark_rec(uint8_t owner, uint8_t mark, uint16_t fn, uint16_t slot, uint16_t extra) {
  std::vector<uint8_t> rec;
  rec.push_back(kTagMark);
  rec.push_back(owner);
  rec.push_back(mark);
  put_u16(rec, fn);
  put_u16(rec, slot);
  put_u16(rec, extra);
  return rec;
}

void marks_of(const Program& prog, std::vector<std::vector<uint8_t>>& rows) {
  for (int32_t fi = 0; fi < static_cast<int32_t>(prog.fns.size()); ++fi) {
    const BcFunc& fn = prog.fns[static_cast<size_t>(fi)];
    for (uint8_t m = 0; m <= 8; ++m) {
      if ((fn.fn_mark & (uint16_t{1} << m)) == 0) continue;
      rows.push_back(mark_rec(kOwnerFn, m, static_cast<uint16_t>(fi), kNoSlot, 0));
    }
    if (fn.require) rows.push_back(mark_rec(kOwnerFn, kMarkRequire, static_cast<uint16_t>(fi), kNoSlot, 0));
    if (fn.divzero) {
      rows.push_back(mark_rec(kOwnerFn, kMarkDivzero, static_cast<uint16_t>(fi), kNoSlot, static_cast<uint16_t>(fn.divzero)));
    }
    if (fn.parallel) {
      rows.push_back(mark_rec(kOwnerFn, kMarkParallel, static_cast<uint16_t>(fi), kNoSlot, static_cast<uint16_t>(fn.parallel)));
    }
    for (uint32_t s = 0; s < fn.nslots; ++s) {
      uint16_t bits = s < fn.slot_mark.size() ? fn.slot_mark[s] : 0;
      for (uint8_t m = 0; m <= 8; ++m) {
        if ((bits & (uint16_t{1} << m)) == 0) continue;
        rows.push_back(mark_rec(kOwnerSlot, m, static_cast<uint16_t>(fi), static_cast<uint16_t>(s), 0));
      }
    }
  }
}

std::string bytes_of(const std::vector<uint8_t>& rec) {
  std::ostringstream o;
  o << rec.size();
  for (uint8_t b : rec) o << ' ' << static_cast<int>(b);
  return o.str();
}

/* A loop is a hidden function. Its instructions still live in the owner. */
const BcFunc* caller_of(const Program& prog, const Flow& f, int32_t fn) {
  if (fn < 0) return nullptr;
  int32_t src = fn;
  if (fn < static_cast<int32_t>(f.fns.size()) && f.fns[static_cast<size_t>(fn)].hidden) src = f.fns[static_cast<size_t>(fn)].owner;
  if (src < 0 || src >= static_cast<int32_t>(prog.fns.size())) return nullptr;
  return &prog.fns[static_cast<size_t>(src)];
}

std::string dump_attr_f(const Program& prog, const Flow& f) {
  std::vector<std::vector<uint8_t>> rows;
  marks_of(prog, rows);
  for (const CallA& row : f.call) {
    if (row.edge < 0 || static_cast<size_t>(row.edge) >= f.edges.size()) continue;
    const Edge& e = f.edges[static_cast<size_t>(row.edge)];
    const BcFunc* caller = caller_of(prog, f, e.fn);
    if (!caller || row.insn < 0 || static_cast<size_t>(row.insn) >= caller->code.size()) continue;
    const Insn& in = caller->code[static_cast<size_t>(row.insn)];
    std::vector<uint32_t> args = in.args;
    uint16_t recv = kNoSlot;
    if (e.kind == kCallMethod && !args.empty()) {
      recv = static_cast<uint16_t>(args[0]);
      args.erase(args.begin());
    } else if (in.op == Op::Fork && in.lhs < caller->nslots) {
      args.insert(args.begin(), in.lhs);
    }
    std::vector<uint8_t> rec;
    rec.push_back(kTagCall);
    rec.push_back(static_cast<uint8_t>(e.kind));
    put_u16(rec, static_cast<uint16_t>(row.ann));
    put_u16(rec, static_cast<uint16_t>(e.fn));
    put_u16(rec, static_cast<uint16_t>(row.callee));
    put_u16(rec, recv);
    put_u16(rec, static_cast<uint16_t>(args.size()));
    for (uint32_t arg : args) put_u16(rec, static_cast<uint16_t>(arg));
    rows.push_back(std::move(rec));
  }
  std::ostringstream o;
  o << "tag 1 mark\n";
  o << "tag 2 call\n";
  o << "owner 1 fn\n";
  o << "owner 2 slot\n";
  for (uint8_t m = 0; m <= 11; ++m) o << "mark " << static_cast<int>(m) << " " << mark_name(m) << "\n";
  o << "count " << rows.size() << "\n";
  for (const auto& rec : rows) o << bytes_of(rec) << "\n";
  return o.str();
}

std::string dump_attr_h(const Program& prog, const Flow& f, int32_t only) {
  std::ostringstream o;
  for (int32_t fi = 0; fi < static_cast<int32_t>(prog.fns.size()); ++fi) {
    if (only >= 0 && fi != only) continue;
    const BcFunc& fn = prog.fns[static_cast<size_t>(fi)];
    auto fn_line = [&](uint8_t mark, int extra) {
      o << "@mark " << mark_name(mark) << " fn " << fi << " " << fn.shape.name;
      if (mark == kMarkDivzero || mark == kMarkParallel) o << " extra " << extra;
      o << "\n";
    };
    for (uint8_t m = 0; m <= 8; ++m) {
      if (fn.fn_mark & (uint16_t{1} << m)) fn_line(m, 0);
    }
    if (fn.require) fn_line(kMarkRequire, 0);
    if (fn.divzero) fn_line(kMarkDivzero, fn.divzero);
    if (fn.parallel) fn_line(kMarkParallel, fn.parallel);
    for (uint32_t s = 0; s < fn.nslots; ++s) {
      uint16_t bits = s < fn.slot_mark.size() ? fn.slot_mark[s] : 0;
      for (uint8_t m = 0; m <= 8; ++m) {
        if ((bits & (uint16_t{1} << m)) == 0) continue;
        o << "@mark " << mark_name(m) << " fn " << fi << " slot " << slot_word(prog, f, fi, static_cast<int32_t>(s)) << "\n";
      }
    }
  }
  for (const CallA& row : f.call) {
    if (row.edge < 0 || static_cast<size_t>(row.edge) >= f.edges.size()) continue;
    const Edge& e = f.edges[static_cast<size_t>(row.edge)];
    int32_t owner = e.fn;
    if (e.fn >= 0 && e.fn < static_cast<int32_t>(f.fns.size()) && f.fns[static_cast<size_t>(e.fn)].hidden) {
      owner = f.fns[static_cast<size_t>(e.fn)].owner;
    }
    if (only >= 0 && owner != only) continue;
    const BcFunc* caller = caller_of(prog, f, e.fn);
    if (!caller || row.insn < 0 || static_cast<size_t>(row.insn) >= caller->code.size()) continue;
    const Insn& in = caller->code[static_cast<size_t>(row.insn)];
    std::vector<uint32_t> args = in.args;
    int32_t recv = -1;
    if (e.kind == kCallMethod && !args.empty()) {
      recv = static_cast<int32_t>(args[0]);
      args.erase(args.begin());
    } else if (in.op == Op::Fork && in.lhs < caller->nslots) {
      args.insert(args.begin(), in.lhs);
    }
    o << "@call ann " << row.ann << " kind " << call_name(e.kind) << " recv " << slot_word(prog, f, e.fn, recv) << " args";
    if (args.empty()) o << " none";
    for (uint32_t arg : args) o << " " << slot_word(prog, f, e.fn, static_cast<int32_t>(arg));
    o << "\n";
  }
  return o.str();
}

std::string frame(const std::string& flow, const std::string& attr) {
  std::string o;
  o += "<<<start_flow_annot>>>\n";
  o += flow;
  if (flow.empty() || flow.back() != '\n') o += '\n';
  o += "<<<end_flow_annot>>>\n";
  o += "<<<---------break----->>>\n";
  o += "<<<start_attribute_annot>>>\n";
  o += attr;
  if (attr.empty() || attr.back() != '\n') o += '\n';
  o += "<<<end_attribute_annot>>>\n";
  o += "<<<attri_annot>>>\n";
  return o;
}

}  // namespace

bool set_annot_where(const std::string& name) {
  if (name == "disk") {
    g_where = AnnotWhere::Disk;
    return true;
  }
  if (name == "ram") {
    g_where = AnnotWhere::Ram;
    return true;
  }
  if (name == "both") {
    g_where = AnnotWhere::Both;
    return true;
  }
  return false;
}

AnnotWhere annot_where() { return g_where; }

std::string ram_path_for(const std::string& stored) {
  std::string name = "yume-";
  for (unsigned char c : stored) {
    bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.';
    name += ok ? static_cast<char>(c) : '_';
  }
  return "/dev/shm/" + name;
}

void publish_text(const std::string& stored, const std::string& text, bool force_disk) {
  int gen = ++g_gen;
  auto stamped = [&](const char* place) {
    return "gen " + std::to_string(gen) + "\nwhere " + place + "\n" + text;
  };
  bool disk = force_disk || g_where != AnnotWhere::Ram;
  bool ram = g_where != AnnotWhere::Disk;
  if (disk) {
    spit_file(stored + ".tmp", stamped("disk"));
    std::filesystem::rename(stored + ".tmp", stored);
  }
  if (ram) {
    std::string ram_path = ram_path_for(stored);
    spit_file(ram_path + ".tmp", stamped("ram"));
    std::filesystem::rename(ram_path + ".tmp", ram_path);
  }
}

void write_flow_at(const Program& prog, const std::string& source_path, bool force_disk) {
  if (source_path.empty()) return;
  Flow f = build(prog);
  const std::string stem = stem_of(source_path);
  const std::string path_f = stem + ".tpth_f";
  const std::string path_h = stem + ".tpth_fh";
  const std::string body_f = frame(dump_f(prog, f), dump_attr_f(prog, f));
  const std::string body_h = frame(dump_h(prog, f, -1), dump_attr_h(prog, f, -1));
  int gen = ++g_gen;
  auto stamped = [&](const char* place, const std::string& body) {
    return "gen " + std::to_string(gen) + "\nwhere " + place + "\n" + body;
  };
  bool disk = force_disk || g_where != AnnotWhere::Ram;
  bool ram = g_where != AnnotWhere::Disk;
  if (disk) {
    spit_file(path_f + ".tmp", stamped("disk", body_f));
    spit_file(path_h + ".tmp", stamped("disk", body_h));
    std::filesystem::rename(path_f + ".tmp", path_f);
    std::filesystem::rename(path_h + ".tmp", path_h);
  }
  if (ram) {
    std::string rf = ram_path_for(path_f);
    std::string rh = ram_path_for(path_h);
    spit_file(rf + ".tmp", stamped("ram", body_f));
    spit_file(rh + ".tmp", stamped("ram", body_h));
    std::filesystem::rename(rf + ".tmp", rf);
    std::filesystem::rename(rh + ".tmp", rh);
  }
}

void write_flow(const Program& prog, const std::string& source_path) { write_flow_at(prog, source_path, false); }

void write_flow_stored(const Program& prog, const std::string& source_path) { write_flow_at(prog, source_path, true); }

std::string flow_text(const Program& prog, uint32_t fn) {
  if (fn >= prog.fns.size()) return {};
  Flow f = build(prog);
  const BcFunc& body = prog.fns[fn];
  const char* reason = !body.gpu_ops ? "host" : body.scalar_ctrl ? "scalar" : "short";
  std::ostringstream o;
  o << frame(dump_h(prog, f, static_cast<int32_t>(fn)), dump_attr_h(prog, f, static_cast<int32_t>(fn)));
  o << "<<<start_descriptor>>>\n";
  o << "static " << body.shape.name << " drop=" << body.drop_n << " reuse=" << body.reuse_n << " inc=" << body.inc_n
    << " range=" << body.range_n << " forward=" << body.forward_n << " cost=unknown pointers cell="
    << (body.cell_ptr ? "yes" : "-") << " comptime=" << body.comptime << " divzero=" << body.divzero
    << " parallel=" << body.parallel << " require=" << (body.require ? "yes" : "-")
    << " onfail=" << (body.onfail_lab >= 0 ? "yes" : "-") << " gpu=" << (body.gpu ? "yes" : "-") << "\n";
  o << "device " << body.shape.name << " run=cpu reason=" << reason << " gpu-ops=" << (body.gpu_ops ? "yes" : "no")
    << "\n";
  o << "shape " << shape_fn(body.shape) << "\n";
  o << "<<<end_descriptor>>>\n";
  return o.str();
}

}  // namespace tp
