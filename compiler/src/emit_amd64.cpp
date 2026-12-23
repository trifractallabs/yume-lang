#include "tp/arch.hpp"
#include "tp/vec.hpp"

#include <cstring>
#include <string>
#include <vector>

namespace tp {
namespace {

bool is_f64(const Atom* atom) { return atom && atom->name == "f64"; }

bool shares_cells(const Program& prog, int idx, std::vector<char>& seen) {
  if (idx < 0 || static_cast<size_t>(idx) >= prog.fns.size()) return true;
  if (seen[static_cast<size_t>(idx)]) return false;
  seen[static_cast<size_t>(idx)] = 1;
  const BcFunc& c = prog.fns[static_cast<size_t>(idx)];
  if (c.cell_ptr) return true;
  for (uint8_t f : c.flag)
    if (f & (kFlagStatic | kFlagMutex)) return true;
  for (const Insn& in : c.code) {
    if (in.op == Op::Call) {
      if (shares_cells(prog, static_cast<int>(in.imm), seen)) return true;
      continue;
    }
    if (in.op == Op::Print || in.op == Op::Lock || in.op == Op::Unlock || in.op == Op::Store || in.op == Op::Load ||
        in.op == Op::Addr || in.op == Op::Pause || in.op == Op::Fork || in.op == Op::Start || in.op == Op::Watch ||
        in.op == Op::SaveBmp || in.op == Op::LoadBytes || in.op == Op::LoadBmp || in.op == Op::Mutate || in.op == Op::Replace ||
        in.op == Op::Rollback || in.op == Op::Annot || in.op == Op::Self || in.op == Op::CoReset || in.op == Op::Rel)
      return true;
  }
  return false;
}

bool pure_lane(const Program& prog, uint32_t idx) {
  if (idx >= prog.fns.size()) return false;
  const BcFunc& c = prog.fns[idx];
  if (c.shape.inputs.size() != 1 || !c.shape.inputs[0].atom || c.shape.inputs[0].atom->name != "i32") return false;
  if (c.shape.outputs.size() != 1 || !c.shape.outputs[0].atom || c.shape.outputs[0].atom->name != "f64") return false;
  std::vector<char> seen(prog.fns.size(), 0);
  return !shares_cells(prog, static_cast<int>(idx), seen);
}

std::string hex64(uint64_t v) {
  static const char* d = "0123456789abcdef";
  std::string s = "0x";
  bool nz = false;
  for (int i = 15; i >= 0; --i) {
    int nib = static_cast<int>((v >> (i * 4)) & 0xf);
    if (nib || nz || i == 0) {
      s.push_back(d[nib]);
      nz = true;
    }
  }
  return s;
}

std::string gas_string(const std::string& text) {
  std::string out;
  for (unsigned char c : text) {
    if (c == '\\' || c == '"') {
      out.push_back('\\');
      out.push_back(static_cast<char>(c));
    } else if (c >= 32 && c < 127) {
      out.push_back(static_cast<char>(c));
    } else {
      out += "\\";
      out.push_back("01234567"[(c >> 6) & 7]);
      out.push_back("01234567"[(c >> 3) & 7]);
      out.push_back("01234567"[c & 7]);
    }
  }
  return out;
}

}  // namespace

std::string emit_amd64(const Program& prog) {
  std::string out = "# target amd64\n# ";
  out += stage_info("amd64").does;
  out += "\n    .text\n";
  bool needs_fail = false;
  bool saw_host = false;
  bool saw_bmp = false;
  bool saw_fork = false;
  bool saw_lane = false;
  bool saw_load = false;
  bool any_mutex = false;
  bool any_bmp = false;
  for (const BcFunc& fn : prog.fns) {
    for (uint8_t fl : fn.flag)
      if (fl & kFlagMutex) any_mutex = true;
    for (const Insn& in : fn.code) {
      if (in.op == Op::SaveBmp) any_bmp = true;
      if (in.op == Op::Lock || in.op == Op::Unlock) any_mutex = true;
    }
  }
  std::string bss;
  int fn_i = 0;
  auto clean = [](std::string s) {
    for (char& c : s) {
      bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
      if (!ok) c = '_';
    }
    return s;
  };
  int chk = 0;
  int run_n = 0;
  std::vector<std::string> strs;
  static const char* r32[] = {"%edi", "%esi", "%edx", "%ecx", "%r8d", "%r9d"};
  static const char* r64[] = {"%rdi", "%rsi", "%rdx", "%rcx", "%r8", "%r9"};
  static const char* xmm[] = {"%xmm0", "%xmm1", "%xmm2", "%xmm3", "%xmm4", "%xmm5", "%xmm6", "%xmm7"};
  double nano = 1e-9;
  uint64_t nano_bits = 0;
  std::memcpy(&nano_bits, &nano, 8);
  std::string nano_imm = hex64(nano_bits);
  for (const BcFunc& fn : prog.fns) {
    for (const Insn& in : fn.code) arch_require(Target::Amd64, in);
    std::string tag = clean(fn.shape.name) + "_" + std::to_string(fn_i++);
    std::vector<std::string> memop(fn.nslots);
    std::vector<std::string> guard(fn.nslots);
    struct Slab {
      std::string name;
      uint32_t count = 0;
      std::string guard;
    };
    std::vector<Slab> slabs;
    int frame_n = 0;
    for (uint32_t s = 0; s < fn.nslots;) {
      bool st = s < fn.flag.size() && (fn.flag[s] & kFlagStatic);
      if (!st) {
        memop[s] = "-" + std::to_string(16 + 8 * (frame_n + 1)) + "(%rbp)";
        ++frame_n;
        ++s;
        continue;
      }
      uint32_t e = s + 1;
      const std::string name = s < fn.slot_name.size() ? fn.slot_name[s] : std::string();
      while (e < fn.nslots && e < fn.flag.size() && (fn.flag[e] & kFlagStatic) && e < fn.slot_name.size() &&
             fn.slot_name[e] == name) {
        ++e;
      }
      uint32_t count = e - s;
      std::string slab = ".Ltp_st_" + tag + "_" + std::to_string(s);
      std::string glab = ".Ltp_og_" + tag + "_" + std::to_string(s);
      guard[s] = glab;
      bool mx = s < fn.flag.size() && (fn.flag[s] & kFlagMutex);
      bss += mx ? "    .align 64\n" : "    .align 8\n";
      bss += slab + ":\n    .zero " + std::to_string(static_cast<unsigned long long>(count) * 8ull) + "\n";
      bss += glab + ":\n    .zero 1\n";
      slabs.push_back(Slab{slab, count, glab});
      for (uint32_t k = s; k < e; ++k) {
        int off = 8 * (static_cast<int>(count) - 1 - static_cast<int>(k - s));
        memop[k] = off == 0 ? slab + "(%rip)" : slab + "+" + std::to_string(off) + "(%rip)";
      }
      s = e;
    }
    int bytes = frame_n * 8 + 16;
    int frame = (bytes + 15) & ~15;
    if (frame < 16) frame = 16;
    if (bytes > 4096) frame = (bytes + 4095) & ~4095;
    out += "    .globl " + fn.shape.name + "\n";
    out += fn.shape.name + ":\n";
    out += "    push %rbp\n    mov %rsp, %rbp\n";
    out += "    sub $" + std::to_string(frame) + ", %rsp\n";
    out += "    mov %r12, -8(%rbp)\n    mov %r14, -16(%rbp)\n";
    auto slot = [&](uint32_t id) { return memop.at(id); };
    auto lab = [&](uint64_t id) { return ".L" + fn.shape.name + "_" + std::to_string(id); };
    if (fn.shape.inputs.size() > 14) throw Fail("amd64", "more than 6 arguments", 0, 0);
    int ni = 0;
    int nx = 0;
    for (size_t i = 0; i < fn.shape.inputs.size(); ++i) {
      const Atom* atom = fn.shape.inputs[i].atom;
      bool ptr = atom && atom->family == Family::Pointer;
      if (is_f64(atom)) {
        if (nx >= 8) throw Fail("amd64", "more than 6 arguments", 0, 0);
        out += "    movsd " + std::string(xmm[nx]) + ", " + slot(static_cast<uint32_t>(i)) + "\n";
        ++nx;
        continue;
      }
      if (!atom || (!ptr && (atom->family != Family::SignedInt || (atom->bits != 32 && atom->bits != 64)))) {
        throw Fail("amd64", "no abi row for this argument", 0, 0);
      }
      if (ni >= 6) throw Fail("amd64", "more than 6 arguments", 0, 0);
      const char* from = (ptr || atom->bits == 64) ? r64[ni] : r32[ni];
      out += "    mov " + std::string(from) + ", " + slot(static_cast<uint32_t>(i)) + "\n";
      ++ni;
    }
    struct ExtG {
      uint32_t slot;
      uint32_t n;
    };
    std::vector<uint32_t> mx_eph;
    std::vector<uint32_t> mx_st;
    std::vector<ExtG> ext_groups;
    if (any_mutex) {
      for (uint32_t s = 0; s < fn.nslots; ++s) {
        if (s >= fn.flag.size() || (fn.flag[s] & kFlagMutex) == 0) continue;
        if (fn.flag[s] & kFlagStatic) mx_st.push_back(s);
        else mx_eph.push_back(s);
      }
    }
    if (any_bmp) {
      std::vector<char> taken(fn.nslots, 0);
      for (const Insn& in : fn.code)
        if (in.op == Op::Addr && in.lhs < fn.nslots) taken[in.lhs] = 1;
      for (uint32_t s = 0; s < fn.nslots;) {
        uint32_t e = s + 1;
        const std::string name = s < fn.slot_name.size() ? fn.slot_name[s] : std::string();
        if (!name.empty()) {
          while (e < fn.nslots && e < fn.slot_name.size() && fn.slot_name[e] == name) ++e;
        }
        bool hit = false;
        for (uint32_t k = s; k < e; ++k)
          if (taken[k]) hit = true;
        if (hit) ext_groups.push_back(ExtG{s, e - s});
        s = e;
      }
    }
    bool pop_mx = !mx_eph.empty();
    bool pop_ext = !ext_groups.empty();
    if (pop_mx) out += "    call .Ltp_mx_push\n";
    for (uint32_t s : mx_eph) out += "    lea " + slot(s) + ", %rdi\n    call .Ltp_mx_add\n";
    for (uint32_t s : mx_st) out += "    lea " + slot(s) + ", %rdi\n    call .Ltp_mx_perm\n";
    if (pop_ext) {
      out += "    call .Ltp_ext_push\n";
      for (const ExtG& g : ext_groups) {
        out += "    lea " + slot(g.slot) + ", %rdi\n";
        out += "    mov $" + std::to_string(g.n) + ", %rsi\n";
        out += "    call .Ltp_ext_add\n";
      }
    }
    auto mx_check = [&](uint32_t id) {
      if (!any_mutex || id >= fn.flag.size() || (fn.flag[id] & kFlagMutex) == 0) return;
      needs_fail = true;
      out += "    lea " + slot(id) + ", %rdi\n    call .Ltp_mx_check\n";
    };
    auto mx_arm = [&](uint32_t id) {
      if (!any_mutex || id >= fn.nslots || id >= fn.flag.size() || (fn.flag[id] & kFlagMutex) == 0) return;
      needs_fail = true;
      out += "    lea " + slot(id) + ", %rdi\n    call .Ltp_mx_arm\n";
    };
    auto mx_reads = [&](const Insn& in) {
      switch (in.op) {
        case Op::Mov:
        case Op::Neg:
        case Op::BitNot:
        case Op::Not:
        case Op::Cast:
        case Op::State:
        case Op::Br:
        case Op::BrRange:
        case Op::Print:
          mx_check(in.lhs);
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
        case Op::SlotAdd:
        case Op::Watch:
          mx_check(in.lhs);
          mx_check(in.rhs);
          break;
        case Op::Ret:
          mx_check(in.dst);
          break;
        case Op::Call:
          for (uint32_t a : in.args) mx_check(a);
          break;
        case Op::Fork:
          mx_check(in.lhs);
          for (uint32_t a : in.args) mx_check(a);
          break;
        case Op::Store:
          mx_check(in.rhs);
          break;
        case Op::SaveBmp:
        case Op::LoadBytes:
        case Op::LoadBmp:
          for (uint32_t a : in.args) mx_check(a);
          break;
        default:
          break;
      }
    };
    auto mx_writes = [&](const Insn& in) {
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
        case Op::Neg:
        case Op::BitNot:
        case Op::Not:
        case Op::Eq:
        case Op::Ne:
        case Op::Lt:
        case Op::Le:
        case Op::Gt:
        case Op::Ge:
        case Op::Threads:
        case Op::Freemem:
        case Op::Addr:
        case Op::Load:
        case Op::Cast:
        case Op::State:
        case Op::SlotAdd:
        case Op::Clock:
        case Op::Start:
        case Op::LoadBytes:
          mx_arm(in.dst);
          break;
        case Op::Call:
        case Op::SaveBmp:
          if (in.atom && in.dst < fn.nslots) mx_arm(in.dst);
          break;
        default:
          break;
      }
    };
    auto fbin = [&](const Insn& in, const char* how) {
      out += "    movsd " + slot(in.lhs) + ", %xmm0\n";
      out += "    " + std::string(how) + " " + slot(in.rhs) + ", %xmm0\n";
      out += "    movsd %xmm0, " + slot(in.dst) + "\n";
    };
    auto trit = [&](const Insn& in, const char* how) -> bool {
      if (!in.atom || in.atom->family != Family::Ternary) return false;
      int n = in.atom->bits / 2;
      if (std::string(how) == "neg") {
        out += "    mov " + slot(in.lhs) + ", %rdi\n";
        out += "    mov $" + std::to_string(n) + ", %esi\n";
        out += "    call tp_trit_neg@PLT\n";
      } else if (std::string(how) == "sub") {
        out += "    mov " + slot(in.rhs) + ", %rdi\n";
        out += "    mov $" + std::to_string(n) + ", %esi\n";
        out += "    call tp_trit_neg@PLT\n";
        out += "    mov %rax, %rsi\n";
        out += "    mov " + slot(in.lhs) + ", %rdi\n";
        out += "    mov $" + std::to_string(n) + ", %edx\n";
        out += "    call tp_trit_add@PLT\n";
      } else {
        out += "    mov " + slot(in.lhs) + ", %rdi\n";
        out += "    mov " + slot(in.rhs) + ", %rsi\n";
        out += "    mov $" + std::to_string(n) + ", %edx\n";
        out += "    call tp_trit_add@PLT\n";
      }
      out += "    mov %rax, " + slot(in.dst) + "\n";
      return true;
    };
    auto emit_vec = [&](const Insn& in, const char* op) {
      bool i32s = in.atom->name == "i32x8";
      int half = i32s ? 4 : 2;
      auto gather = [&](uint32_t base, const char* dest) {
        out += "    vpxor %xmm2, %xmm2, %xmm2\n";
        for (int i = 0; i < half; ++i) {
          out += i32s ? "    vpinsrd $" : "    vpinsrq $";
          out += std::to_string(i) + ", " + slot(base + static_cast<uint32_t>(i)) + ", %xmm2, %xmm2\n";
        }
        out += "    vpxor %xmm3, %xmm3, %xmm3\n";
        for (int i = 0; i < half; ++i) {
          out += i32s ? "    vpinsrd $" : "    vpinsrq $";
          out += std::to_string(i) + ", " + slot(base + static_cast<uint32_t>(half + i)) + ", %xmm3, %xmm3\n";
        }
        out += "    vinserti128 $1, %xmm3, %ymm2, %" + std::string(dest) + "\n";
      };
      gather(in.lhs, "ymm0");
      gather(in.rhs, "ymm1");
      out += "    " + std::string(op) + " %ymm1, %ymm0, %ymm0\n";
      out += "    vextracti128 $1, %ymm0, %xmm3\n";
      for (int i = 0; i < half; ++i) {
        out += i32s ? "    vpextrd $" : "    vpextrq $";
        out += std::to_string(i) + ", %xmm0, " + slot(in.dst + static_cast<uint32_t>(i)) + "\n";
      }
      for (int i = 0; i < half; ++i) {
        out += i32s ? "    vpextrd $" : "    vpextrq $";
        out += std::to_string(i) + ", %xmm3, " + slot(in.dst + static_cast<uint32_t>(half + i)) + "\n";
      }
      out += "    vzeroupper\n";
    };
    struct Home {
      int8_t fp = -1;
      int8_t gp = -1;
      bool dirty = false;
      int bits = 32;
    };
    struct Loc {
      bool mem = true;
      int reg = -1;
      int bits = 32;
      uint32_t slot = 0;
    };
    std::vector<char> pin(fn.nslots, 0);
    for (uint32_t s = 0; s < fn.nslots; ++s) {
      if (s < fn.flag.size() && (fn.flag[s] & (kFlagStatic | kFlagMutex))) pin[s] = 1;
    }
    for (const Insn& in : fn.code) {
      if (in.op != Op::Addr || in.lhs >= fn.nslots) continue;
      std::string name = in.lhs < fn.slot_name.size() ? fn.slot_name[in.lhs] : std::string();
      if (name.empty()) {
        pin[in.lhs] = 1;
        continue;
      }
      for (uint32_t s = 0; s < fn.nslots; ++s)
        if (s < fn.slot_name.size() && fn.slot_name[s] == name) pin[s] = 1;
    }
    std::vector<Home> home(fn.nslots);
    int fp_of[4] = {-1, -1, -1, -1};
    int gp_of[2] = {-1, -1};
    int cur_ip = 0;
    bool ctrl = false;
    for (const Insn& in : fn.code) {
      if (in.op == Op::Label || in.op == Op::Jmp || in.op == Op::Br || in.op == Op::BrRange) ctrl = true;
    }
    std::vector<std::vector<int>> reads(fn.nslots);
    {
      auto note_s = [&](int i, uint32_t s) {
        if (s < fn.nslots) reads[s].push_back(i);
      };
      for (int i = 0; i < static_cast<int>(fn.code.size()); ++i) {
        const Insn& in = fn.code[static_cast<size_t>(i)];
        switch (in.op) {
          case Op::Imm:
          case Op::Label:
          case Op::Jmp:
          case Op::Trap:
          case Op::StaticInit:
            break;
          case Op::Ret:
            note_s(i, in.dst);
            break;
          case Op::Call:
            for (uint32_t a : in.args) note_s(i, a);
            break;
          case Op::Mov:
          case Op::Neg:
          case Op::Not:
          case Op::BitNot:
          case Op::Br:
          case Op::BrRange:
          case Op::Load:
          case Op::Addr:
          case Op::Cast:
          case Op::Print:
          case Op::Randf:
            note_s(i, in.lhs);
            break;
          case Op::Store:
            note_s(i, in.lhs);
            note_s(i, in.rhs);
            break;
          default:
            note_s(i, in.lhs);
            note_s(i, in.rhs);
            for (uint32_t a : in.args) note_s(i, a);
            break;
        }
      }
    }
    auto used_from = [&](uint32_t s, int at) {
      if (s >= fn.nslots) return false;
      for (int p : reads[s])
        if (p >= at) return true;
      return false;
    };
    auto spill_fp = [&](int r) {
      int s = fp_of[r];
      if (s < 0 || !home[static_cast<size_t>(s)].dirty) return;
      out += "    movsd %xmm" + std::to_string(8 + r) + ", " + slot(static_cast<uint32_t>(s)) + "\n";
      home[static_cast<size_t>(s)].dirty = false;
    };
    auto spill_gp = [&](int r) {
      int s = gp_of[r];
      if (s < 0 || !home[static_cast<size_t>(s)].dirty) return;
      std::string name = home[static_cast<size_t>(s)].bits >= 64 ? (r == 0 ? "%r12" : "%r14") : (r == 0 ? "%r12d" : "%r14d");
      out += "    mov " + name + ", " + slot(static_cast<uint32_t>(s)) + "\n";
      home[static_cast<size_t>(s)].dirty = false;
    };
    auto barrier = [&]() {
      for (int r = 0; r < 4; ++r) {
        int s = fp_of[r];
        if (s >= 0 && home[static_cast<size_t>(s)].dirty && (ctrl || used_from(static_cast<uint32_t>(s), cur_ip))) spill_fp(r);
        if (s >= 0) {
          home[static_cast<size_t>(s)].fp = -1;
          home[static_cast<size_t>(s)].dirty = false;
        }
        fp_of[r] = -1;
      }
      for (int r = 0; r < 2; ++r) {
        int s = gp_of[r];
        if (s >= 0 && home[static_cast<size_t>(s)].dirty && (ctrl || used_from(static_cast<uint32_t>(s), cur_ip))) spill_gp(r);
        if (s >= 0) {
          home[static_cast<size_t>(s)].gp = -1;
          home[static_cast<size_t>(s)].dirty = false;
        }
        gp_of[r] = -1;
      }
    };
    auto forget = [&](uint32_t s) {
      if (s >= fn.nslots) return;
      Home& h = home[s];
      if (h.fp >= 0) {
        fp_of[h.fp] = -1;
        h.fp = -1;
      }
      if (h.gp >= 0) {
        gp_of[h.gp] = -1;
        h.gp = -1;
      }
      h.dirty = false;
    };
    auto bind_fp = [&](uint32_t dst, int reg) {
      Home& h = home[dst];
      if (h.fp >= 0 && h.fp != reg) fp_of[h.fp] = -1;
      if (h.gp >= 0) {
        gp_of[h.gp] = -1;
        h.gp = -1;
      }
      fp_of[reg] = static_cast<int>(dst);
      h.fp = static_cast<int8_t>(reg);
      h.dirty = true;
      h.bits = 64;
    };
    auto bind_gp = [&](uint32_t dst, int reg, int bits) {
      Home& h = home[dst];
      if (h.gp >= 0 && h.gp != reg) gp_of[h.gp] = -1;
      if (h.fp >= 0) {
        fp_of[h.fp] = -1;
        h.fp = -1;
      }
      gp_of[reg] = static_cast<int>(dst);
      h.gp = static_cast<int8_t>(reg);
      h.dirty = true;
      h.bits = bits >= 64 ? 64 : 32;
    };
    auto alloc_fp = [&](int ex1, int ex2) {
      for (int r = 0; r < 4; ++r)
        if (fp_of[r] < 0 && r != ex1 && r != ex2) return r;
      for (int pass = 0; pass < 2; ++pass) {
        for (int r = 0; r < 4; ++r) {
          if (r == ex1 || r == ex2 || fp_of[r] < 0) continue;
          int s = fp_of[r];
          bool later = used_from(static_cast<uint32_t>(s), cur_ip);
          if (pass == 0 && later) continue;
          if (later) spill_fp(r);
          home[static_cast<size_t>(s)].fp = -1;
          home[static_cast<size_t>(s)].dirty = false;
          fp_of[r] = -1;
          return r;
        }
      }
      return -1;
    };
    auto alloc_gp = [&](int ex1, int ex2) {
      for (int r = 0; r < 2; ++r)
        if (gp_of[r] < 0 && r != ex1 && r != ex2) return r;
      for (int pass = 0; pass < 2; ++pass) {
        for (int r = 0; r < 2; ++r) {
          if (r == ex1 || r == ex2 || gp_of[r] < 0) continue;
          int s = gp_of[r];
          bool later = used_from(static_cast<uint32_t>(s), cur_ip);
          if (pass == 0 && later) continue;
          if (later) spill_gp(r);
          home[static_cast<size_t>(s)].gp = -1;
          home[static_cast<size_t>(s)].dirty = false;
          gp_of[r] = -1;
          return r;
        }
      }
      return -1;
    };
    auto take_fp = [&](uint32_t s) {
      Loc L;
      L.slot = s;
      L.bits = 64;
      if (s >= fn.nslots || pin[s]) return L;
      Home& h = home[s];
      if (h.gp >= 0) {
        spill_gp(h.gp);
        gp_of[h.gp] = -1;
        h.gp = -1;
      }
      if (h.fp < 0) return L;
      L.mem = false;
      L.reg = h.fp;
      return L;
    };
    auto take_gp = [&](uint32_t s, int bits) {
      Loc L;
      L.slot = s;
      L.bits = bits >= 64 ? 64 : 32;
      if (s >= fn.nslots || pin[s]) return L;
      Home& h = home[s];
      if (h.fp >= 0) {
        spill_fp(h.fp);
        fp_of[h.fp] = -1;
        h.fp = -1;
      }
      if (h.gp < 0 || h.bits != L.bits) {
        if (h.gp >= 0) {
          spill_gp(h.gp);
          gp_of[h.gp] = -1;
          h.gp = -1;
        }
        return L;
      }
      L.mem = false;
      L.reg = h.gp;
      return L;
    };
    auto fp_txt = [&](const Loc& L) {
      if (L.mem) return slot(L.slot);
      return std::string("%xmm") + std::to_string(8 + L.reg);
    };
    auto gp_txt = [&](const Loc& L) {
      if (L.mem) return slot(L.slot);
      if (L.bits >= 64) return L.reg == 0 ? std::string("%r12") : std::string("%r14");
      return L.reg == 0 ? std::string("%r12d") : std::string("%r14d");
    };
    auto pick_fp = [&](uint32_t dst, const Loc& L, const Loc& R) {
      int lr = L.mem ? -1 : L.reg;
      int rr = R.mem ? -1 : R.reg;
      if (dst == L.slot && lr >= 0 && lr != rr) return lr;
      if (dst < fn.nslots && !pin[dst] && home[dst].fp >= 0 && home[dst].fp != lr && home[dst].fp != rr) return static_cast<int>(home[dst].fp);
      int got = alloc_fp(lr, rr);
      if (got >= 0) return got;
      return alloc_fp(-1, -1);
    };
    auto pick_gp = [&](uint32_t dst, const Loc& L, const Loc& R, int bits) {
      int lr = L.mem ? -1 : L.reg;
      int rr = R.mem ? -1 : R.reg;
      int want = bits >= 64 ? 64 : 32;
      if (dst == L.slot && lr >= 0 && lr != rr && L.bits == want) return lr;
      if (dst < fn.nslots && !pin[dst] && home[dst].gp >= 0 && home[dst].bits == want && home[dst].gp != lr && home[dst].gp != rr)
        return static_cast<int>(home[dst].gp);
      int got = alloc_gp(lr, rr);
      if (got >= 0) return got;
      return alloc_gp(-1, -1);
    };
    auto gpr = [&](int reg, int bits) {
      if (bits >= 64) return reg == 0 ? std::string("%r12") : std::string("%r14");
      return reg == 0 ? std::string("%r12d") : std::string("%r14d");
    };
    auto fpr = [&](int reg) { return std::string("%xmm") + std::to_string(8 + reg); };
    auto scalar_atom = [&](const Atom* a) {
      return a && (a->name == "i32" || a->name == "i64" || a->name == "bool" || a->name == "f64");
    };
    auto can_cache = [&](const Insn& in) {
      if (in.dst >= fn.nslots) return false;
      if (in.atom && (vec_name(in.atom->name) || in.atom->family == Family::Ternary)) return false;
      if (!scalar_atom(in.atom)) return false;
      switch (in.op) {
        case Op::Imm:
        case Op::Mov:
        case Op::Neg:
          return true;
        case Op::Add:
        case Op::Sub:
        case Op::Mul:
          return true;
        case Op::And:
        case Op::Or:
        case Op::Xor:
        case Op::BitNot:
        case Op::Shl:
        case Op::Shr:
          return !is_f64(in.atom);
        case Op::Not:
          return true;
        case Op::Eq:
        case Op::Ne:
        case Op::Lt:
        case Op::Le:
        case Op::Gt:
        case Op::Ge:
          return in.src && scalar_atom(in.src);
        default:
          return false;
      }
    };
    auto emit_cached = [&](const Insn& in) {
      int wide_bits = in.atom && in.atom->bits >= 64 && !is_f64(in.atom) ? 64 : 32;
      if (in.op == Op::Imm) {
        forget(in.dst);
        if (in.atom && in.atom->bits >= 64) out += "    movabs $" + std::to_string(static_cast<int64_t>(in.imm)) + ", %rax\n";
        else out += "    mov $" + std::to_string(static_cast<int32_t>(in.imm)) + ", %eax\n";
        out += "    mov " + std::string(in.atom && in.atom->bits >= 64 ? "%rax" : "%eax") + ", " + slot(in.dst) + "\n";
        return;
      }
      if (in.op == Op::Mov) {
        if (in.dst == in.lhs) return;
        if (is_f64(in.atom)) {
          Loc L = take_fp(in.lhs);
          if (L.mem && in.lhs < fn.nslots && !pin[in.lhs]) {
            int r = alloc_fp(-1, -1);
            if (r >= 0) {
              out += "    movsd " + slot(in.lhs) + ", " + fpr(r) + "\n";
              bind_fp(in.lhs, r);
              L.mem = false;
              L.reg = r;
            }
          }
          if (!L.mem && !pin[in.dst] && !used_from(in.lhs, cur_ip + 1)) {
            int r = L.reg;
            home[in.lhs].fp = -1;
            home[in.lhs].dirty = false;
            fp_of[r] = -1;
            bind_fp(in.dst, r);
            return;
          }
          if (pin[in.dst]) {
            out += "    movsd " + fp_txt(L) + ", %xmm0\n    movsd %xmm0, " + slot(in.dst) + "\n";
            forget(in.dst);
            return;
          }
          int D = pick_fp(in.dst, L, Loc{});
          if (D < 0) throw Fail("amd64", "no scalar register", in.line, 0);
          if (D != L.reg || L.mem) out += "    movsd " + fp_txt(L) + ", " + fpr(D) + "\n";
          bind_fp(in.dst, D);
          return;
        }
        Loc L = take_gp(in.lhs, wide_bits);
        if (L.mem && in.lhs < fn.nslots && !pin[in.lhs]) {
          int r = alloc_gp(-1, -1);
          if (r >= 0) {
            out += "    mov " + slot(in.lhs) + ", " + gpr(r, wide_bits) + "\n";
            bind_gp(in.lhs, r, wide_bits);
            L.mem = false;
            L.reg = r;
            L.bits = wide_bits;
          }
        }
        if (!L.mem && !pin[in.dst] && L.bits == wide_bits && !used_from(in.lhs, cur_ip + 1)) {
          int r = L.reg;
          home[in.lhs].gp = -1;
          home[in.lhs].dirty = false;
          gp_of[r] = -1;
          bind_gp(in.dst, r, wide_bits);
          return;
        }
        if (pin[in.dst]) {
          out += "    mov " + gp_txt(L) + ", " + (wide_bits >= 64 ? "%rax" : "%eax") + "\n";
          out += "    mov " + std::string(wide_bits >= 64 ? "%rax" : "%eax") + ", " + slot(in.dst) + "\n";
          forget(in.dst);
          return;
        }
        int D = pick_gp(in.dst, L, Loc{}, wide_bits);
        if (D < 0) throw Fail("amd64", "no scalar register", in.line, 0);
        if (D != L.reg || L.mem) out += "    mov " + gp_txt(L) + ", " + gpr(D, wide_bits) + "\n";
        bind_gp(in.dst, D, wide_bits);
        return;
      }
      if (in.op == Op::Add || in.op == Op::Sub || in.op == Op::Mul) {
        const char* how = in.op == Op::Add ? "add" : in.op == Op::Sub ? "sub" : "mul";
        if (is_f64(in.atom)) {
          const char* fhow = in.op == Op::Add ? "addsd" : in.op == Op::Sub ? "subsd" : "mulsd";
          Loc L = take_fp(in.lhs);
          Loc R = take_fp(in.rhs);
          if (pin[in.dst]) {
            int D = pick_fp(fn.nslots, L, R);
            if (D < 0) throw Fail("amd64", "no scalar register", in.line, 0);
            if (L.mem || L.reg != D) out += "    movsd " + fp_txt(L) + ", " + fpr(D) + "\n";
            out += "    " + std::string(fhow) + " " + fp_txt(R) + ", " + fpr(D) + "\n";
            out += "    movsd " + fpr(D) + ", " + slot(in.dst) + "\n";
            if (fp_of[D] >= 0) {
              home[static_cast<size_t>(fp_of[D])].fp = -1;
              fp_of[D] = -1;
            }
            forget(in.dst);
            return;
          }
          bool inplace = in.dst == in.lhs && !L.mem && L.reg != (R.mem ? -1 : R.reg);
          int D = inplace ? L.reg : pick_fp(in.dst, L, R);
          if (D < 0) throw Fail("amd64", "no scalar register", in.line, 0);
          if (!inplace && (L.mem || L.reg != D)) out += "    movsd " + fp_txt(L) + ", " + fpr(D) + "\n";
          out += "    " + std::string(fhow) + " " + fp_txt(R) + ", " + fpr(D) + "\n";
          bind_fp(in.dst, D);
          return;
        }
        const char* ihow = in.op == Op::Mul ? "imul" : how;
        Loc L = take_gp(in.lhs, wide_bits);
        Loc R = take_gp(in.rhs, wide_bits);
        auto gp_finish = [&](int D) {
          if (pin[in.dst]) {
            out += "    mov " + gpr(D, wide_bits) + ", " + slot(in.dst) + "\n";
            if (gp_of[D] >= 0) {
              home[static_cast<size_t>(gp_of[D])].gp = -1;
              gp_of[D] = -1;
            }
            forget(in.dst);
            return;
          }
          bind_gp(in.dst, D, wide_bits);
        };
        if (pin[in.dst]) {
          int D = pick_gp(fn.nslots, L, R, wide_bits);
          if (D < 0) throw Fail("amd64", "no scalar register", in.line, 0);
          if (!R.mem && R.reg == D) R.mem = true;
          if (L.mem || L.reg != D) out += "    mov " + gp_txt(L) + ", " + gpr(D, wide_bits) + "\n";
          out += "    " + std::string(ihow) + " " + gp_txt(R) + ", " + gpr(D, wide_bits) + "\n";
          gp_finish(D);
          return;
        }
        bool inplace = in.dst == in.lhs && !L.mem && L.bits == wide_bits && L.reg != (R.mem ? -1 : R.reg);
        int D = inplace ? L.reg : pick_gp(in.dst, L, R, wide_bits);
        if (D < 0) throw Fail("amd64", "no scalar register", in.line, 0);
        if (!R.mem && R.reg == D) R.mem = true;
        if (!inplace && (L.mem || L.reg != D)) out += "    mov " + gp_txt(L) + ", " + gpr(D, wide_bits) + "\n";
        out += "    " + std::string(ihow) + " " + gp_txt(R) + ", " + gpr(D, wide_bits) + "\n";
        gp_finish(D);
        return;
      }
      if (in.op == Op::And || in.op == Op::Or || in.op == Op::Xor || in.op == Op::BitNot) {
        const char* ihow = in.op == Op::And ? "and" : in.op == Op::Or ? "or" : in.op == Op::Xor ? "xor" : "not";
        Loc L = take_gp(in.lhs, wide_bits);
        Loc R = in.op == Op::BitNot ? Loc{} : take_gp(in.rhs, wide_bits);
        int D = pick_gp(pin[in.dst] ? fn.nslots : in.dst, L, R, wide_bits);
        if (D < 0) throw Fail("amd64", "no scalar register", in.line, 0);
        if (!R.mem && R.reg == D) R.mem = true;
        if (L.mem || L.reg != D) out += "    mov " + gp_txt(L) + ", " + gpr(D, wide_bits) + "\n";
        if (in.op == Op::BitNot) out += "    not " + gpr(D, wide_bits) + "\n";
        else out += "    " + std::string(ihow) + " " + gp_txt(R) + ", " + gpr(D, wide_bits) + "\n";
        if (pin[in.dst]) {
          out += "    mov " + gpr(D, wide_bits) + ", " + slot(in.dst) + "\n";
          if (gp_of[D] >= 0) {
            home[static_cast<size_t>(gp_of[D])].gp = -1;
            gp_of[D] = -1;
          }
          forget(in.dst);
        } else {
          bind_gp(in.dst, D, wide_bits);
        }
        return;
      }
      if (in.op == Op::Neg) {
        if (is_f64(in.atom)) {
          Loc L = take_fp(in.lhs);
          int D = pick_fp(pin[in.dst] ? fn.nslots : in.dst, L, Loc{});
          if (D < 0) throw Fail("amd64", "no scalar register", in.line, 0);
          out += "    xorpd %xmm0, %xmm0\n";
          out += "    movsd " + fp_txt(L) + ", %xmm1\n";
          out += "    subsd %xmm1, %xmm0\n";
          out += "    movsd %xmm0, " + fpr(D) + "\n";
          if (pin[in.dst]) {
            out += "    movsd " + fpr(D) + ", " + slot(in.dst) + "\n";
            if (fp_of[D] >= 0) {
              home[static_cast<size_t>(fp_of[D])].fp = -1;
              fp_of[D] = -1;
            }
            forget(in.dst);
          } else {
            bind_fp(in.dst, D);
          }
          return;
        }
        needs_fail = true;
        Loc L = take_gp(in.lhs, wide_bits);
        out += "    mov " + gp_txt(L) + ", " + std::string(wide_bits >= 64 ? "%rax" : "%eax") + "\n";
        if (wide_bits >= 64) out += "    movabs $-9223372036854775808, %r11\n    cmp %r11, %rax\n";
        else out += "    cmpl $-2147483648, %eax\n";
        out += "    je .Ltp_fail\n";
        out += wide_bits >= 64 ? "    neg %rax\n" : "    neg %eax\n";
        int D = pick_gp(pin[in.dst] ? fn.nslots : in.dst, Loc{}, Loc{}, wide_bits);
        if (D < 0) throw Fail("amd64", "no scalar register", in.line, 0);
        out += "    mov " + std::string(wide_bits >= 64 ? "%rax" : "%eax") + ", " + gpr(D, wide_bits) + "\n";
        if (pin[in.dst]) {
          out += "    mov " + gpr(D, wide_bits) + ", " + slot(in.dst) + "\n";
          if (gp_of[D] >= 0) {
            home[static_cast<size_t>(gp_of[D])].gp = -1;
            gp_of[D] = -1;
          }
          forget(in.dst);
        } else {
          bind_gp(in.dst, D, wide_bits);
        }
        return;
      }
      if (in.op == Op::Shl || in.op == Op::Shr) {
        needs_fail = true;
        Loc L = take_gp(in.lhs, wide_bits);
        Loc R = take_gp(in.rhs, 32);
        out += "    mov " + gp_txt(R) + ", %ecx\n";
        out += "    cmpl $" + std::to_string(in.atom->bits) + ", %ecx\n";
        out += "    jae .Ltp_fail\n";
        int D = pick_gp(pin[in.dst] ? fn.nslots : in.dst, L, Loc{}, wide_bits);
        if (D < 0) throw Fail("amd64", "no scalar register", in.line, 0);
        if (L.mem || L.reg != D) out += "    mov " + gp_txt(L) + ", " + gpr(D, wide_bits) + "\n";
        out += in.op == Op::Shl ? "    shl %cl, " : "    sar %cl, ";
        out += gpr(D, wide_bits) + "\n";
        if (pin[in.dst]) {
          out += "    mov " + gpr(D, wide_bits) + ", " + slot(in.dst) + "\n";
          if (gp_of[D] >= 0) {
            home[static_cast<size_t>(gp_of[D])].gp = -1;
            gp_of[D] = -1;
          }
          forget(in.dst);
        } else {
          bind_gp(in.dst, D, wide_bits);
        }
        return;
      }
      if (in.op == Op::Not || in.op == Op::Eq || in.op == Op::Ne || in.op == Op::Lt || in.op == Op::Le || in.op == Op::Gt ||
          in.op == Op::Ge) {
        bool fcmp = in.op != Op::Not && in.src && in.src->family == Family::Float;
        if (fcmp) {
          Loc L = take_fp(in.lhs);
          Loc R = take_fp(in.rhs);
          if (L.mem) {
            out += "    movsd " + fp_txt(L) + ", %xmm0\n";
            out += "    ucomisd " + fp_txt(R) + ", %xmm0\n";
          } else {
            out += "    ucomisd " + fp_txt(R) + ", " + fp_txt(L) + "\n";
          }
          const char* set = "sete";
          if (in.op == Op::Ne) set = "setne";
          if (in.op == Op::Lt) set = "setb";
          if (in.op == Op::Le) set = "setbe";
          if (in.op == Op::Gt) set = "seta";
          if (in.op == Op::Ge) set = "setae";
          out += "    " + std::string(set) + " %al\n";
          if (in.op == Op::Ne) out += "    setp %cl\n    or %cl, %al\n";
          else if (in.op != Op::Gt && in.op != Op::Ge) out += "    setnp %cl\n    and %cl, %al\n";
        } else if (in.op == Op::Not) {
          Loc L = take_gp(in.lhs, 32);
          out += "    cmpl $0, " + gp_txt(L) + "\n";
          out += "    sete %al\n";
        } else {
          int sb = in.src && in.src->bits >= 64 ? 64 : 32;
          Loc L = take_gp(in.lhs, sb);
          Loc R = take_gp(in.rhs, sb);
          if (L.mem) {
            out += "    mov " + gp_txt(L) + ", " + std::string(sb >= 64 ? "%rax" : "%eax") + "\n";
            out += "    cmp " + gp_txt(R) + ", " + std::string(sb >= 64 ? "%rax" : "%eax") + "\n";
          } else {
            out += "    cmp " + gp_txt(R) + ", " + gp_txt(L) + "\n";
          }
          const char* set = "sete";
          if (in.op == Op::Ne) set = "setne";
          if (in.op == Op::Lt) set = "setl";
          if (in.op == Op::Le) set = "setle";
          if (in.op == Op::Gt) set = "setg";
          if (in.op == Op::Ge) set = "setge";
          out += "    " + std::string(set) + " %al\n";
        }
        out += "    movzbl %al, %eax\n";
        int D = pick_gp(pin[in.dst] ? fn.nslots : in.dst, Loc{}, Loc{}, 32);
        if (D < 0) throw Fail("amd64", "no scalar register", in.line, 0);
        out += "    mov %eax, " + gpr(D, 32) + "\n";
        if (pin[in.dst]) {
          out += "    mov " + gpr(D, 32) + ", " + slot(in.dst) + "\n";
          if (gp_of[D] >= 0) {
            home[static_cast<size_t>(gp_of[D])].gp = -1;
            gp_of[D] = -1;
          }
          forget(in.dst);
        } else {
          bind_gp(in.dst, D, 32);
        }
        return;
      }
      throw Fail("amd64", "no scalar register", in.line, 0);
    };
    for (const Insn& in : fn.code) {
      cur_ip = static_cast<int>(&in - fn.code.data());
      mx_reads(in);
      if (can_cache(in)) {
        emit_cached(in);
        mx_writes(in);
        continue;
      }
      barrier();
      if (in.op == Op::Label) {
        out += lab(in.imm) + ":\n";
        continue;
      }
      if (in.op == Op::Jmp) {
        out += "    jmp " + lab(in.imm) + "\n";
        continue;
      }
      if (in.op == Op::Br) {
        out += "    cmpl $0, " + slot(in.lhs) + "\n";
        out += "    je " + lab(in.imm) + "\n";
        continue;
      }
      bool wide = in.atom && in.atom->bits == 64 && !is_f64(in.atom);
      const char* reg = wide ? "%rax" : "%eax";
      auto binary = [&](const char* how) {
        out += "    mov " + slot(in.lhs) + ", " + reg + "\n";
        out += "    " + std::string(how) + " " + slot(in.rhs) + ", " + reg + "\n";
        out += "    mov " + std::string(reg) + ", " + slot(in.dst) + "\n";
      };
      switch (in.op) {
        case Op::Imm:
          if (in.atom && in.atom->bits == 64) out += "    movabs $" + std::to_string(static_cast<int64_t>(in.imm)) + ", %rax\n";
          else out += "    mov $" + std::to_string(static_cast<int32_t>(in.imm)) + ", %eax\n";
          out += "    mov " + std::string(in.atom && in.atom->bits == 64 ? "%rax" : "%eax") + ", " + slot(in.dst) + "\n";
          break;
        case Op::Mov:
          if (is_f64(in.atom) || (in.atom && in.atom->bits == 64)) {
            out += "    mov " + slot(in.lhs) + ", %rax\n";
            out += "    mov %rax, " + slot(in.dst) + "\n";
          } else {
            out += "    mov " + slot(in.lhs) + ", %eax\n";
            out += "    mov %eax, " + slot(in.dst) + "\n";
          }
          break;
        case Op::Add:
          if (in.atom && vec_name(in.atom->name)) {
            emit_vec(in, in.atom->name == "f64x4" ? "vaddpd" : in.atom->name == "i64x4" ? "vpaddq" : "vpaddd");
            break;
          }
          if (trit(in, "add")) break;
          if (is_f64(in.atom)) fbin(in, "addsd");
          else binary("add");
          break;
        case Op::Sub:
          if (in.atom && vec_name(in.atom->name)) {
            emit_vec(in, in.atom->name == "f64x4" ? "vsubpd" : in.atom->name == "i64x4" ? "vpsubq" : "vpsubd");
            break;
          }
          if (trit(in, "sub")) break;
          if (is_f64(in.atom)) fbin(in, "subsd");
          else binary("sub");
          break;
        case Op::Mul:
          if (in.atom && vec_name(in.atom->name)) {
            emit_vec(in, in.atom->name == "f64x4" ? "vmulpd" : in.atom->name == "i64x4" ? "vpmullq" : "vpmulld");
            break;
          }
          if (is_f64(in.atom)) fbin(in, "mulsd");
          else binary("imul");
          break;
        case Op::And:
          binary("and");
          break;
        case Op::Or:
          binary("or");
          break;
        case Op::Xor:
          binary("xor");
          break;
        case Op::Div:
        case Op::Rem: {
          if (is_f64(in.atom)) {
            if (in.op != Op::Div) throw Fail("amd64", "no row for this opcode yet", in.line, 0);
            needs_fail = true;
            std::string skip = ".Lchk" + std::to_string(chk++);
            std::string dodiv = ".Lchk" + std::to_string(chk++);
            out += "    movsd " + slot(in.rhs) + ", %xmm1\n";
            out += "    xorpd %xmm0, %xmm0\n";
            out += "    ucomisd %xmm0, %xmm1\n";
            out += "    jp " + dodiv + "\n";
            out += "    jne " + dodiv + "\n";
            if (fn.divzero == 0) {
              out += "    jmp .Ltp_fail\n";
            } else if (fn.divzero == 2) {
              out += "    movabs $9223372036854775807, %rax\n";
              out += "    mov %rax, " + slot(in.dst) + "\n";
              out += "    jmp " + skip + "\n";
            } else {
              out += "    movsd %xmm0, " + slot(in.dst) + "\n";
              out += "    jmp " + skip + "\n";
            }
            out += dodiv + ":\n";
            fbin(in, "divsd");
            out += skip + ":\n";
            break;
          }
          bool srcwide = in.atom->bits == 64;
          needs_fail = true;
          std::string skip = ".Lchk" + std::to_string(chk++);
          out += "    cmp" + std::string(srcwide ? "q" : "l") + " $0, " + slot(in.rhs) + "\n";
          out += "    je .Ltp_fail\n";
          out += "    mov " + slot(in.lhs) + ", " + reg + "\n";
          out += "    cmp" + std::string(srcwide ? "q" : "l") + " $-1, " + slot(in.rhs) + "\n";
          out += "    jne " + skip + "\n";
          if (srcwide) out += "    movabs $-9223372036854775808, %r11\n    cmp %r11, %rax\n";
          else out += "    cmpl $-2147483648, %eax\n";
          out += "    je .Ltp_fail\n";
          out += skip + ":\n";
          out += "    mov " + slot(in.lhs) + ", " + reg + "\n";
          out += srcwide ? "    cqo\n    idivq " : "    cdq\n    idivl ";
          out += slot(in.rhs) + "\n";
          out += "    mov " + std::string(in.op == Op::Div ? reg : (srcwide ? "%rdx" : "%edx")) + ", " + slot(in.dst) + "\n";
          break;
        }
        case Op::FloorDiv: {
          if (is_f64(in.atom)) {
            needs_fail = true;
            std::string skip = ".Lchk" + std::to_string(chk++);
            std::string dodiv = ".Lchk" + std::to_string(chk++);
            out += "    movsd " + slot(in.rhs) + ", %xmm1\n";
            out += "    xorpd %xmm0, %xmm0\n";
            out += "    ucomisd %xmm0, %xmm1\n";
            out += "    jp " + dodiv + "\n";
            out += "    jne " + dodiv + "\n";
            if (fn.divzero == 0) {
              out += "    jmp .Ltp_fail\n";
            } else if (fn.divzero == 2) {
              out += "    movabs $9223372036854775807, %rax\n";
              out += "    mov %rax, " + slot(in.dst) + "\n";
              out += "    jmp " + skip + "\n";
            } else {
              out += "    movsd %xmm0, " + slot(in.dst) + "\n";
              out += "    jmp " + skip + "\n";
            }
            out += dodiv + ":\n";
            fbin(in, "divsd");
            out += "    movsd " + slot(in.dst) + ", %xmm0\n";
            out += "    roundsd $1, %xmm0, %xmm0\n";
            out += "    movsd %xmm0, " + slot(in.dst) + "\n";
            out += skip + ":\n";
            break;
          }
          bool srcwide = in.atom->bits == 64;
          needs_fail = true;
          std::string skip = ".Lchk" + std::to_string(chk++);
          std::string store = ".Lchk" + std::to_string(chk++);
          out += "    cmp" + std::string(srcwide ? "q" : "l") + " $0, " + slot(in.rhs) + "\n";
          out += "    je .Ltp_fail\n";
          out += "    mov " + slot(in.lhs) + ", " + reg + "\n";
          out += "    cmp" + std::string(srcwide ? "q" : "l") + " $-1, " + slot(in.rhs) + "\n";
          out += "    jne " + skip + "\n";
          if (srcwide) out += "    movabs $-9223372036854775808, %r11\n    cmp %r11, %rax\n";
          else out += "    cmpl $-2147483648, %eax\n";
          out += "    je .Ltp_fail\n";
          out += skip + ":\n";
          out += "    mov " + slot(in.lhs) + ", " + reg + "\n";
          out += srcwide ? "    cqo\n    idivq " : "    cdq\n    idivl ";
          out += slot(in.rhs) + "\n";
          out += srcwide ? "    test %rdx, %rdx\n" : "    test %edx, %edx\n";
          out += "    jz " + store + "\n";
          if (srcwide) {
            out += "    mov " + slot(in.lhs) + ", %r10\n";
            out += "    xor " + slot(in.rhs) + ", %r10\n";
          } else {
            out += "    mov " + slot(in.lhs) + ", %r10d\n";
            out += "    xor " + slot(in.rhs) + ", %r10d\n";
          }
          out += "    jns " + store + "\n";
          out += srcwide ? "    dec %rax\n" : "    dec %eax\n";
          out += store + ":\n";
          out += "    mov " + std::string(reg) + ", " + slot(in.dst) + "\n";
          break;
        }
        case Op::Pow: {
          if (is_f64(in.atom)) {
            out += "    movsd " + slot(in.lhs) + ", %xmm0\n";
            out += "    movsd " + slot(in.rhs) + ", %xmm1\n";
            out += "    call pow@PLT\n";
            out += "    movsd %xmm0, " + slot(in.dst) + "\n";
            break;
          }
          bool srcwide = in.atom->bits == 64;
          needs_fail = true;
          std::string done = ".Lchk" + std::to_string(chk++);
          std::string nz = ".Lchk" + std::to_string(chk++);
          std::string nb0 = ".Lchk" + std::to_string(chk++);
          std::string n1 = ".Lchk" + std::to_string(chk++);
          std::string nm1 = ".Lchk" + std::to_string(chk++);
          std::string odd = ".Lchk" + std::to_string(chk++);
          std::string loop = ".Lchk" + std::to_string(chk++);
          out += "    mov " + slot(in.rhs) + ", " + std::string(srcwide ? "%rcx" : "%ecx") + "\n";
          out += srcwide ? "    cmpq $0, %rcx\n" : "    cmpl $0, %ecx\n";
          out += "    jl .Ltp_fail\n";
          out += srcwide ? "    jne " + nz + "\n" : "    jne " + nz + "\n";
          out += srcwide ? "    movq $1, %rax\n" : "    movl $1, %eax\n";
          out += "    jmp " + done + "\n";
          out += nz + ":\n";
          out += "    mov " + slot(in.lhs) + ", " + reg + "\n";
          out += srcwide ? "    cmpq $0, %rax\n" : "    cmpl $0, %eax\n";
          out += "    jne " + nb0 + "\n";
          out += srcwide ? "    xor %rax, %rax\n" : "    xor %eax, %eax\n";
          out += "    jmp " + done + "\n";
          out += nb0 + ":\n";
          out += srcwide ? "    cmpq $1, %rax\n" : "    cmpl $1, %eax\n";
          out += "    jne " + n1 + "\n";
          out += srcwide ? "    movq $1, %rax\n" : "    movl $1, %eax\n";
          out += "    jmp " + done + "\n";
          out += n1 + ":\n";
          out += srcwide ? "    cmpq $-1, %rax\n" : "    cmpl $-1, %eax\n";
          out += "    jne " + nm1 + "\n";
          out += srcwide ? "    testq $1, %rcx\n" : "    testl $1, %ecx\n";
          out += "    jnz " + odd + "\n";
          out += srcwide ? "    movq $1, %rax\n" : "    movl $1, %eax\n";
          out += "    jmp " + done + "\n";
          out += odd + ":\n";
          out += srcwide ? "    movq $-1, %rax\n" : "    movl $-1, %eax\n";
          out += "    jmp " + done + "\n";
          out += nm1 + ":\n";
          out += "    cmp" + std::string(srcwide ? "q" : "l") + " $" + std::to_string(in.atom->bits) + ", " +
                 std::string(srcwide ? "%rcx" : "%ecx") + "\n";
          out += "    jg .Ltp_fail\n";
          out += "    mov " + std::string(reg) + ", " + std::string(srcwide ? "%r11" : "%r11d") + "\n";
          out += srcwide ? "    movq $1, %rax\n" : "    movl $1, %eax\n";
          out += loop + ":\n";
          out += srcwide ? "    imulq %r11, %rax\n" : "    imull %r11d, %eax\n";
          out += "    jo .Ltp_fail\n";
          out += srcwide ? "    decq %rcx\n" : "    decl %ecx\n";
          out += "    jnz " + loop + "\n";
          out += done + ":\n";
          out += "    mov " + std::string(reg) + ", " + slot(in.dst) + "\n";
          break;
        }
        case Op::Shl:
        case Op::Shr:
          needs_fail = true;
          out += "    mov " + slot(in.rhs) + ", %ecx\n";
          out += "    cmpl $" + std::to_string(in.atom->bits) + ", %ecx\n";
          out += "    jae .Ltp_fail\n";
          out += "    mov " + slot(in.lhs) + ", " + reg + "\n";
          out += in.op == Op::Shl ? "    shl %cl, " : "    sar %cl, ";
          out += std::string(reg) + "\n";
          out += "    mov " + std::string(reg) + ", " + slot(in.dst) + "\n";
          break;
        case Op::Neg:
          if (trit(in, "neg")) break;
          if (is_f64(in.atom)) {
            out += "    xorpd %xmm0, %xmm0\n";
            out += "    movsd " + slot(in.lhs) + ", %xmm1\n";
            out += "    subsd %xmm1, %xmm0\n";
            out += "    movsd %xmm0, " + slot(in.dst) + "\n";
            break;
          }
          needs_fail = true;
          out += "    mov " + slot(in.lhs) + ", " + reg + "\n";
          if (wide) out += "    movabs $-9223372036854775808, %r11\n    cmp %r11, %rax\n";
          else out += "    cmpl $-2147483648, %eax\n";
          out += "    je .Ltp_fail\n";
          out += "    neg " + std::string(reg) + "\n";
          out += "    mov " + std::string(reg) + ", " + slot(in.dst) + "\n";
          break;
        case Op::BitNot:
          out += "    mov " + slot(in.lhs) + ", " + reg + "\n";
          out += "    not " + std::string(reg) + "\n";
          out += "    mov " + std::string(reg) + ", " + slot(in.dst) + "\n";
          break;
        case Op::BrRange: {
          uint64_t mask = wide ? ~0ull : 0xffffffffull;
          uint64_t lo = in.imm_lo & mask;
          uint64_t span = (in.imm_hi - in.imm_lo) & mask;
          out += "    mov " + slot(in.lhs) + ", " + reg + "\n";
          if (wide) {
            out += "    movabs $" + std::to_string(static_cast<int64_t>(lo)) + ", %r11\n";
            out += "    sub %r11, %rax\n";
            out += "    movabs $" + std::to_string(static_cast<int64_t>(span)) + ", %r11\n";
            out += "    cmp %r11, %rax\n";
          } else {
            out += "    subl $" + std::to_string(static_cast<int32_t>(lo)) + ", %eax\n";
            out += "    cmpl $" + std::to_string(static_cast<int32_t>(span)) + ", %eax\n";
          }
          out += "    ja " + lab(in.imm) + "\n";
          break;
        }
        case Op::Call: {
          const BcFunc& callee = prog.fns[in.imm];
          if (in.args.size() > 14) throw Fail("amd64", "more than 6 arguments", in.line, 0);
          if (in.args.size() != callee.shape.inputs.size()) throw Fail("amd64", "argument count", in.line, 0);
          int ai = 0;
          int ax = 0;
          for (size_t i = 0; i < in.args.size(); ++i) {
            const Atom* atom = callee.shape.inputs[i].atom;
            if (is_f64(atom)) {
              if (ax >= 8) throw Fail("amd64", "more than 6 arguments", in.line, 0);
              out += "    movsd " + slot(in.args[i]) + ", " + xmm[ax] + "\n";
              ++ax;
              continue;
            }
            if (ai >= 6) throw Fail("amd64", "more than 6 arguments", in.line, 0);
            bool argwide = atom->bits == 64 || atom->family == Family::Pointer;
            const char* to = argwide ? r64[ai] : r32[ai];
            out += "    mov " + slot(in.args[i]) + ", " + to + "\n";
            ++ai;
          }
          out += "    call " + callee.shape.name + "\n";
          if (in.atom && in.dst < fn.nslots) {
            if (is_f64(in.atom)) out += "    movsd %xmm0, " + slot(in.dst) + "\n";
            else {
              bool retwide = in.atom->bits == 64 || in.atom->family == Family::Pointer;
              out += "    mov " + std::string(retwide ? "%rax" : "%eax") + ", " + slot(in.dst) + "\n";
            }
          }
          break;
        }
        case Op::Threads:
          needs_fail = true;
          out += "    mov $84, %edi\n    call sysconf@PLT\n    cmp $1, %rax\n    jl .Ltp_fail\n";
          out += "    mov %eax, " + slot(in.dst) + "\n";
          break;
        case Op::Freemem:
          needs_fail = true;
          out += "    sub $16, %rsp\n    mov $30, %edi\n    call sysconf@PLT\n    mov %rax, (%rsp)\n";
          out += "    mov $86, %edi\n    call sysconf@PLT\n    mov (%rsp), %rcx\n    add $16, %rsp\n";
          out += "    cmp $0, %rax\n    jl .Ltp_fail\n    cmp $0, %rcx\n    jl .Ltp_fail\n";
          out += "    imul %rcx, %rax\n    mov %rax, " + slot(in.dst) + "\n";
          break;
        case Op::Mutate:
          throw Fail("amd64", "mutate is a host fork", in.line, 0);
        case Op::Replace:
          throw Fail("amd64", "replace is a jit hook", in.line, 0);
        case Op::Rollback:
          throw Fail("amd64", "rollback is a host record", in.line, 0);
        case Op::Annot:
          throw Fail("amd64", "annot is a host record", in.line, 0);
        case Op::Addr:
          out += "    lea " + slot(in.lhs) + ", %rax\n    mov %rax, " + slot(in.dst) + "\n";
          break;
        case Op::Load: {
          bool widev = in.atom && in.atom->bits == 64;
          out += "    mov " + slot(in.lhs) + ", %rax\n";
          if (any_mutex) {
            needs_fail = true;
            out += "    mov %rax, %rdi\n    call .Ltp_mx_check\n";
          }
          out += widev ? "    mov (%rax), %rax\n" : "    mov (%rax), %eax\n";
          out += "    mov " + std::string(widev ? "%rax" : "%eax") + ", " + slot(in.dst) + "\n";
          break;
        }
        case Op::Store: {
          bool widev = in.atom && in.atom->bits == 64;
          out += "    mov " + slot(in.lhs) + ", %rax\n";
          if (any_mutex) {
            needs_fail = true;
            out += "    mov %rax, %rdi\n    call .Ltp_mx_arm\n";
          }
          out += "    mov " + slot(in.rhs) + ", " + (widev ? "%rcx" : "%ecx") + "\n";
          out += widev ? "    mov %rcx, (%rax)\n" : "    mov %ecx, (%rax)\n";
          break;
        }
        case Op::Eq:
        case Op::Ne:
        case Op::Lt:
        case Op::Le:
        case Op::Gt:
        case Op::Ge:
        case Op::Not: {
          if (in.op != Op::Not && in.src && in.src->family == Family::Float) {
            out += "    movsd " + slot(in.lhs) + ", %xmm0\n";
            out += "    ucomisd " + slot(in.rhs) + ", %xmm0\n";
            const char* set = "sete";
            if (in.op == Op::Ne) set = "setne";
            if (in.op == Op::Lt) set = "setb";
            if (in.op == Op::Le) set = "setbe";
            if (in.op == Op::Gt) set = "seta";
            if (in.op == Op::Ge) set = "setae";
            out += "    " + std::string(set) + " %al\n";
            /* Unordered (NaN) sets PF. eq/lt/le are false then. ne is true.
               gt and ge already come out false because CF is set. */
            if (in.op == Op::Ne) {
              out += "    setp %cl\n    or %cl, %al\n";
            } else if (in.op != Op::Gt && in.op != Op::Ge) {
              out += "    setnp %cl\n    and %cl, %al\n";
            }
            out += "    movzbl %al, %eax\n";
            out += "    mov %eax, " + slot(in.dst) + "\n";
            break;
          }
          bool srcwide = in.src && in.src->bits == 64;
          const char* sreg = srcwide ? "%rax" : "%eax";
          if (in.op == Op::Not) {
            out += "    cmpl $0, " + slot(in.lhs) + "\n";
          } else {
            out += "    mov " + slot(in.lhs) + ", " + sreg + "\n";
            out += "    cmp " + slot(in.rhs) + ", " + sreg + "\n";
          }
          const char* set = "sete";
          if (in.op == Op::Ne) set = "setne";
          if (in.op == Op::Lt) set = "setl";
          if (in.op == Op::Le) set = "setle";
          if (in.op == Op::Gt) set = "setg";
          if (in.op == Op::Ge) set = "setge";
          out += "    " + std::string(set) + " %al\n    movzbl %al, %eax\n";
          out += "    mov %eax, " + slot(in.dst) + "\n";
          break;
        }
        case Op::Ret:
          if (is_f64(in.atom)) out += "    movsd " + slot(in.dst) + ", %xmm0\n";
          else out += "    mov " + slot(in.dst) + ", " + std::string(in.atom && in.atom->bits == 64 ? "%rax" : "%eax") + "\n";
          if (pop_mx) out += "    call .Ltp_mx_pop\n";
          if (pop_ext) out += "    call .Ltp_ext_pop\n";
          out += "    mov -8(%rbp), %r12\n    mov -16(%rbp), %r14\n";
          out += "    leave\n    ret\n";
          break;
        case Op::Cast: {
          if (in.src && in.src->family == Family::Ternary && in.atom &&
              (in.atom->family == Family::SignedInt || in.atom->family == Family::UnsignedInt)) {
            out += "    mov " + slot(in.lhs) + ", %rdi\n";
            out += "    mov $" + std::to_string(in.src->bits / 2) + ", %esi\n";
            out += "    call tp_trit_to_int@PLT\n";
            out += "    mov %rax, " + slot(in.dst) + "\n";
            break;
          }
          if (in.atom && in.atom->family == Family::Ternary && in.src &&
              (in.src->family == Family::SignedInt || in.src->family == Family::UnsignedInt)) {
            if (in.src->bits >= 64) out += "    mov " + slot(in.lhs) + ", %rdi\n";
            else out += "    movslq " + slot(in.lhs) + ", %rdi\n";
            out += "    mov $" + std::to_string(in.atom->bits / 2) + ", %esi\n";
            out += "    call tp_int_to_trit@PLT\n";
            out += "    mov %rax, " + slot(in.dst) + "\n";
            break;
          }
          bool to_f = is_f64(in.atom);
          bool from_int = in.src && (in.src->family == Family::SignedInt || in.src->family == Family::UnsignedInt);
          if (to_f && from_int) {
            if (in.src->bits >= 64) {
              out += "    mov " + slot(in.lhs) + ", %rax\n";
              out += "    cvtsi2sdq %rax, %xmm0\n";
            } else if (in.src->family == Family::UnsignedInt) {
              out += "    mov " + slot(in.lhs) + ", %eax\n";
              out += "    cvtsi2sdq %rax, %xmm0\n";
            } else {
              out += "    mov " + slot(in.lhs) + ", %eax\n";
              out += "    cvtsi2sdl %eax, %xmm0\n";
            }
            out += "    movsd %xmm0, " + slot(in.dst) + "\n";
            break;
          }
          if (from_int && in.atom && in.atom->family == Family::SignedInt && in.src->bits < 64 && in.atom->bits == 64) {
            out += "    movslq " + slot(in.lhs) + ", %rax\n";
            out += "    mov %rax, " + slot(in.dst) + "\n";
            break;
          }
          throw Fail("amd64", "no row for this opcode yet", in.line, 0);
        }
        case Op::SlotAdd:
          out += "    mov " + slot(in.lhs) + ", %rax\n";
          out += "    mov " + slot(in.rhs) + ", %rcx\n";
          out += "    shl $3, %rcx\n";
          out += "    sub %rcx, %rax\n";
          out += "    mov %rax, " + slot(in.dst) + "\n";
          break;
        case Op::Clock:
          out += "    sub $32, %rsp\n";
          out += "    mov $1, %edi\n";
          out += "    lea (%rsp), %rsi\n";
          out += "    call clock_gettime@PLT\n";
          out += "    cvtsi2sdq (%rsp), %xmm0\n";
          out += "    cvtsi2sdq 8(%rsp), %xmm1\n";
          out += "    movabs $" + nano_imm + ", %rax\n";
          out += "    movq %rax, %xmm2\n";
          out += "    mulsd %xmm2, %xmm1\n";
          out += "    addsd %xmm1, %xmm0\n";
          out += "    movsd %xmm0, " + slot(in.dst) + "\n";
          out += "    add $32, %rsp\n";
          break;
        case Op::Watch: {
          saw_host = true;
          int id = static_cast<int>(strs.size());
          strs.push_back(in.note);
          out += "    lea .Ltp_fmt_w(%rip), %rdi\n";
          out += "    lea .Ltp_s" + std::to_string(id) + "(%rip), %rsi\n";
          out += "    movsd " + slot(in.lhs) + ", %xmm0\n";
          out += "    movsd " + slot(in.rhs) + ", %xmm1\n";
          out += "    mov $2, %al\n";
          out += "    call printf@PLT\n";
          break;
        }
        case Op::SaveBmp: {
          saw_host = true;
          saw_bmp = true;
          int id = static_cast<int>(strs.size());
          strs.push_back(in.note);
          out += "    mov " + slot(in.lhs) + ", %rdi\n";
          out += "    movslq " + slot(in.args[0]) + ", %rsi\n";
          out += "    movslq " + slot(in.args[1]) + ", %rdx\n";
          out += "    lea .Ltp_s" + std::to_string(id) + "(%rip), %rcx\n";
          out += "    mov $" + std::to_string(static_cast<unsigned>(in.imm)) + ", %r8\n";
          out += "    call .Ltp_save_bmp\n";
          if (in.imm_hi) {
            needs_fail = true;
            out += "    test %eax, %eax\n    jz .Ltp_fail\n";
          } else {
            out += "    mov %eax, " + slot(in.dst) + "\n";
          }
          break;
        }
        case Op::LoadBytes: {
          saw_host = true;
          saw_load = true;
          int id = static_cast<int>(strs.size());
          strs.push_back(in.note);
          out += "    mov " + slot(in.lhs) + ", %rdi\n";
          out += "    mov $" + std::to_string(in.imm) + ", %rsi\n";
          out += "    lea .Ltp_s" + std::to_string(id) + "(%rip), %rdx\n";
          out += "    mov $" + std::to_string(in.imm_lo) + ", %rcx\n";
          out += "    call .Ltp_load_bytes\n";
          out += "    mov %eax, " + slot(in.dst) + "\n";
          break;
        }
        case Op::LoadBmp: {
          saw_host = true;
          saw_load = true;
          int id = static_cast<int>(strs.size());
          strs.push_back(in.note);
          out += "    mov " + slot(in.lhs) + ", %rdi\n";
          out += "    mov $" + std::to_string(in.imm) + ", %rsi\n";
          out += "    lea .Ltp_s" + std::to_string(id) + "(%rip), %rdx\n";
          out += "    call .Ltp_load_bmp\n";
          break;
        }
        case Op::Print: {
          saw_host = true;
          if (in.atom && (in.atom->family == Family::Bool || in.atom->name == "bool")) {
            std::string yes = ".Lpb" + std::to_string(chk++);
            std::string no = ".Lpb" + std::to_string(chk++);
            out += "    cmpl $0, " + slot(in.lhs) + "\n";
            out += "    je " + no + "\n";
            out += "    lea .Ltp_true(%rip), %rdi\n";
            out += "    jmp " + yes + "\n";
            out += no + ":\n    lea .Ltp_false(%rip), %rdi\n";
            out += yes + ":\n    xor %eax, %eax\n    call printf@PLT\n";
            break;
          }
          if (is_f64(in.atom)) {
            out += "    lea .Ltp_fmt_f(%rip), %rdi\n";
            out += "    movsd " + slot(in.lhs) + ", %xmm0\n";
            out += "    mov $1, %al\n";
            out += "    call printf@PLT\n";
            break;
          }
          if (in.atom && in.atom->bits == 64) {
            out += "    lea .Ltp_fmt_ll(%rip), %rdi\n";
            out += "    mov " + slot(in.lhs) + ", %rsi\n";
            out += "    xor %eax, %eax\n    call printf@PLT\n";
            break;
          }
          out += "    lea .Ltp_fmt_d(%rip), %rdi\n";
          out += "    mov " + slot(in.lhs) + ", %esi\n";
          out += "    xor %eax, %eax\n    call printf@PLT\n";
          break;
        }
        case Op::Fork: {
          saw_fork = true;
          const BcFunc& callee = prog.fns[in.imm];
          if (in.args.size() + 1 != callee.shape.inputs.size()) throw Fail("amd64", "argument count", in.line, 0);
          out += "    movslq " + slot(in.lhs) + ", %rax\n";
          out += "    mov %rax, .Ltp_fork_n+" + std::to_string(8 * in.imm) + "(%rip)\n";
          for (size_t i = 0; i < in.args.size(); ++i) {
            const Atom* atom = callee.shape.inputs[i + 1].atom;
            if (atom && atom->bits < 64 && atom->family != Family::Pointer && !is_f64(atom)) {
              out += "    movslq " + slot(in.args[i]) + ", %rax\n";
            } else {
              out += "    mov " + slot(in.args[i]) + ", %rax\n";
            }
            size_t off = 8 * 8 * static_cast<size_t>(in.imm) + 8 * i;
            out += "    mov %rax, .Ltp_fork_x+" + std::to_string(off) + "(%rip)\n";
          }
          break;
        }
        case Op::Start: {
          saw_fork = true;
          needs_fail = true;
          const BcFunc& callee = prog.fns[in.imm];
          std::string offn = std::to_string(8 * in.imm);
          out += "    mov .Ltp_fork_n+" + offn + "(%rip), %rax\n";
          out += "    cmp $1, %rax\n    jl .Ltp_fail\n";
          out += "    cmp $64, %rax\n    jg .Ltp_fail\n";
          if (pure_lane(prog, static_cast<uint32_t>(in.imm))) {
            saw_lane = true;
            std::string head = ".Llane" + std::to_string(run_n);
            std::string made = ".Llanem" + std::to_string(run_n);
            std::string join = ".Llanej" + std::to_string(run_n);
            std::string joined = ".Llanejd" + std::to_string(run_n);
            std::string sum = ".Llanes" + std::to_string(run_n);
            std::string done = ".Llaned" + std::to_string(run_n);
            ++run_n;
            out += "    push %r12\n    push %r13\n    push %r14\n    push %r15\n";
            out += "    mov %rax, %r12\n";
            out += "    sub $2560, %rsp\n";
            out += "    mov %rsp, %r13\n";
            out += "    lea 2048(%rsp), %r14\n";
            out += "    xor %r15, %r15\n";
            out += head + ":\n    cmp %r12, %r15\n    jge " + made + "\n";
            out += "    mov %r15, %rax\n    shl $5, %rax\n    lea (%r13,%rax), %rdi\n";
            out += "    lea " + callee.shape.name + "(%rip), %rax\n";
            out += "    mov %rax, (%rdi)\n";
            out += "    mov %r15, 8(%rdi)\n";
            out += "    mov %rdi, %rcx\n";
            out += "    mov %r15, %rax\n    shl $3, %rax\n    lea (%r14,%rax), %rdi\n";
            out += "    xor %esi, %esi\n";
            out += "    lea .Ltp_lane_go(%rip), %rdx\n";
            out += "    xor %eax, %eax\n";
            out += "    call pthread_create@PLT\n";
            out += "    test %eax, %eax\n    jnz .Ltp_fail\n";
            out += "    inc %r15\n    jmp " + head + "\n";
            out += made + ":\n    xor %r15, %r15\n";
            out += join + ":\n    cmp %r12, %r15\n    jge " + joined + "\n";
            out += "    mov %r15, %rax\n    shl $3, %rax\n    mov (%r14,%rax), %rdi\n";
            out += "    xor %esi, %esi\n";
            out += "    call pthread_join@PLT\n";
            out += "    inc %r15\n    jmp " + join + "\n";
            out += joined + ":\n    xorpd %xmm0, %xmm0\n    xor %r15, %r15\n";
            out += sum + ":\n    cmp %r12, %r15\n    jge " + done + "\n";
            out += "    mov %r15, %rax\n    shl $5, %rax\n";
            out += "    addsd 16(%r13,%rax), %xmm0\n";
            out += "    inc %r15\n    jmp " + sum + "\n";
            out += done + ":\n    movsd %xmm0, " + slot(in.dst) + "\n";
            out += "    add $2560, %rsp\n";
            out += "    pop %r15\n    pop %r14\n    pop %r13\n    pop %r12\n";
            break;
          }
          std::string head = ".Lrun" + std::to_string(run_n);
          std::string done = ".Lrund" + std::to_string(run_n);
          ++run_n;
          out += "    xorpd %xmm0, %xmm0\n    movsd %xmm0, " + slot(in.dst) + "\n";
          out += "    push %r12\n    push %r13\n";
          out += "    mov .Ltp_fork_n+" + std::to_string(8 * in.imm) + "(%rip), %r12\n";
          out += "    xor %r13, %r13\n";
          out += head + ":\n    cmp %r12, %r13\n    jge " + done + "\n";
          int si = 0;
          int sx = 0;
          for (size_t a = 0; a < callee.shape.inputs.size(); ++a) {
            const Atom* atom = callee.shape.inputs[a].atom;
            if (is_f64(atom)) {
              if (a == 0) out += "    cvtsi2sdq %r13, " + std::string(xmm[sx]) + "\n";
              else {
                size_t off = 8 * 8 * static_cast<size_t>(in.imm) + 8 * (a - 1);
                out += "    movsd .Ltp_fork_x+" + std::to_string(off) + "(%rip), " + xmm[sx] + "\n";
              }
              ++sx;
              continue;
            }
            bool argwide = atom && (atom->bits == 64 || atom->family == Family::Pointer);
            if (a == 0) {
              out += "    mov %r13, %rax\n";
              out += "    mov " + std::string(argwide ? "%rax" : "%eax") + ", " + (argwide ? r64[si] : r32[si]) + "\n";
            } else {
              size_t off = 8 * 8 * static_cast<size_t>(in.imm) + 8 * (a - 1);
              out += "    mov .Ltp_fork_x+" + std::to_string(off) + "(%rip), %rax\n";
              out += "    mov " + std::string(argwide ? "%rax" : "%eax") + ", " + (argwide ? r64[si] : r32[si]) + "\n";
            }
            ++si;
          }
          out += "    call " + callee.shape.name + "\n";
          if (!callee.shape.outputs.empty() && is_f64(callee.shape.outputs[0].atom)) {
            out += "    addsd " + slot(in.dst) + ", %xmm0\n";
            out += "    movsd %xmm0, " + slot(in.dst) + "\n";
          }
          out += "    inc %r13\n    jmp " + head + "\n";
          out += done + ":\n    pop %r13\n    pop %r12\n";
          break;
        }
        case Op::Lock:
        case Op::Unlock:
          if (!any_mutex) break;
          needs_fail = true;
          out += "    mov " + slot(in.lhs) + ", %rdi\n";
          out += in.op == Op::Lock ? "    call .Ltp_mx_lock\n" : "    call .Ltp_mx_unlock\n";
          break;
        case Op::StaticInit:
          if (in.dst >= guard.size() || guard[in.dst].empty()) throw Fail("amd64", "static has no cell", in.line, 0);
          if (in.imm == 0) {
            out += "    cmpb $0, " + guard[in.dst] + "(%rip)\n";
            out += "    jne " + lab(in.lhs) + "\n";
          } else if (in.imm == 1) {
            out += "    movb $1, " + guard[in.dst] + "(%rip)\n";
          }
          break;
        case Op::CoReset:
          out += "    call " + clean(in.note) + "_co_reset\n";
          break;
        case Op::Trap:
          if (in.note == "onfail") {
            out += "    jmp " + lab(in.imm) + "\n";
            break;
          }
          needs_fail = true;
          out += "    jmp .Ltp_fail\n";
          break;
        case Op::Jmp:
        case Op::Br:
        case Op::Label:
          break;
        case Op::RngNew:
          if (in.imm == 1) out += "    mov " + slot(in.lhs) + ", %rdi\n    call tp_rng_clone@PLT\n";
          else out += "    mov " + slot(in.lhs) + ", %rdi\n    call tp_rng_new@PLT\n";
          out += "    mov %rax, " + slot(in.dst) + "\n";
          break;
        case Op::Rand: {
          int bits = in.atom ? in.atom->bits : 32;
          out += "    mov " + slot(in.lhs) + ", %rdi\n";
          if (in.atom && in.atom->bits >= 64) out += "    mov " + slot(in.rhs) + ", %rsi\n";
          else out += "    movslq " + slot(in.rhs) + ", %rsi\n";
          if (!in.args.empty()) {
            if (in.atom && in.atom->bits >= 64) out += "    mov " + slot(in.args[0]) + ", %rdx\n";
            else out += "    movslq " + slot(in.args[0]) + ", %rdx\n";
          } else {
            out += "    mov %rsi, %rdx\n";
          }
          out += "    mov $" + std::to_string(bits) + ", %ecx\n";
          out += "    call tp_rand_range@PLT\n";
          out += "    mov %rax, " + slot(in.dst) + "\n";
          break;
        }
        case Op::Randf:
          out += "    mov " + slot(in.lhs) + ", %rdi\n";
          out += "    call tp_randf@PLT\n";
          out += "    movsd %xmm0, " + slot(in.dst) + "\n";
          break;
        case Op::Dpbusd:
          out += "    mov " + slot(in.args[0]) + ", %eax\n    movd %eax, %xmm0\n";
          out += "    mov " + slot(in.lhs) + ", %eax\n    movd %eax, %xmm1\n";
          out += "    mov " + slot(in.rhs) + ", %eax\n    movd %eax, %xmm2\n";
          out += "    vpdpbusd %xmm2, %xmm1, %xmm0\n";
          out += "    movd %xmm0, %eax\n";
          out += "    mov %eax, " + slot(in.dst) + "\n";
          break;
        case Op::Rel: {
          needs_fail = true;
          saw_host = true;
          auto enter = [&]() {
            int id = static_cast<int>(strs.size());
            strs.push_back(fn.shape.name);
            out += "    lea .Ltp_s" + std::to_string(id) + "(%rip), %rdi\n";
            out += "    call tp_rel_enter@PLT\n";
          };
          auto keep = [&]() {
            out += "    mov %rax, %r11\n";
            out += "    call tp_rel_failed@PLT\n";
            out += "    test %eax, %eax\n";
            out += "    jnz .Ltp_fail\n";
          };
          enter();
          out += "    call tp_rel_failed@PLT\n    test %eax, %eax\n    jnz .Ltp_fail\n";
          if (in.imm == 0) {
            int id = static_cast<int>(strs.size());
            strs.push_back(in.note);
            out += "    lea .Ltp_s" + std::to_string(id) + "(%rip), %rdi\n";
            out += "    call tp_rel_ref@PLT\n";
            keep();
            out += "    mov %r11d, " + slot(in.dst) + "\n";
          } else if (in.imm == 1) {
            out += "    mov " + slot(in.lhs) + ", %edi\n";
            out += "    mov " + slot(in.rhs) + ", %esi\n";
            out += "    mov " + slot(in.args[0]) + ", %edx\n";
            out += "    call tp_rel_link@PLT\n";
            keep();
            out += "    mov %r11, " + slot(in.dst) + "\n";
          } else if (in.imm == 5 || in.imm == 6) {
            out += "    mov " + slot(in.lhs) + ", %rdi\n";
            out += in.imm == 5 ? "    call tp_rel_strength@PLT\n" : "    call tp_rel_pattern@PLT\n";
            out += "    movsd %xmm0, " + slot(in.dst) + "\n";
            out += "    call tp_rel_failed@PLT\n    test %eax, %eax\n    jnz .Ltp_fail\n";
          } else if (in.imm == 11 || in.imm == 12) {
            out += "    mov " + slot(in.lhs) + ", %rdi\n";
            out += "    movsd " + slot(in.rhs) + ", %xmm0\n";
            out += in.imm == 11 ? "    call tp_rel_setstrength@PLT\n" : "    call tp_rel_setpattern@PLT\n";
            keep();
            out += "    mov %r11d, " + slot(in.dst) + "\n";
          } else {
            out += "    mov " + slot(in.lhs) + ", %rdi\n";
            const char* sym = nullptr;
            if (in.imm == 2) sym = "tp_rel_origin";
            else if (in.imm == 3) sym = "tp_rel_dest";
            else if (in.imm == 4) sym = "tp_rel_dir";
            else if (in.imm == 7) sym = "tp_rel_kind";
            else if (in.imm == 8) {
              sym = "tp_rel_walk";
              out += "    mov " + slot(in.rhs) + ", %esi\n";
            } else if (in.imm == 9) {
              sym = "tp_rel_edit";
              out += "    mov " + slot(in.rhs) + ", %esi\n";
              out += "    mov " + slot(in.args[0]) + ", %edx\n";
              out += "    mov " + slot(in.args[1]) + ", %ecx\n";
            } else if (in.imm == 10) sym = "tp_rel_seal";
            else if (in.imm == 13) {
              sym = "tp_rel_setkind";
              out += "    mov " + slot(in.rhs) + ", %esi\n";
            } else if (in.imm == 14) sym = "tp_rel_admit";
            if (!sym) throw Fail("amd64", "rel opcode", in.line, 0);
            out += "    call " + std::string(sym) + "@PLT\n";
            keep();
            out += "    mov %r11d, " + slot(in.dst) + "\n";
          }
          break;
        }
        default:
          throw Fail("amd64", "no row for this opcode yet", in.line, 0);
      }
      mx_writes(in);
    }
    if (pop_mx) out += "    call .Ltp_mx_pop\n";
    if (pop_ext) out += "    call .Ltp_ext_pop\n";
    if (fn.shape.outputs.empty()) out += "    mov -8(%rbp), %r12\n    mov -16(%rbp), %r14\n    leave\n    ret\n";
    bool coro = false;
    for (const std::string& slot_name : fn.slot_name)
      if (slot_name == "co_state") coro = true;
    if (coro) {
      std::string rname = clean(fn.shape.name) + "_co_reset";
      out += "    .globl " + rname + "\n" + rname + ":\n";
      out += "    push %rbp\n    mov %rsp, %rbp\n";
      for (const Slab& slab : slabs) {
        for (uint32_t k = 0; k < slab.count; ++k) {
          std::string mem = slab.name + "+" + std::to_string(8 * k) + "(%rip)";
          out += "    movq $0, " + mem + "\n";
        }
        out += "    movb $0, " + slab.guard + "(%rip)\n";
      }
      out += "    leave\n    ret\n";
    }
  }
  if (saw_bmp) {
    /* rdi ptr, rsi width, rdx height, rcx path, r8 bits. Element i is at
       ptr - i*8: the frame grows down. The declared span is .Ltp_ext_span. */
    out += R"asm(.Ltp_save_bmp:
    push %rbp
    mov %rsp, %rbp
    push %rbx
    push %r12
    push %r13
    push %r14
    push %r15
    sub $88, %rsp
    mov %rdi, %r12
    mov %rsi, %r13
    mov %rdx, %r14
    mov %rcx, %rbx
    mov %r8, %r15
    movq $0, 72(%rsp)
    movq $0, 80(%rsp)
    test %rbx, %rbx
    jz .Ltp_bmp_fail
    cmpb $0, (%rbx)
    je .Ltp_bmp_fail
    cmp $1, %r13
    jl .Ltp_bmp_fail
    cmp $1048576, %r13
    jg .Ltp_bmp_fail
    cmp $1, %r14
    jl .Ltp_bmp_fail
    cmp $1048576, %r14
    jg .Ltp_bmp_fail
    cmp $1, %r15
    jl .Ltp_bmp_fail
    cmp $64, %r15
    jg .Ltp_bmp_fail
    mov %r12, %rdi
    call .Ltp_ext_span
    test %rax, %rax
    jz .Ltp_bmp_fail
    mov %r13, %rcx
    imul %r14, %rcx
    jo .Ltp_bmp_fail
    cmp %rax, %rcx
    ja .Ltp_bmp_fail
    mov %r13, %rax
    lea (%rax,%rax,2), %rax
    add $3, %rax
    and $-4, %rax
    mov %rax, 64(%rsp)
    mul %r14
    test %rdx, %rdx
    jnz .Ltp_bmp_fail
    movabs $4294967242, %rcx
    cmp %rcx, %rax
    ja .Ltp_bmp_fail
    mov %rax, %r11
    xor %eax, %eax
    mov $54, %ecx
    lea (%rsp), %rdi
.Ltp_bmp_hz:
    movb $0, (%rdi)
    inc %rdi
    dec %ecx
    jnz .Ltp_bmp_hz
    movb $66, (%rsp)
    movb $77, 1(%rsp)
    mov %r11d, %eax
    add $54, %eax
    mov %eax, 2(%rsp)
    movl $54, 10(%rsp)
    movl $40, 14(%rsp)
    mov %r13d, 18(%rsp)
    mov %r14d, 22(%rsp)
    movw $1, 26(%rsp)
    movw $24, 28(%rsp)
    mov %r11d, 34(%rsp)
    movl $2835, 38(%rsp)
    movl $2835, 42(%rsp)
    mov %rbx, %rdi
    lea .Ltp_wb(%rip), %rsi
    call fopen@PLT
    test %rax, %rax
    jz .Ltp_bmp_fail
    mov %rax, 72(%rsp)
    lea (%rsp), %rdi
    mov $1, %rsi
    mov $54, %rdx
    mov 72(%rsp), %rcx
    call fwrite@PLT
    cmp $54, %rax
    jne .Ltp_bmp_fail
    mov 64(%rsp), %rdi
    call malloc@PLT
    test %rax, %rax
    jz .Ltp_bmp_fail
    mov %rax, 80(%rsp)
    mov %r14, %rax
    dec %rax
    mov %rax, 56(%rsp)
.Ltp_bmp_row:
    mov 80(%rsp), %rdi
    mov 64(%rsp), %rcx
.Ltp_bmp_z:
    test %rcx, %rcx
    jz .Ltp_bmp_zd
    movb $0, (%rdi)
    inc %rdi
    dec %rcx
    jmp .Ltp_bmp_z
.Ltp_bmp_zd:
    xor %r11, %r11
.Ltp_bmp_pix:
    cmp %r13, %r11
    jge .Ltp_bmp_pixd
    mov 56(%rsp), %rax
    imul %r13, %rax
    add %r11, %rax
    shl $3, %rax
    mov %r12, %rsi
    sub %rax, %rsi
    mov (%rsi), %rax
    cmp $64, %r15
    je .Ltp_bmp_nomask
    mov %r15d, %ecx
    mov $1, %rdx
    shl %cl, %rdx
    dec %rdx
    and %rdx, %rax
.Ltp_bmp_nomask:
    cmp $24, %r15
    jl .Ltp_bmp_narrow
    mov %rax, %r8
    mov %rax, %r9
    shr $16, %r8
    shr $8, %r9
    mov %al, %dl
    jmp .Ltp_bmp_store
.Ltp_bmp_narrow:
    cmp $8, %r15
    jl .Ltp_bmp_tiny
    mov %al, %dl
    mov %dl, %r8b
    mov %dl, %r9b
    jmp .Ltp_bmp_store
.Ltp_bmp_tiny:
    mov %r15d, %ecx
    mov $1, %rdi
    shl %cl, %rdi
    dec %rdi
    imul $255, %rax, %rax
    xor %edx, %edx
    div %edi
    mov %al, %dl
    mov %al, %r8b
    mov %al, %r9b
.Ltp_bmp_store:
    mov %r11, %rax
    lea (%rax,%rax,2), %rax
    add 80(%rsp), %rax
    movb %dl, (%rax)
    movb %r9b, 1(%rax)
    movb %r8b, 2(%rax)
    inc %r11
    jmp .Ltp_bmp_pix
.Ltp_bmp_pixd:
    mov 80(%rsp), %rdi
    mov 64(%rsp), %rsi
    mov $1, %rdx
    mov 72(%rsp), %rcx
    call fwrite@PLT
    cmp $1, %rax
    jne .Ltp_bmp_fail
    mov 56(%rsp), %rax
    dec %rax
    mov %rax, 56(%rsp)
    jns .Ltp_bmp_row
    mov 80(%rsp), %rdi
    call free@PLT
    movq $0, 80(%rsp)
    mov 72(%rsp), %rdi
    call fclose@PLT
    movq $0, 72(%rsp)
    test %eax, %eax
    jnz .Ltp_bmp_fail
    mov $1, %eax
    jmp .Ltp_bmp_leave
.Ltp_bmp_fail:
    mov 80(%rsp), %rdi
    test %rdi, %rdi
    jz .Ltp_bmp_nofree
    call free@PLT
.Ltp_bmp_nofree:
    mov 72(%rsp), %rdi
    test %rdi, %rdi
    jz .Ltp_bmp_noclose
    call fclose@PLT
.Ltp_bmp_noclose:
    xor %eax, %eax
.Ltp_bmp_leave:
    add $88, %rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rbx
    pop %rbp
    ret
)asm";
  }
  if (saw_load) {
    out += R"asm(.Ltp_load_bytes:
    push %rbp
    mov %rsp, %rbp
    push %rbx
    push %r12
    push %r13
    push %r14
    push %r15
    sub $40, %rsp
    mov %rdi, %r12
    mov %rsi, %r13
    mov %rcx, %r14
    xor %r15, %r15
    mov %rdx, %rdi
    lea .Ltp_rb(%rip), %rsi
    call fopen@PLT
    test %rax, %rax
    jz .Ltp_lby_fail
    mov %rax, %r15
    mov %r15, %rdi
    xor %esi, %esi
    mov $2, %edx
    call fseek@PLT
    test %eax, %eax
    jnz .Ltp_lby_fail
    mov %r15, %rdi
    call ftell@PLT
    cmp $0, %rax
    jl .Ltp_lby_fail
    mov %rax, %rbx
    mov %r15, %rdi
    xor %esi, %esi
    xor %edx, %edx
    call fseek@PLT
    test %eax, %eax
    jnz .Ltp_lby_fail
    cmp %r13, %rbx
    jbe .Ltp_lby_len
    test %r14, %r14
    jz .Ltp_lby_fail
    mov %r13, %rbx
.Ltp_lby_len:
    mov %rbx, (%rsp)
    xor %rbx, %rbx
.Ltp_lby_loop:
    cmp (%rsp), %rbx
    jge .Ltp_lby_done
    mov %r15, %rdi
    call fgetc@PLT
    cmp $-1, %eax
    je .Ltp_lby_fail
    mov %rbx, %rcx
    shl $3, %rcx
    mov %r12, %rdx
    sub %rcx, %rdx
    mov %eax, (%rdx)
    inc %rbx
    jmp .Ltp_lby_loop
.Ltp_lby_done:
    mov %r15, %rdi
    call fclose@PLT
    mov (%rsp), %eax
    add $40, %rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rbx
    pop %rbp
    ret
.Ltp_lby_fail:
    test %r15, %r15
    jz .Ltp_lby_exit
    mov %r15, %rdi
    call fclose@PLT
.Ltp_lby_exit:
    mov $1, %edi
    call exit@PLT
.Ltp_load_bmp:
    push %rbp
    mov %rsp, %rbp
    push %rbx
    push %r12
    push %r13
    push %r14
    push %r15
    sub $88, %rsp
    mov %rdi, %r12
    mov %rsi, %rbx
    xor %r15, %r15
    movq $0, 72(%rsp)
    mov %rdx, %rdi
    lea .Ltp_rb(%rip), %rsi
    call fopen@PLT
    test %rax, %rax
    jz .Ltp_lbmp_fail
    mov %rax, %r15
    lea (%rsp), %rdi
    mov $1, %rsi
    mov $54, %rdx
    mov %r15, %rcx
    call fread@PLT
    cmp $54, %rax
    jne .Ltp_lbmp_fail
    cmpb $66, (%rsp)
    jne .Ltp_lbmp_fail
    cmpb $77, 1(%rsp)
    jne .Ltp_lbmp_fail
    movzwl 28(%rsp), %eax
    cmp $24, %eax
    jne .Ltp_lbmp_fail
    movl 30(%rsp), %eax
    test %eax, %eax
    jnz .Ltp_lbmp_fail
    mov 18(%rsp), %r13d
    mov 22(%rsp), %r14d
    movl $0, 56(%rsp)
    test %r14d, %r14d
    jns .Ltp_lbmp_pos
    negl %r14d
    movl $1, 56(%rsp)
.Ltp_lbmp_pos:
    test %r13d, %r13d
    jle .Ltp_lbmp_fail
    test %r14d, %r14d
    jle .Ltp_lbmp_fail
    mov %r13, %rax
    imul %r14, %rax
    jo .Ltp_lbmp_fail
    cmp %rbx, %rax
    jne .Ltp_lbmp_fail
    mov %r15, %rdi
    mov 10(%rsp), %esi
    xor %edx, %edx
    call fseek@PLT
    test %eax, %eax
    jnz .Ltp_lbmp_fail
    mov %r13, %rax
    lea (%rax,%rax,2), %rax
    add $3, %rax
    and $-4, %rax
    mov %rax, 64(%rsp)
    mov %rax, %rdi
    call malloc@PLT
    test %rax, %rax
    jz .Ltp_lbmp_fail
    mov %rax, 72(%rsp)
    movq $0, 80(%rsp)
.Ltp_lbmp_row:
    mov 72(%rsp), %rdi
    mov $1, %rsi
    mov 64(%rsp), %rdx
    mov %r15, %rcx
    call fread@PLT
    cmp 64(%rsp), %rax
    jne .Ltp_lbmp_fail
    mov 80(%rsp), %rax
    cmpl $0, 56(%rsp)
    jne .Ltp_lbmp_top
    mov %r14, %rax
    sub 80(%rsp), %rax
    dec %rax
    jmp .Ltp_lbmp_got
.Ltp_lbmp_top:
    mov 80(%rsp), %rax
.Ltp_lbmp_got:
    imul %r13, %rax
    mov %rax, %r10
    xor %r11, %r11
.Ltp_lbmp_pix:
    cmp %r13, %r11
    jge .Ltp_lbmp_pixd
    mov %r11, %rcx
    lea (%rcx,%rcx,2), %rcx
    mov 72(%rsp), %rdx
    movzbl (%rdx,%rcx), %esi
    movzbl 1(%rdx,%rcx), %edi
    movzbl 2(%rdx,%rcx), %eax
    shl $16, %eax
    shl $8, %edi
    or %edi, %eax
    or %esi, %eax
    mov %r10, %rdx
    add %r11, %rdx
    shl $3, %rdx
    mov %r12, %rcx
    sub %rdx, %rcx
    mov %eax, (%rcx)
    inc %r11
    jmp .Ltp_lbmp_pix
.Ltp_lbmp_pixd:
    incq 80(%rsp)
    mov 80(%rsp), %rax
    cmp %r14, %rax
    jl .Ltp_lbmp_row
    mov 72(%rsp), %rdi
    call free@PLT
    movq $0, 72(%rsp)
    mov %r15, %rdi
    call fclose@PLT
    add $88, %rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rbx
    pop %rbp
    ret
.Ltp_lbmp_fail:
    mov 72(%rsp), %rdi
    test %rdi, %rdi
    jz .Ltp_lbmp_nofree
    call free@PLT
.Ltp_lbmp_nofree:
    test %r15, %r15
    jz .Ltp_lbmp_exit
    mov %r15, %rdi
    call fclose@PLT
.Ltp_lbmp_exit:
    mov $1, %edi
    call exit@PLT
)asm";
  }
  if (any_mutex) {
    out += R"asm(
.Ltp_mx_push:
    mov .Ltp_mx_sp(%rip), %rax
    cmp $1024, %rax
    jb .Ltp_mx_push_ok
    mov $1, %edi
    call exit@PLT
.Ltp_mx_push_ok:
    mov .Ltp_mx_n(%rip), %rcx
    lea .Ltp_mx_mark(%rip), %r11
    mov %rcx, (%r11,%rax,8)
    incq .Ltp_mx_sp(%rip)
    ret
.Ltp_mx_add:
    mov .Ltp_mx_n(%rip), %rax
    cmp $1024, %rax
    jb .Ltp_mx_add_ok
    mov $1, %edi
    call exit@PLT
.Ltp_mx_add_ok:
    lea .Ltp_mx_addr(%rip), %r11
    mov %rdi, (%r11,%rax,8)
    lea .Ltp_mx_count(%rip), %r11
    movq $0, (%r11,%rax,8)
    lea .Ltp_mx_armed(%rip), %r11
    movq $0, (%r11,%rax,8)
    incq .Ltp_mx_n(%rip)
    ret
.Ltp_mx_perm:
    mov .Ltp_mx_perm_n(%rip), %rcx
    xor %eax, %eax
.Ltp_mx_perm_scan:
    cmp %rcx, %rax
    jae .Ltp_mx_perm_new
    lea .Ltp_mx_perm_addr(%rip), %r11
    cmp %rdi, (%r11,%rax,8)
    je .Ltp_mx_perm_done
    inc %rax
    jmp .Ltp_mx_perm_scan
.Ltp_mx_perm_new:
    cmp $256, %rcx
    jb .Ltp_mx_perm_fit
    mov $1, %edi
    call exit@PLT
.Ltp_mx_perm_fit:
    lea .Ltp_mx_perm_addr(%rip), %r11
    mov %rdi, (%r11,%rcx,8)
    lea .Ltp_mx_perm_count(%rip), %r11
    movq $0, (%r11,%rcx,8)
    lea .Ltp_mx_perm_armed(%rip), %r11
    movq $0, (%r11,%rcx,8)
    incq .Ltp_mx_perm_n(%rip)
.Ltp_mx_perm_done:
    ret
.Ltp_mx_pop:
    push %rax
    decq .Ltp_mx_sp(%rip)
    mov .Ltp_mx_sp(%rip), %rcx
    lea .Ltp_mx_mark(%rip), %r11
    mov (%r11,%rcx,8), %rcx
    mov %rcx, .Ltp_mx_n(%rip)
    pop %rax
    ret
.Ltp_mx_find:
    mov .Ltp_mx_n(%rip), %rcx
.Ltp_mx_fe:
    test %rcx, %rcx
    jz .Ltp_mx_fp
    dec %rcx
    lea .Ltp_mx_addr(%rip), %r11
    cmp %rdi, (%r11,%rcx,8)
    jne .Ltp_mx_fe
    mov %rcx, %rax
    xor %edx, %edx
    ret
.Ltp_mx_fp:
    mov .Ltp_mx_perm_n(%rip), %rcx
    xor %eax, %eax
.Ltp_mx_fps:
    cmp %rcx, %rax
    jae .Ltp_mx_fno
    lea .Ltp_mx_perm_addr(%rip), %r11
    cmp %rdi, (%r11,%rax,8)
    je .Ltp_mx_fpy
    inc %rax
    jmp .Ltp_mx_fps
.Ltp_mx_fpy:
    mov $1, %edx
    ret
.Ltp_mx_fno:
    mov $2, %edx
    ret
.Ltp_mx_check:
    push %rax
    push %rcx
    push %rdx
    push %rsi
    push %rdi
    call .Ltp_mx_find
    cmp $2, %edx
    je .Ltp_mx_check_ok
    test %edx, %edx
    jnz .Ltp_mx_check_p
    lea .Ltp_mx_armed(%rip), %r11
    mov (%r11,%rax,8), %rcx
    lea .Ltp_mx_count(%rip), %r11
    mov (%r11,%rax,8), %rsi
    jmp .Ltp_mx_check_t
.Ltp_mx_check_p:
    lea .Ltp_mx_perm_armed(%rip), %r11
    mov (%r11,%rax,8), %rcx
    lea .Ltp_mx_perm_count(%rip), %r11
    mov (%r11,%rax,8), %rsi
.Ltp_mx_check_t:
    test %rcx, %rcx
    jz .Ltp_mx_check_ok
    test %rsi, %rsi
    jnz .Ltp_mx_check_ok
    mov $1, %edi
    call exit@PLT
.Ltp_mx_check_ok:
    pop %rdi
    pop %rsi
    pop %rdx
    pop %rcx
    pop %rax
    ret
.Ltp_mx_arm:
    push %rax
    push %rcx
    push %rdx
    push %rsi
    push %rdi
    call .Ltp_mx_find
    cmp $2, %edx
    je .Ltp_mx_arm_ok
    test %edx, %edx
    jnz .Ltp_mx_arm_p
    lea .Ltp_mx_armed(%rip), %r11
    mov (%r11,%rax,8), %rcx
    lea .Ltp_mx_count(%rip), %r11
    mov (%r11,%rax,8), %rsi
    test %rcx, %rcx
    jz .Ltp_mx_arm_se
    test %rsi, %rsi
    jz .Ltp_mx_arm_die
.Ltp_mx_arm_se:
    lea .Ltp_mx_armed(%rip), %r11
    movq $1, (%r11,%rax,8)
    jmp .Ltp_mx_arm_ok
.Ltp_mx_arm_p:
    lea .Ltp_mx_perm_armed(%rip), %r11
    mov (%r11,%rax,8), %rcx
    lea .Ltp_mx_perm_count(%rip), %r11
    mov (%r11,%rax,8), %rsi
    test %rcx, %rcx
    jz .Ltp_mx_arm_sp
    test %rsi, %rsi
    jz .Ltp_mx_arm_die
.Ltp_mx_arm_sp:
    lea .Ltp_mx_perm_armed(%rip), %r11
    movq $1, (%r11,%rax,8)
    jmp .Ltp_mx_arm_ok
.Ltp_mx_arm_die:
    mov $1, %edi
    call exit@PLT
.Ltp_mx_arm_ok:
    pop %rdi
    pop %rsi
    pop %rdx
    pop %rcx
    pop %rax
    ret
.Ltp_mx_lock:
    push %rax
    call .Ltp_mx_find
    cmp $2, %edx
    je .Ltp_mx_lock_ok
    test %edx, %edx
    jnz .Ltp_mx_lock_p
    lea .Ltp_mx_count(%rip), %r11
    incq (%r11,%rax,8)
    jmp .Ltp_mx_lock_ok
.Ltp_mx_lock_p:
    lea .Ltp_mx_perm_count(%rip), %r11
    incq (%r11,%rax,8)
.Ltp_mx_lock_ok:
    pop %rax
    ret
.Ltp_mx_unlock:
    push %rax
    call .Ltp_mx_find
    cmp $2, %edx
    je .Ltp_mx_unlock_ok
    test %edx, %edx
    jnz .Ltp_mx_unlock_p
    lea .Ltp_mx_count(%rip), %r11
    cmpq $0, (%r11,%rax,8)
    je .Ltp_mx_unlock_ok
    lea .Ltp_mx_count(%rip), %r11
    decq (%r11,%rax,8)
    jmp .Ltp_mx_unlock_ok
.Ltp_mx_unlock_p:
    lea .Ltp_mx_perm_count(%rip), %r11
    cmpq $0, (%r11,%rax,8)
    je .Ltp_mx_unlock_ok
    lea .Ltp_mx_perm_count(%rip), %r11
    decq (%r11,%rax,8)
.Ltp_mx_unlock_ok:
    pop %rax
    ret
)asm";
  }
  if (any_bmp) {
    out += R"asm(
.Ltp_ext_push:
    mov .Ltp_ext_sp(%rip), %rax
    cmp $1024, %rax
    jb .Ltp_ext_push_ok
    mov $1, %edi
    call exit@PLT
.Ltp_ext_push_ok:
    mov .Ltp_ext_n(%rip), %rcx
    lea .Ltp_ext_mark(%rip), %r11
    mov %rcx, (%r11,%rax,8)
    incq .Ltp_ext_sp(%rip)
    ret
.Ltp_ext_add:
    mov .Ltp_ext_n(%rip), %rax
    cmp $1024, %rax
    jb .Ltp_ext_add_ok
    mov $1, %edi
    call exit@PLT
.Ltp_ext_add_ok:
    lea .Ltp_ext_base(%rip), %r11
    mov %rdi, (%r11,%rax,8)
    lea .Ltp_ext_len(%rip), %r11
    mov %rsi, (%r11,%rax,8)
    incq .Ltp_ext_n(%rip)
    ret
.Ltp_ext_pop:
    push %rax
    decq .Ltp_ext_sp(%rip)
    mov .Ltp_ext_sp(%rip), %rcx
    lea .Ltp_ext_mark(%rip), %r11
    mov (%r11,%rcx,8), %rcx
    mov %rcx, .Ltp_ext_n(%rip)
    pop %rax
    ret
.Ltp_ext_span:
    mov .Ltp_ext_n(%rip), %rcx
.Ltp_ext_span_l:
    test %rcx, %rcx
    jz .Ltp_ext_span_d
    dec %rcx
    lea .Ltp_ext_base(%rip), %r11
    mov (%r11,%rcx,8), %rdx
    cmp %rdi, %rdx
    jb .Ltp_ext_span_l
    mov %rdx, %rax
    sub %rdi, %rax
    test $7, %rax
    jnz .Ltp_ext_span_l
    shr $3, %rax
    lea .Ltp_ext_len(%rip), %r11
    cmp (%r11,%rcx,8), %rax
    jae .Ltp_ext_span_l
    lea .Ltp_ext_len(%rip), %r11
    mov (%r11,%rcx,8), %rdx
    sub %rax, %rdx
    mov %rdx, %rax
    ret
.Ltp_ext_span_d:
    xor %eax, %eax
    ret
)asm";
  }
  if (saw_lane) {
    out += ".Ltp_lane_go:\n";
    out += "    push %rbx\n";
    out += "    mov %rdi, %rbx\n";
    out += "    mov 8(%rbx), %edi\n";
    out += "    call *(%rbx)\n";
    out += "    movsd %xmm0, 16(%rbx)\n";
    out += "    xor %eax, %eax\n";
    out += "    pop %rbx\n";
    out += "    ret\n";
  }
  if (needs_fail) out += ".Ltp_fail:\n    mov $1, %edi\n    call exit@PLT\n";
  if (saw_host || !strs.empty()) {
    out += "    .section .rodata\n";
    out += ".Ltp_fmt_d: .asciz \"%d\\n\"\n";
    out += ".Ltp_fmt_ll: .asciz \"%lld\\n\"\n";
    out += ".Ltp_fmt_f: .asciz \"%.9f\\n\"\n";
    out += ".Ltp_fmt_w: .asciz \"%s %.6f %.9f\\n\"\n";
    out += ".Ltp_true: .asciz \"true\\n\"\n";
    out += ".Ltp_false: .asciz \"false\\n\"\n";
    for (size_t i = 0; i < strs.size(); ++i) {
      out += ".Ltp_s" + std::to_string(i) + ": .asciz \"" + gas_string(strs[i]) + "\"\n";
    }
    if (saw_bmp) out += ".Ltp_wb: .asciz \"wb\"\n";
    if (saw_load) out += ".Ltp_rb: .asciz \"rb\"\n";
  }
  if (any_mutex) {
    bss += "    .align 8\n";
    bss += ".Ltp_mx_n: .quad 0\n.Ltp_mx_sp: .quad 0\n.Ltp_mx_perm_n: .quad 0\n";
    bss += ".Ltp_mx_mark: .zero 8192\n.Ltp_mx_addr: .zero 8192\n";
    bss += ".Ltp_mx_count: .zero 8192\n.Ltp_mx_armed: .zero 8192\n";
    bss += ".Ltp_mx_perm_addr: .zero 2048\n.Ltp_mx_perm_count: .zero 2048\n.Ltp_mx_perm_armed: .zero 2048\n";
  }
  if (any_bmp) {
    bss += "    .align 8\n";
    bss += ".Ltp_ext_n: .quad 0\n.Ltp_ext_sp: .quad 0\n";
    bss += ".Ltp_ext_mark: .zero 8192\n.Ltp_ext_base: .zero 8192\n.Ltp_ext_len: .zero 8192\n";
  }
  if (saw_fork || !bss.empty()) {
    out += "    .bss\n";
    if (saw_fork) {
      size_t n = prog.fns.size();
      if (n < 1) n = 1;
      out += "    .align 8\n";
      out += ".Ltp_fork_n: .zero " + std::to_string(8 * n) + "\n";
      out += ".Ltp_fork_x: .zero " + std::to_string(64 * n) + "\n";
    }
    out += bss;
  }
  out += "    .section .note.GNU-stack,\"\",@progbits\n";
  return out;
}

}  // namespace tp
