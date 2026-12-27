#include "tp/arith.hpp"
#include "tp/bytecode.hpp"
#include "tp/jit.hpp"
#include "tp/mutate.hpp"
#include "tp/flow.hpp"
#include "tp/vec.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>
#include <time.h>
#include <unordered_map>
#include <unistd.h>
#include <utility>
#include <vector>

namespace tp {
namespace {

extern "C" {
struct TpRng;
TpRng* tp_rng_new(uint64_t seed);
TpRng* tp_rng_clone(const TpRng* src);
int64_t tp_rand_range(TpRng* r, int64_t lo, int64_t hi, int bits);
double tp_randf(TpRng* r);
int32_t tp_dpbusd(uint32_t a, uint32_t b, int32_t acc);
int tp_rel_failed(void);
const char* tp_rel_error(void);
void tp_rel_enter(const char* name);
uint64_t tp_rel_ref(const char* name);
uint64_t tp_rel_link(uint32_t origin, uint32_t dest, int32_t dir);
int64_t tp_rel_origin(uint64_t h);
int64_t tp_rel_dest(uint64_t h);
int64_t tp_rel_dir(uint64_t h);
int64_t tp_rel_kind(uint64_t h);
double tp_rel_strength(uint64_t h);
double tp_rel_pattern(uint64_t h);
int64_t tp_rel_walk(uint64_t h, uint32_t from);
int tp_rel_edit(uint64_t h, uint32_t origin, uint32_t dest, int32_t dir);
int tp_rel_setstrength(uint64_t h, double v);
int tp_rel_setpattern(uint64_t h, double v);
int tp_rel_setkind(uint64_t h, int32_t kind);
int tp_rel_seal(uint64_t h);
int tp_rel_admit(uint64_t h);
char* tp_rel_export(const char* seg);
}

uint64_t mask_bits(int bits) {
  if (bits >= 64) return ~0ull;
  return (1ull << bits) - 1ull;
}

int64_t signed_result(uint64_t bits, const Atom& atom) {
  if (atom.family == Family::Float && atom.name == "f64") {
    double d;
    std::memcpy(&d, &bits, 8);
    return static_cast<int64_t>(d);
  }
  uint64_t m = mask_bits(atom.bits);
  uint64_t v = bits & m;
  if (atom.family == Family::SignedInt && atom.bits < 64) {
    uint64_t sign = 1ull << (atom.bits - 1);
    if (v & sign) v |= ~m;
  }
  return static_cast<int64_t>(v);
}

int find_fn(const Program& prog, const std::string& name) {
  for (size_t i = 0; i < prog.fns.size(); ++i) {
    if (prog.fns[i].shape.name == name) return static_cast<int>(i);
  }
  return -1;
}

struct Restart {
  int index = -1;
  int child = -1;
  std::vector<uint64_t> args;
};

thread_local std::vector<int> g_run;

struct RunPush {
  explicit RunPush(int index) { g_run.push_back(index); }
  ~RunPush() { g_run.pop_back(); }
};

bool running_fn(int index) {
  for (int cur : g_run)
    if (cur == index) return true;
  return false;
}

bool same_ends(const BcFunc& a, const BcFunc& b) {
  auto same = [](const std::vector<VarShape>& x, const std::vector<VarShape>& y) {
    if (x.size() != y.size()) return false;
    for (size_t i = 0; i < x.size(); ++i) {
      if (!x[i].atom || !y[i].atom || x[i].atom->name != y[i].atom->name) return false;
    }
    return true;
  };
  return same(a.shape.inputs, b.shape.inputs) && same(a.shape.outputs, b.shape.outputs);
}

const BcFunc& shown_fn(const Program& prog, Jit* jit, int index) {
  if (jit && index >= 0 && static_cast<size_t>(index) < jit->slot.size() && jit->slot[static_cast<size_t>(index)].body)
    return *jit->slot[static_cast<size_t>(index)].body;
  return prog.fns[static_cast<size_t>(index)];
}

void drop_native(Jit* jit, int index) {
  if (!jit || index < 0 || static_cast<size_t>(index) >= jit->slot.size()) return;
  JitSlot& slot = jit->slot[static_cast<size_t>(index)];
  slot.body.reset();
  slot.dirty = false;
  slot.code = nullptr;
  slot.held = false;
}

void commit_halt(Program& prog, int parent, int child, Jit* jit, const std::string& fork_src) {
  install_body(prog.fns[static_cast<size_t>(parent)], prog.fns[static_cast<size_t>(child)]);
  drop_native(jit, parent);
  if (!fork_src.empty()) write_flow(prog, fork_src);
}

uint64_t host_threads() {
  long n = sysconf(_SC_NPROCESSORS_ONLN);
  if (n < 1 || n > 0x7fffffffL) throw Fail("interpret", "threads: the host cannot ask", 0, 0);
  return static_cast<uint64_t>(n);
}

uint64_t host_freemem() {
  long pages = sysconf(_SC_AVPHYS_PAGES);
  long page = sysconf(_SC_PAGESIZE);
  if (pages < 0 || page < 0) throw Fail("interpret", "freemem: the host cannot ask", 0, 0);
  __int128 bytes = static_cast<__int128>(pages) * static_cast<__int128>(page);
  if (bytes < 0 || bytes > static_cast<__int128>(INT64_MAX)) throw Fail("interpret", "freemem: the host cannot ask", 0, 0);
  return static_cast<uint64_t>(bytes);
}

void put_u16(std::vector<uint8_t>& b, size_t at, uint16_t v) {
  b[at] = static_cast<uint8_t>(v);
  b[at + 1] = static_cast<uint8_t>(v >> 8);
}

void put_u32(std::vector<uint8_t>& b, size_t at, uint32_t v) {
  b[at] = static_cast<uint8_t>(v);
  b[at + 1] = static_cast<uint8_t>(v >> 8);
  b[at + 2] = static_cast<uint8_t>(v >> 16);
  b[at + 3] = static_cast<uint8_t>(v >> 24);
}

/* 24-bit BI_RGB, bottom-up. 0 is a signal, not a thrown failure.
   cell[addr + i] is element i. span is the declared cells from addr.
   A count past that span, or past ncell, is 0. */
int save_cells_bmp(const uint64_t* cell, uint64_t ncell, uint64_t addr, int32_t width, int32_t height,
                   const std::string& path, int bits, uint64_t span) {
  if (path.empty() || width < 1 || height < 1 || width > 1048576 || height > 1048576) return 0;
  if (bits < 1 || bits > 64) return 0;
  if (addr == 0 || addr >= ncell) return 0;
  uint64_t uw = static_cast<uint64_t>(width);
  uint64_t uh = static_cast<uint64_t>(height);
  if (span == 0 || uw > span / uh) return 0;
  if (uw > (ncell - addr) / uh) return 0;
  uint64_t stride = (uw * 3ull + 3ull) & ~3ull;
  if (uh != 0 && stride > (0xffffffffull - 54ull) / uh) return 0;
  uint32_t image = static_cast<uint32_t>(stride * uh);
  uint32_t filesize = 54u + image;
  std::vector<uint8_t> buf(filesize, 0);
  buf[0] = 'B';
  buf[1] = 'M';
  put_u32(buf, 2, filesize);
  put_u32(buf, 10, 54);
  put_u32(buf, 14, 40);
  put_u32(buf, 18, static_cast<uint32_t>(width));
  put_u32(buf, 22, static_cast<uint32_t>(height));
  put_u16(buf, 26, 1);
  put_u16(buf, 28, 24);
  put_u32(buf, 34, image);
  put_u32(buf, 38, 2835);
  put_u32(buf, 42, 2835);
  uint64_t mask = bits >= 64 ? ~0ull : (1ull << bits) - 1ull;
  for (int32_t y = 0; y < height; ++y) {
    int32_t src_y = height - 1 - y;
    for (int32_t x = 0; x < width; ++x) {
      uint64_t v = cell[addr + static_cast<uint64_t>(src_y) * uw + static_cast<uint64_t>(x)] & mask;
      uint8_t r = 0;
      uint8_t g = 0;
      uint8_t b = 0;
      if (bits >= 24) {
        r = static_cast<uint8_t>((v >> 16) & 255u);
        g = static_cast<uint8_t>((v >> 8) & 255u);
        b = static_cast<uint8_t>(v & 255u);
      } else if (bits >= 8) {
        r = g = b = static_cast<uint8_t>(v & 255u);
      } else {
        uint64_t gray = (v * 255ull) / mask;
        r = g = b = static_cast<uint8_t>(gray);
      }
      size_t off = 54u + static_cast<size_t>(y) * static_cast<size_t>(stride) + static_cast<size_t>(x) * 3u;
      buf[off] = b;
      buf[off + 1] = g;
      buf[off + 2] = r;
    }
  }
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return 0;
  size_t n = std::fwrite(buf.data(), 1, buf.size(), f);
  int bad = std::ferror(f);
  std::fclose(f);
  if (bad || n != buf.size()) return 0;
  return 1;
}

std::vector<uint64_t> read_bmp_pixels(const std::string& path, uint64_t expect) {
  FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) throw Fail("interpret", "cannot read " + path, 0, 0);
  unsigned char hdr[54];
  if (std::fread(hdr, 1, 54, f) != 54 || hdr[0] != 'B' || hdr[1] != 'M') {
    std::fclose(f);
    throw Fail("interpret", "bitmap", 0, 0);
  }
  auto u32 = [&](int o) -> uint32_t {
    return static_cast<uint32_t>(hdr[o]) | (static_cast<uint32_t>(hdr[o + 1]) << 8) |
           (static_cast<uint32_t>(hdr[o + 2]) << 16) | (static_cast<uint32_t>(hdr[o + 3]) << 24);
  };
  auto u16 = [&](int o) -> uint32_t { return static_cast<uint32_t>(hdr[o]) | (static_cast<uint32_t>(hdr[o + 1]) << 8); };
  uint32_t off = u32(10);
  int32_t ww = static_cast<int32_t>(u32(18));
  int32_t hh = static_cast<int32_t>(u32(22));
  bool top = hh < 0;
  if (top) hh = -hh;
  if (u16(28) != 24 || u32(30) != 0 || ww < 1 || hh < 1) {
    std::fclose(f);
    throw Fail("interpret", "bitmap", 0, 0);
  }
  uint64_t need = static_cast<uint64_t>(ww) * static_cast<uint64_t>(hh);
  if (need != expect || (hh != 0 && static_cast<uint64_t>(ww) > need / static_cast<uint64_t>(hh))) {
    std::fclose(f);
    throw Fail("interpret", "bitmap", 0, 0);
  }
  if (std::fseek(f, static_cast<long>(off), SEEK_SET) != 0) {
    std::fclose(f);
    throw Fail("interpret", "bitmap", 0, 0);
  }
  int stride = (ww * 3 + 3) & ~3;
  std::vector<unsigned char> row(static_cast<size_t>(stride));
  std::vector<uint64_t> pix(static_cast<size_t>(need), 0);
  for (int32_t y = 0; y < hh; ++y) {
    if (std::fread(row.data(), 1, row.size(), f) != row.size()) {
      std::fclose(f);
      throw Fail("interpret", "bitmap", 0, 0);
    }
    int32_t desty = top ? y : hh - 1 - y;
    for (int32_t x = 0; x < ww; ++x) {
      unsigned b = row[static_cast<size_t>(x) * 3];
      unsigned g = row[static_cast<size_t>(x) * 3 + 1];
      unsigned r = row[static_cast<size_t>(x) * 3 + 2];
      pix[static_cast<size_t>(desty) * static_cast<size_t>(ww) + static_cast<size_t>(x)] =
          (static_cast<uint64_t>(r) << 16) | (static_cast<uint64_t>(g) << 8) | b;
    }
  }
  std::fclose(f);
  return pix;
}

uint64_t read_file_bytes(const std::string& path, uint64_t cap, int aux, std::vector<uint64_t>& out) {
  FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) throw Fail("interpret", "cannot read " + path, 0, 0);
  if (std::fseek(f, 0, SEEK_END) != 0) {
    std::fclose(f);
    throw Fail("interpret", "cannot read " + path, 0, 0);
  }
  long sz = std::ftell(f);
  if (sz < 0 || std::fseek(f, 0, SEEK_SET) != 0) {
    std::fclose(f);
    throw Fail("interpret", "cannot read " + path, 0, 0);
  }
  uint64_t size = static_cast<uint64_t>(sz);
  if (aux == 0 && size > cap) {
    std::fclose(f);
    throw Fail("interpret", "file is longer than the array", 0, 0);
  }
  uint64_t n = size < cap ? size : cap;
  out.resize(static_cast<size_t>(n));
  for (uint64_t i = 0; i < n; ++i) {
    int c = std::fgetc(f);
    if (c < 0) {
      std::fclose(f);
      throw Fail("interpret", "cannot read " + path, 0, 0);
    }
    out[static_cast<size_t>(i)] = static_cast<uint64_t>(static_cast<unsigned char>(c));
  }
  std::fclose(f);
  return n;
}

void note_call(Active* active, const Program& prog, int caller, int callee) {
  if (!active) return;
  active->calls[static_cast<size_t>(callee)]++;
  if (caller < 0) return;
  const std::string& name = prog.fns[static_cast<size_t>(caller)].shape.name;
  auto& row = active->callers[static_cast<size_t>(callee)];
  if (std::find(row.begin(), row.end(), name) == row.end()) row.push_back(name);
}

bool outside_range(const Insn& in, uint64_t raw) {
  int bits = in.atom->bits;
  uint64_t m = mask_bits(bits);
  uint64_t x = raw & m;
  uint64_t lo = in.imm_lo & m;
  uint64_t hi = in.imm_hi & m;
  uint64_t off = (x - lo) & m;
  uint64_t span = (hi - lo) & m;
  return off > span;
}

struct Mem {
  std::vector<uint64_t> cell;
  std::vector<uint8_t> live;
  std::vector<uint8_t> flag;
  std::vector<char> is_mutex;
  std::vector<int> locks;
  struct Extent {
    uint64_t start = 0;
    uint64_t count = 0;
  };
  std::vector<Extent> extent;
  /* Armed @static @mutex cells. The frame is new on each call. The mark is not. */
  std::unordered_map<std::string, char> mutex_on;
  std::unordered_map<std::string, std::vector<uint64_t>> sticky;
  std::vector<std::string> sticky_key;
  std::vector<uint32_t> sticky_at;
  std::unordered_map<uint32_t, std::pair<uint64_t, std::vector<uint64_t>>> forks;
  bool* printed = nullptr;

  void grow() {
    size_t n = cell.size();
    if (live.size() < n) live.resize(n, 1);
    if (flag.size() < n) flag.resize(n, 0);
    if (is_mutex.size() < n) is_mutex.resize(n, 0);
    if (locks.size() < n) locks.resize(n, 0);
    if (sticky_key.size() < n) sticky_key.resize(n);
    if (sticky_at.size() < n) sticky_at.resize(n, 0);
  }

  uint64_t remain(uint64_t addr) const {
    for (const Extent& e : extent) {
      if (addr >= e.start && addr < e.start + e.count) return e.start + e.count - addr;
    }
    return 0;
  }

  uint32_t alloc(uint32_t n) {
    if (cell.empty()) cell.push_back(0);
    constexpr uint32_t page = 512;
    uint32_t base = static_cast<uint32_t>(cell.size());
    uint32_t room = page - (base % page);
    if (n > room) {
      cell.resize(static_cast<size_t>(base) + room, 0);
      base = static_cast<uint32_t>(cell.size());
    }
    cell.resize(static_cast<size_t>(base) + n, 0);
    grow();
    return base;
  }
};

bool shares_cells(const Program& prog, int idx, std::vector<char>& seen) {
  if (idx < 0 || static_cast<size_t>(idx) >= prog.fns.size()) return true;
  if (seen[static_cast<size_t>(idx)]) return false;
  seen[static_cast<size_t>(idx)] = 1;
  const BcFunc& c = prog.fns[static_cast<size_t>(idx)];
  if (c.cell_ptr) return true;
  for (uint8_t f : c.flag) {
    if (f & (kFlagStatic | kFlagMutex)) return true;
  }
  for (const Insn& in : c.code) {
    if (in.op == Op::Call) {
      if (shares_cells(prog, static_cast<int>(in.imm), seen)) return true;
      continue;
    }
    if (in.op == Op::Print || in.op == Op::Lock || in.op == Op::Unlock || in.op == Op::Store || in.op == Op::Load ||
        in.op == Op::Addr || in.op == Op::Pause || in.op == Op::Fork || in.op == Op::Start || in.op == Op::Watch ||
        in.op == Op::SaveBmp || in.op == Op::LoadBytes || in.op == Op::LoadBmp || in.op == Op::Mutate ||
        in.op == Op::Replace || in.op == Op::Rollback || in.op == Op::Annot || in.op == Op::Self || in.op == Op::CoReset || in.op == Op::Rel) {
      return true;
    }
  }
  return false;
}

bool lane_private(const Program& prog, int idx) {
  if (idx < 0 || static_cast<size_t>(idx) >= prog.fns.size()) return false;
  const BcFunc& c = prog.fns[static_cast<size_t>(idx)];
  if (c.shape.inputs.size() != 1 || !c.shape.inputs[0].atom || c.shape.inputs[0].atom->name != "i32") return false;
  if (c.shape.outputs.size() != 1 || !c.shape.outputs[0].atom || c.shape.outputs[0].atom->name != "f64") return false;
  std::vector<char> seen(prog.fns.size(), 0);
  return !shares_cells(prog, idx, seen);
}

uint64_t run_fn(Program& prog, int index, const std::vector<uint64_t>& args, int caller, Active* active, Mem& mem, Jit* jit,
                const std::string& fork_src);

uint64_t run_once(Program& prog, int index, const std::vector<uint64_t>& args, int caller, Active* active, Mem& mem, Jit* jit,
                const std::string& fork_src) {
  const BcFunc& fn = (jit && index >= 0 && static_cast<size_t>(index) < jit->slot.size() && jit->slot[static_cast<size_t>(index)].body)
                         ? *jit->slot[static_cast<size_t>(index)].body
                         : prog.fns[static_cast<size_t>(index)];
  note_call(active, prog, caller, index);
  if (args.size() != fn.shape.inputs.size()) throw Fail("interpret", fn.shape.name + " argument count", 0, 0);
  RunPush pushed(index);
  std::vector<int> at(1, -1);
  for (size_t i = 0; i < fn.code.size(); ++i) {
    if (fn.code[i].op != Op::Label) continue;
    if (fn.code[i].imm >= at.size()) at.resize(fn.code[i].imm + 1, -1);
    at[fn.code[i].imm] = static_cast<int>(i);
  }
  uint32_t mark = static_cast<uint32_t>(mem.cell.size());
  size_t ext_mark = mem.extent.size();
  struct Release {
    Mem& mem;
    uint32_t mark;
    size_t ext;
    Release(Mem& m, uint32_t k, size_t e) : mem(m), mark(k), ext(e) {}
    Release(const Release&) = delete;
    Release& operator=(const Release&) = delete;
    ~Release() {
      mem.cell.resize(mark);
      if (mem.live.size() > mark) mem.live.resize(mark);
      if (mem.flag.size() > mark) mem.flag.resize(mark);
      if (mem.is_mutex.size() > mark) mem.is_mutex.resize(mark);
      if (mem.locks.size() > mark) mem.locks.resize(mark);
      if (mem.sticky_key.size() > mark) mem.sticky_key.resize(mark);
      if (mem.sticky_at.size() > mark) mem.sticky_at.resize(mark);
      if (mem.extent.size() > ext) mem.extent.resize(ext);
    }
  } release(mem, mark, ext_mark);
  uint32_t base = mem.alloc(fn.nslots);
  for (uint32_t i = 0; i < fn.nslots; ++i) {
    uint8_t f = i < fn.flag.size() ? fn.flag[i] : 0;
    mem.flag[base + i] = f;
    mem.live[base + i] = (f & kFlagTracked) ? 2 : 1;
    mem.is_mutex[base + i] = 0;
    mem.locks[base + i] = 0;
  }
  for (size_t i = 0; i < args.size(); ++i) {
    mem.cell[base + i] = args[i];
    mem.live[base + i] = 1;
  }
  for (uint32_t s = 0; s < fn.nslots;) {
    uint8_t f = s < fn.flag.size() ? fn.flag[s] : 0;
    if ((f & kFlagStatic) == 0 || s >= fn.slot_name.size()) {
      ++s;
      continue;
    }
    uint32_t e = s + 1;
    while (e < fn.nslots && e < fn.flag.size() && e < fn.slot_name.size() && (fn.flag[e] & kFlagStatic) &&
           fn.slot_name[e] == fn.slot_name[s]) {
      ++e;
    }
    std::string key = fn.shape.name + ":" + fn.slot_name[s] + ":" + std::to_string(s);
    bool multi = e - s > 1;
    for (uint32_t k = s; k < e; ++k) {
      mem.sticky_key[base + k] = key;
      mem.sticky_at[base + k] = k - s;
      if (multi) mem.live[base + k] = 1;
    }
    s = e;
  }
  for (uint32_t s = 0; s < fn.nslots;) {
    uint32_t e = s + 1;
    const std::string name = s < fn.slot_name.size() ? fn.slot_name[s] : std::string();
    if (!name.empty()) {
      while (e < fn.nslots && e < fn.slot_name.size() && fn.slot_name[e] == name) ++e;
    }
    mem.extent.push_back(Mem::Extent{static_cast<uint64_t>(base) + s, static_cast<uint64_t>(e - s)});
    s = e;
  }
  for (uint32_t k = 0; k < fn.nslots; ++k) {
    uint32_t abs = base + k;
    if ((mem.flag[abs] & kFlagMutex) == 0 || mem.sticky_key[abs].empty()) continue;
    std::string key = mem.sticky_key[abs] + "#" + std::to_string(mem.sticky_at[abs]);
    auto hit = mem.mutex_on.find(key);
    if (hit != mem.mutex_on.end() && hit->second) mem.is_mutex[abs] = 1;
  }
  auto remember = [&](uint32_t abs) {
    if (abs >= mem.sticky_key.size()) return;
    const std::string& key = mem.sticky_key[abs];
    if (key.empty()) return;
    auto hit = mem.sticky.find(key);
    if (hit == mem.sticky.end() || hit->second.empty()) return;
    uint32_t ix = mem.sticky_at[abs];
    if (ix < hit->second.size()) hit->second[ix] = mem.cell[abs];
  };
  auto keep_mutex = [&](uint32_t abs) {
    if (abs >= mem.sticky_key.size() || mem.sticky_key[abs].empty()) return;
    if ((mem.flag[abs] & kFlagMutex) == 0 || !mem.is_mutex[abs]) return;
    mem.mutex_on[mem.sticky_key[abs] + "#" + std::to_string(mem.sticky_at[abs])] = 1;
  };
  auto at_slot = [&](uint32_t slot) -> uint64_t& { return mem.cell[base + slot]; };
  auto read_check = [&](uint32_t abs, int line) {
    if (abs >= mem.flag.size()) return;
    uint8_t f = mem.flag[abs];
    if ((f & kFlagMutex) && mem.is_mutex[abs] && mem.locks[abs] == 0) throw Fail("interpret", "outside lock or hold", line, 0);
    if (f & kFlagTracked) {
      if (mem.live[abs] == 2) throw Fail("interpret", "absent", line, 0);
      if (mem.live[abs] == 0 && (f & kFlagEphemeral)) throw Fail("interpret", "a second use of @ephemeral", line, 0);
    }
  };
  auto consume = [&](uint32_t abs) {
    if (abs >= mem.flag.size()) return;
    uint8_t f = mem.flag[abs];
    if ((f & kFlagTracked) && (f & kFlagEphemeral) && mem.live[abs] == 1) mem.live[abs] = 0;
  };
  auto note_slot = [&](uint32_t slot, int line) {
    uint32_t abs = base + slot;
    uint8_t f = slot < fn.flag.size() ? fn.flag[slot] : 0;
    if ((f & kFlagMutex) && mem.is_mutex[abs] && mem.locks[abs] == 0) throw Fail("interpret", "outside lock or hold", line, 0);
    if (f & kFlagTracked) mem.live[abs] = 1;
    if (f & kFlagMutex) mem.is_mutex[abs] = 1;
    keep_mutex(abs);
    remember(abs);
  };
  auto note_abs = [&](uint32_t abs, int line) {
    if (abs == 0 || abs >= mem.cell.size()) throw Fail("interpret", "absent pointer", line, 0);
    uint8_t f = mem.flag[abs];
    if ((f & kFlagMutex) && mem.is_mutex[abs] && mem.locks[abs] == 0) throw Fail("interpret", "outside lock or hold", line, 0);
    if (f & kFlagTracked) mem.live[abs] = 1;
    if (f & kFlagMutex) mem.is_mutex[abs] = 1;
    keep_mutex(abs);
  };
  auto apply_write = [&](const Insn& in) {
    if (in.atom && vec_name(in.atom->name)) {
      int n = vec_lanes(in.atom->name);
      Atom elem;
      elem.name = in.atom->name == "i32x8" ? "i32" : in.atom->name == "i64x4" ? "i64" : "f64";
      elem.family = elem.name == "f64" ? Family::Float : Family::SignedInt;
      elem.bits = elem.name == "i32" ? 32 : 64;
      for (int i = 0; i < n; ++i) {
        at_slot(in.dst + static_cast<uint32_t>(i)) =
            apply(in.op, elem, at_slot(in.lhs + static_cast<uint32_t>(i)), at_slot(in.rhs + static_cast<uint32_t>(i)), "interpret");
        note_slot(in.dst + static_cast<uint32_t>(i), in.line);
      }
      return;
    }
    const Atom* numeric = in.src ? in.src : in.atom;
    try {
      at_slot(in.dst) = apply(in.op, *numeric, at_slot(in.lhs), in.op == Op::BitNot || in.op == Op::Not || in.op == Op::Neg ? 0 : at_slot(in.rhs), "interpret");
    } catch (const Fail& err) {
      if (fn.divzero && std::string(err.what()).find("division by zero") != std::string::npos) {
        at_slot(in.dst) = div_stand_in(*numeric, fn.divzero);
      } else {
        throw Fail("interpret", err.what(), in.line, 0);
      }
    }
    note_slot(in.dst, in.line);
  };
  size_t ip = 0;
  while (ip < fn.code.size()) {
    const Insn& in = fn.code[ip];
    switch (in.op) {
      case Op::Imm:
        at_slot(in.dst) = in.imm;
        note_slot(in.dst, in.line);
        break;
      case Op::Mov: {
        uint32_t src = base + in.lhs;
        read_check(src, in.line);
        uint64_t value = mem.cell[src];
        consume(src);
        at_slot(in.dst) = value;
        note_slot(in.dst, in.line);
        break;
      }
      case Op::Not:
      case Op::Neg:
      case Op::BitNot:
        apply_write(in);
        break;
      case Op::Label:
        break;
      case Op::Jmp:
        ip = static_cast<size_t>(at.at(in.imm));
        continue;
      case Op::Br:
        if ((at_slot(in.lhs) & 1ull) == 0) {
          ip = static_cast<size_t>(at.at(in.imm));
          continue;
        }
        break;
      case Op::BrRange:
        if (outside_range(in, at_slot(in.lhs))) {
          ip = static_cast<size_t>(at.at(in.imm));
          continue;
        }
        break;
      case Op::Threads:
        at_slot(in.dst) = host_threads();
        note_slot(in.dst, in.line);
        break;
      case Op::Freemem:
        at_slot(in.dst) = host_freemem();
        note_slot(in.dst, in.line);
        break;
      case Op::Mutate:
        at_slot(in.dst) = static_cast<uint64_t>(fork_live(prog, in.lhs, in.rhs, fork_src));
        note_slot(in.dst, in.line);
        break;
      case Op::Replace: {
        int parent = static_cast<int>(in.lhs);
        int child = static_cast<int>(in.rhs);
        if (!jit || parent < 0 || child < 0 || static_cast<size_t>(parent) >= prog.fns.size() ||
            static_cast<size_t>(child) >= prog.fns.size()) {
          throw Fail("interpret", "replace wants an inlined function", in.line, 0);
        }
        const BcFunc& dst = prog.fns[static_cast<size_t>(parent)];
        const BcFunc& src = prog.fns[static_cast<size_t>(child)];
        auto same = [](const std::vector<VarShape>& a, const std::vector<VarShape>& b) {
          if (a.size() != b.size()) return false;
          for (size_t i = 0; i < a.size(); ++i) {
            if (!a[i].atom || !b[i].atom || a[i].atom->name != b[i].atom->name) return false;
          }
          return true;
        };
        if (!same(dst.shape.inputs, src.shape.inputs) || !same(dst.shape.outputs, src.shape.outputs)) {
          throw Fail("interpret", "replace wants the same shape", in.line, 0);
        }
        if (parent == index) throw Fail("interpret", "replace of a running function", in.line, 0);
        jit_hook(*jit, parent);
        std::vector<uint64_t> probe(src.shape.inputs.size(), 0);
        uint64_t oracle = run_fn(prog, child, probe, index, active, mem, jit, fork_src);
        int recorded = 0;
        if (!fork_src.empty()) {
          recorded = fork_live(prog, static_cast<uint32_t>(parent), static_cast<uint32_t>(child), fork_src, "replace", false);
        }
        BcFunc body = src;
        body.shape.name = dst.shape.name;
        body.shape.inputs = dst.shape.inputs;
        body.shape.outputs = dst.shape.outputs;
        body.shape.mutators = dst.shape.mutators;
        bool ok = jit_swap(*jit, parent, std::move(body), probe, oracle);
        if (ok) {
          if (recorded) install_body(prog.fns[static_cast<size_t>(parent)], prog.fns[static_cast<size_t>(child)]);
          else take_body(prog.fns[static_cast<size_t>(parent)], prog.fns[static_cast<size_t>(child)]);
          if (!fork_src.empty()) write_flow(prog, fork_src);
        } else if (recorded) {
          rollback_record(fork_src, dst.shape.name);
        }
        at_slot(in.dst) = ok ? 1 : 0;
        note_slot(in.dst, in.line);
        break;
      }
      case Op::Addr:
        at_slot(in.dst) = static_cast<uint64_t>(base) + in.lhs;
        note_slot(in.dst, in.line);
        break;
      case Op::Load: {
        uint64_t addr = at_slot(in.lhs);
        if (addr == 0 || addr >= mem.cell.size()) throw Fail("interpret", "absent pointer", in.line, 0);
        read_check(static_cast<uint32_t>(addr), in.line);
        at_slot(in.dst) = mem.cell[static_cast<size_t>(addr)];
        consume(static_cast<uint32_t>(addr));
        note_slot(in.dst, in.line);
        break;
      }
      case Op::Store: {
        uint64_t addr = at_slot(in.lhs);
        note_abs(static_cast<uint32_t>(addr), in.line);
        mem.cell[static_cast<size_t>(addr)] = at_slot(in.rhs);
        if ((mem.flag[static_cast<size_t>(addr)] & kFlagTracked)) mem.live[static_cast<size_t>(addr)] = 1;
        if (mem.flag[static_cast<size_t>(addr)] & kFlagMutex) mem.is_mutex[static_cast<size_t>(addr)] = 1;
        keep_mutex(static_cast<uint32_t>(addr));
        remember(static_cast<uint32_t>(addr));
        break;
      }
      case Op::Call: {
        std::vector<uint64_t> call_args;
        call_args.reserve(in.args.size());
        for (uint32_t arg : in.args) call_args.push_back(at_slot(arg));
        int callee = static_cast<int>(in.imm);
        if (jit && jit_held(*jit, callee)) throw Fail("interpret", "jit replace is not ready", in.line, 0);
        uint64_t got = 0;
        if (jit && jit_native(*jit, prog, callee, call_args, got)) {
          note_call(active, prog, index, callee);
        } else {
          timespec ts{};
          clock_gettime(CLOCK_MONOTONIC, &ts);
          int64_t t0 = static_cast<int64_t>(ts.tv_sec) * 1000000 + ts.tv_nsec / 1000;
          got = run_fn(prog, callee, call_args, index, active, mem, jit, fork_src);
          clock_gettime(CLOCK_MONOTONIC, &ts);
          int64_t t1 = static_cast<int64_t>(ts.tv_sec) * 1000000 + ts.tv_nsec / 1000;
          if (jit && callee >= 0 && static_cast<size_t>(callee) < jit->slot.size()) {
            jit->slot[static_cast<size_t>(callee)].interp_us += t1 - t0;
            jit->slot[static_cast<size_t>(callee)].interp_calls++;
            jit_consider(*jit, prog, callee, call_args, got);
          }
        }
        if (in.atom && in.dst < fn.nslots) {
          at_slot(in.dst) = got;
          note_slot(in.dst, in.line);
        }
        break;
      }
      case Op::Ret:
        if (in.dst >= fn.nslots) return 0;
        return at_slot(in.dst);
      case Op::Print: {
        if (mem.printed) *mem.printed = true;
        const Atom& atom = *in.atom;
        uint64_t bits = at_slot(in.lhs);
        if (atom.family == Family::Bool || atom.name == "bool") {
          std::cout << ((bits & 1ull) ? "true\n" : "false\n");
        } else if (atom.family == Family::Float) {
          double d = 0;
          std::memcpy(&d, &bits, 8);
          char buf[64];
          std::snprintf(buf, sizeof buf, "%.9f", d);
          std::cout << buf << '\n';
        } else if (atom.family == Family::SignedInt || atom.family == Family::Enum) {
          std::cout << static_cast<long long>(signed_result(bits, atom.family == Family::Enum ? atom : atom)) << '\n';
        } else {
          uint64_t m = mask_bits(atom.bits);
          std::cout << static_cast<unsigned long long>(bits & m) << '\n';
        }
        break;
      }
      case Op::Cast:
        try {
          at_slot(in.dst) = cast_bits(*in.src, *in.atom, at_slot(in.lhs), "interpret");
        } catch (const Fail& err) {
          throw Fail("interpret", err.what(), in.line, 0);
        }
        note_slot(in.dst, in.line);
        break;
      case Op::State:
        at_slot(in.dst) = mem.live[base + in.lhs];
        note_slot(in.dst, in.line);
        break;
      case Op::StaticInit: {
        std::string key = fn.shape.name + ":" + (in.dst < fn.slot_name.size() ? fn.slot_name[in.dst] : "") + ":" +
                          std::to_string(in.dst);
        uint32_t run = 1;
        while (in.dst + run < fn.nslots && in.dst + run < fn.flag.size() && in.dst + run < fn.slot_name.size() &&
               (fn.flag[in.dst + run] & kFlagStatic) && fn.slot_name[in.dst + run] == fn.slot_name[in.dst]) {
          ++run;
        }
        if (in.imm == 0) {
          auto hit = mem.sticky.find(key);
          if (hit != mem.sticky.end() && hit->second.size() == run) {
            for (uint32_t i = 0; i < run; ++i) {
              mem.cell[base + in.dst + i] = hit->second[i];
              mem.live[base + in.dst + i] = 1;
            }
            ip = static_cast<size_t>(at.at(in.lhs));
            continue;
          }
        } else if (in.imm == 2) {
          auto hit = mem.sticky.find(key);
          if (hit != mem.sticky.end() && hit->second.size() == run) {
            for (uint32_t i = 0; i < run; ++i) hit->second[i] = mem.cell[base + in.dst + i];
          }
        } else {
          auto& vec = mem.sticky[key];
          vec.resize(run);
          for (uint32_t i = 0; i < run; ++i) vec[i] = mem.cell[base + in.dst + i];
        }
        break;
      }
      case Op::Fork: {
        std::vector<uint64_t> extra;
        extra.reserve(in.args.size());
        for (uint32_t arg : in.args) extra.push_back(at_slot(arg));
        mem.forks[static_cast<uint32_t>(in.imm)] = {at_slot(in.lhs), std::move(extra)};
        break;
      }
      case Op::Start: {
        auto hit = mem.forks.find(static_cast<uint32_t>(in.imm));
        uint64_t count = hit == mem.forks.end() ? 0 : hit->second.first;
        const std::vector<uint64_t> extra = hit == mem.forks.end() ? std::vector<uint64_t>{} : hit->second.second;
        if (count < 1 || count > 64) throw Fail("interpret", "lane count is outside 1 .. 64", in.line, 0);
        std::vector<uint64_t> got(static_cast<size_t>(count), 0);
        std::vector<std::string> errs(static_cast<size_t>(count));
        bool parallel = lane_private(prog, static_cast<int>(in.imm));
        auto one = [&](uint64_t lane, Mem& local, Active* act, Jit* j) {
          std::vector<uint64_t> call_args;
          call_args.push_back(lane);
          call_args.insert(call_args.end(), extra.begin(), extra.end());
          return run_fn(prog, static_cast<int>(in.imm), call_args, index, act, local, j, fork_src);
        };
        if (parallel && count > 1) {
          std::vector<std::thread> ts;
          ts.reserve(static_cast<size_t>(count));
          for (uint64_t lane = 0; lane < count; ++lane) {
            ts.emplace_back([&, lane]() {
              try {
                Mem local;
                got[lane] = one(lane, local, nullptr, nullptr);
              } catch (const Fail& err) {
                errs[lane] = err.what();
              }
            });
          }
          for (std::thread& t : ts) t.join();
        } else {
          for (uint64_t lane = 0; lane < count; ++lane) {
            try {
              got[lane] = one(lane, mem, active, jit);
            } catch (const Fail& err) {
              errs[lane] = err.what();
            }
          }
        }
        for (uint64_t lane = 0; lane < count; ++lane) {
          if (!errs[lane].empty()) throw Fail("interpret", errs[lane], in.line, 0);
        }
        double sum = 0;
        for (uint64_t lane = 0; lane < count; ++lane) {
          double d = 0;
          std::memcpy(&d, &got[lane], 8);
          sum += d;
        }
        uint64_t bits = 0;
        std::memcpy(&bits, &sum, 8);
        at_slot(in.dst) = bits;
        note_slot(in.dst, in.line);
        break;
      }
      case Op::Lock:
      case Op::Unlock: {
        uint64_t addr = at_slot(in.lhs);
        if (addr == 0 || addr >= mem.locks.size()) throw Fail("interpret", "absent pointer", in.line, 0);
        if (in.op == Op::Lock) mem.locks[static_cast<size_t>(addr)]++;
        else if (mem.locks[static_cast<size_t>(addr)] > 0) mem.locks[static_cast<size_t>(addr)]--;
        break;
      }
      case Op::SlotAdd:
        at_slot(in.dst) = at_slot(in.lhs) + at_slot(in.rhs);
        note_slot(in.dst, in.line);
        break;
      case Op::Clock: {
        timespec ts{};
        if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) throw Fail("interpret", "clock: the host cannot ask", in.line, 0);
        double sec = static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
        uint64_t bits = 0;
        std::memcpy(&bits, &sec, 8);
        at_slot(in.dst) = bits;
        note_slot(in.dst, in.line);
        break;
      }
      case Op::Watch: {
        if (mem.printed) *mem.printed = true;
        double dt = 0;
        double val = 0;
        uint64_t db = at_slot(in.lhs);
        uint64_t vb = at_slot(in.rhs);
        std::memcpy(&dt, &db, 8);
        std::memcpy(&val, &vb, 8);
        char buf[160];
        std::snprintf(buf, sizeof buf, "%s %.6f %.9f\n", in.note.c_str(), dt, val);
        std::cout << buf;
        break;
      }
      case Op::SaveBmp: {
        int32_t width = static_cast<int32_t>(at_slot(in.args[0]) & 0xffffffffu);
        int32_t height = static_cast<int32_t>(at_slot(in.args[1]) & 0xffffffffu);
        int bits = static_cast<int>(in.imm);
        uint64_t addr = at_slot(in.lhs);
        uint64_t span = mem.remain(addr);
        int ok = save_cells_bmp(mem.cell.data(), mem.cell.size(), addr, width, height, in.note, bits, span);
        if (!ok && in.imm_hi) throw Fail("interpret", "savebmp failed", in.line, 0);
        if (in.dst < fn.nslots) {
          at_slot(in.dst) = static_cast<uint64_t>(ok);
          note_slot(in.dst, in.line);
        }
        break;
      }
      case Op::LoadBytes: {
        uint64_t addr = at_slot(in.lhs);
        std::vector<uint64_t> bytes;
        uint64_t n = 0;
        try {
          n = read_file_bytes(in.note, in.imm, static_cast<int>(in.imm_lo), bytes);
        } catch (const Fail& err) {
          throw Fail("interpret", err.what(), in.line, 0);
        }
        if (n > 0 && (addr == 0 || addr >= mem.cell.size() || n > mem.cell.size() - addr)) {
          throw Fail("interpret", "cannot read " + in.note, in.line, 0);
        }
        for (uint64_t i = 0; i < n; ++i) {
          uint32_t abs = static_cast<uint32_t>(addr + i);
          mem.cell[abs] = bytes[i];
          if (mem.flag[abs] & kFlagTracked) mem.live[abs] = 1;
          remember(abs);
        }
        if (in.dst < fn.nslots) {
          at_slot(in.dst) = n;
          note_slot(in.dst, in.line);
        }
        break;
      }
      case Op::LoadBmp: {
        uint64_t addr = at_slot(in.lhs);
        std::vector<uint64_t> pix;
        try {
          pix = read_bmp_pixels(in.note, in.imm);
        } catch (const Fail& err) {
          throw Fail("interpret", err.what(), in.line, 0);
        }
        uint64_t n = pix.size();
        if (n > 0 && (addr == 0 || addr >= mem.cell.size() || n > mem.cell.size() - addr)) {
          throw Fail("interpret", "bitmap", in.line, 0);
        }
        for (uint64_t i = 0; i < n; ++i) {
          uint32_t abs = static_cast<uint32_t>(addr + i);
          mem.cell[abs] = pix[i];
          if (mem.flag[abs] & kFlagTracked) mem.live[abs] = 1;
          remember(abs);
        }
        break;
      }
      case Op::Trap:
        if (in.note == "onfail") {
          ip = static_cast<size_t>(at.at(in.imm));
          continue;
        }
        throw Fail("interpret", in.note.empty() ? "require failed" : in.note, in.line, 0);
      case Op::RngNew: {
        TpRng* made = nullptr;
        if (in.imm == 1) made = tp_rng_clone(reinterpret_cast<TpRng*>(at_slot(in.lhs)));
        else made = tp_rng_new(at_slot(in.lhs));
        if (!made) throw Fail("interpret", "rng failed", in.line, 0);
        at_slot(in.dst) = reinterpret_cast<uint64_t>(made);
        note_slot(in.dst, in.line);
        break;
      }
      case Op::Rand: {
        TpRng* eng = reinterpret_cast<TpRng*>(at_slot(in.lhs));
        int64_t lo = static_cast<int64_t>(at_slot(in.rhs));
        int64_t hi = in.args.empty() ? lo : static_cast<int64_t>(at_slot(in.args[0]));
        if (in.atom && in.atom->family == Family::SignedInt && in.atom->bits < 64) {
          lo = static_cast<int32_t>(lo);
          hi = static_cast<int32_t>(hi);
        }
        if (lo > hi) throw Fail("interpret", "rand range", in.line, 0);
        int bits = in.atom ? in.atom->bits : 32;
        at_slot(in.dst) = static_cast<uint64_t>(tp_rand_range(eng, lo, hi, bits));
        note_slot(in.dst, in.line);
        break;
      }
      case Op::Randf: {
        double d = tp_randf(reinterpret_cast<TpRng*>(at_slot(in.lhs)));
        uint64_t bits = 0;
        std::memcpy(&bits, &d, 8);
        at_slot(in.dst) = bits;
        note_slot(in.dst, in.line);
        break;
      }
      case Op::Dpbusd: {
        uint32_t a = static_cast<uint32_t>(at_slot(in.lhs));
        uint32_t b = static_cast<uint32_t>(at_slot(in.rhs));
        int32_t acc = static_cast<int32_t>(at_slot(in.args[0]));
        at_slot(in.dst) = static_cast<uint32_t>(tp_dpbusd(a, b, acc));
        note_slot(in.dst, in.line);
        break;
      }
      case Op::Rel: {
        tp_rel_enter(fn.shape.name.c_str());
        auto died = [&]() {
          if (!tp_rel_failed()) return false;
          throw Fail("interpret", tp_rel_error(), in.line, 0);
        };
        if (died()) break;
        auto i32s = [&](uint32_t s) { return static_cast<uint32_t>(static_cast<int32_t>(at_slot(s))); };
        auto f64s = [&](uint32_t s) {
          uint64_t bits = at_slot(s);
          double d = 0;
          std::memcpy(&d, &bits, 8);
          return d;
        };
        uint64_t rel = in.lhs < fn.nslots ? at_slot(in.lhs) : 0;
        if (in.imm == 0) {
          uint64_t id = tp_rel_ref(in.note.c_str());
          if (died()) break;
          at_slot(in.dst) = id;
        } else if (in.imm == 1) {
          uint64_t id = tp_rel_link(i32s(in.lhs), i32s(in.rhs), static_cast<int32_t>(at_slot(in.args[0])));
          if (died()) break;
          at_slot(in.dst) = id;
        } else if (in.imm == 5 || in.imm == 6) {
          double d = in.imm == 5 ? tp_rel_strength(rel) : tp_rel_pattern(rel);
          if (died()) break;
          uint64_t bits = 0;
          std::memcpy(&bits, &d, 8);
          at_slot(in.dst) = bits;
        } else if (in.imm == 11 || in.imm == 12) {
          int got = in.imm == 11 ? tp_rel_setstrength(rel, f64s(in.rhs)) : tp_rel_setpattern(rel, f64s(in.rhs));
          if (died()) break;
          at_slot(in.dst) = static_cast<uint32_t>(got);
        } else {
          int64_t got = 0;
          if (in.imm == 2) got = tp_rel_origin(rel);
          else if (in.imm == 3) got = tp_rel_dest(rel);
          else if (in.imm == 4) got = tp_rel_dir(rel);
          else if (in.imm == 7) got = tp_rel_kind(rel);
          else if (in.imm == 8) got = tp_rel_walk(rel, i32s(in.rhs));
          else if (in.imm == 9) {
            got = tp_rel_edit(rel, i32s(in.rhs), i32s(in.args[0]), static_cast<int32_t>(at_slot(in.args[1])));
          } else if (in.imm == 10) got = tp_rel_seal(rel);
          else if (in.imm == 13) got = tp_rel_setkind(rel, static_cast<int32_t>(at_slot(in.rhs)));
          else if (in.imm == 14) got = tp_rel_admit(rel);
          else throw Fail("interpret", "rel opcode", in.line, 0);
          if (died()) break;
          at_slot(in.dst) = static_cast<uint64_t>(got);
        }
        note_slot(in.dst, in.line);
        break;
      }
      case Op::Rollback: {
        if (!jit) throw Fail("interpret", "rollback wants the interpreter", in.line, 0);
        int find = find_fn(prog, in.note);
        if (find < 0) {
          at_slot(in.dst) = 0;
          note_slot(in.dst, in.line);
          break;
        }
        if (find == index) throw Fail("interpret", "rollback of a running function", in.line, 0);
        int steps = 1;
        if (in.imm == 1) {
          steps = static_cast<int>(static_cast<int32_t>(at_slot(in.lhs)));
          if (steps < 1) {
            at_slot(in.dst) = 0;
            note_slot(in.dst, in.line);
            break;
          }
        }
        int done = 0;
        BcFunc cur = prog.fns[static_cast<size_t>(find)];
        bool tracked = body_tracked(in.note);
        for (int step = 0; step < steps; ++step) {
          if (!tracked) {
            int moved = fork_src.empty() ? 0 : rollback_record(fork_src, in.note);
            if (!moved) break;
            ++done;
            continue;
          }
          BcFunc old;
          if (!rollback_body(in.note, cur, old)) break;
          int moved = fork_src.empty() ? 0 : rollback_record(fork_src, in.note);
          if (!moved) {
            rollback_body_undo(in.note, std::move(old));
            break;
          }
          cur = std::move(old);
          ++done;
        }
        if (!done) {
          at_slot(in.dst) = 0;
          note_slot(in.dst, in.line);
          break;
        }
        if (tracked) prog.fns[static_cast<size_t>(find)] = std::move(cur);
        if (static_cast<size_t>(find) < jit->slot.size()) {
          JitSlot& slot = jit->slot[static_cast<size_t>(find)];
          slot.body.reset();
          slot.dirty = false;
          slot.code = nullptr;
          slot.held = false;
        }
        if (!fork_src.empty()) write_flow(prog, fork_src);
        at_slot(in.dst) = static_cast<uint64_t>(done);
        note_slot(in.dst, in.line);
        break;
      }
      case Op::Annot: {
        if (in.imm == 0) {
          if (!set_annot_where(in.note)) throw Fail("interpret", "annot wants ram, disk, or both", in.line, 0);
          AnnotWhere where = annot_where();
          at_slot(in.dst) = where == AnnotWhere::Ram ? 1 : where == AnnotWhere::Both ? 2 : 0;
        } else if (in.imm == 1) {
          at_slot(in.dst) = static_cast<uint64_t>(flush_annot(prog, fork_src));
        } else if (in.imm == 2) {
          auto cut = in.note.find('\n');
          std::string left = in.note.substr(0, cut);
          std::string right = cut == std::string::npos ? "" : in.note.substr(cut + 1);
          at_slot(in.dst) = static_cast<uint64_t>(compare_live(fork_src, left, right));
        } else if (in.imm == 3) {
          at_slot(in.dst) = static_cast<uint64_t>(merge_live(fork_src, in.note));
        } else if (in.imm == 4) {
          if (in.args.size() != 3) throw Fail("interpret", "steps wants five arguments", in.line, 0);
          int32_t trial = static_cast<int32_t>(at_slot(in.lhs));
          int32_t body = static_cast<int32_t>(at_slot(in.rhs));
          double seconds = 0;
          double value = 0;
          std::memcpy(&seconds, &at_slot(in.args[0]), 8);
          std::memcpy(&value, &at_slot(in.args[1]), 8);
          int32_t decision = static_cast<int32_t>(at_slot(in.args[2]));
          static int opened = 0;
          FILE* out = std::fopen("stepstaken.md", opened ? "a" : "w");
          if (!out) throw Fail("interpret", "steps cannot write stepstaken.md", in.line, 0);
          if (!opened) {
            std::fputs("# steps\n\n", out);
            std::fputs("Each row is one trial. `fast` is the straight polynomial. `mid` and `slow` return the same value and then waste time. `bad` returns 0. A correct batch is 288, which is 8 times 36, and the same body at `x = 0` must be 1. `take` is the first correct time. `replace` is a faster correct time. `keep` is correct and slower. `reject` fails the value check. `install` is the body copied onto `live`.\n\n", out);
            std::fputs("| trial | body | seconds | value | decision |\n", out);
            std::fputs("|---:|---|---:|---:|---|\n", out);
            opened = 1;
          }
          const char* names[] = {"fast", "mid", "slow", "bad"};
          const char* who = (body >= 0 && body < 4) ? names[body] : "?";
          const char* what = "reject";
          if (decision == 1) what = "take";
          else if (decision == 2) what = "keep";
          else if (decision == 3) what = "replace";
          else if (decision == 4) what = "install";
          if (decision == 4) std::fprintf(out, "| install | %s | | %.9f | install |\n", who, value);
          else std::fprintf(out, "| %d | %s | %.9f | %.9f | %s |\n", trial, who, seconds, value, what);
          std::fclose(out);
        } else {
          throw Fail("interpret", "annot opcode", in.line, 0);
        }
        if (in.imm != 4) note_slot(in.dst, in.line);
        break;
      }
      case Op::Self: {
        if (in.imm == 2) {
          int parent = static_cast<int>(in.lhs);
          int child = static_cast<int>(in.rhs);
          if (parent < 0 || child < 0 || static_cast<size_t>(parent) >= prog.fns.size() ||
              static_cast<size_t>(child) >= prog.fns.size()) {
            throw Fail("interpret", "halt wants a function", in.line, 0);
          }
          const BcFunc& was = shown_fn(prog, jit, parent);
          const BcFunc& now = prog.fns[static_cast<size_t>(child)];
          if (!same_ends(was, now)) throw Fail("interpret", "halt wants the same shape", in.line, 0);
          if (parent != index && running_fn(parent)) throw Fail("interpret", "halt of a running function", in.line, 0);
          if (body_text(was) == body_text(now)) {
            at_slot(in.dst) = 0;
            note_slot(in.dst, in.line);
            break;
          }
          if (!fork_src.empty()) {
            int recorded = fork_live(prog, static_cast<uint32_t>(parent), static_cast<uint32_t>(child), fork_src, "halt", false);
            if (!recorded) {
              at_slot(in.dst) = 0;
              note_slot(in.dst, in.line);
              break;
            }
          }
          if (parent == index) throw Restart{index, child, args};
          commit_halt(prog, parent, child, jit, fork_src);
          at_slot(in.dst) = 1;
          note_slot(in.dst, in.line);
          break;
        }
        int which = static_cast<int>(in.rhs);
        if (which < 0 || static_cast<size_t>(which) >= prog.fns.size()) throw Fail("interpret", "no such function", in.line, 0);
        std::string text;
        if (in.imm == 0) {
          text = body_text(shown_fn(prog, jit, which));
        } else if (in.imm == 1) {
          char* raw = tp_rel_export(prog.fns[static_cast<size_t>(which)].shape.name.c_str());
          if (!raw) throw Fail("interpret", tp_rel_error() ? tp_rel_error() : "rel segment", in.line, 0);
          text = raw;
          std::free(raw);
        } else if (in.imm == 3) {
          text = flow_text(prog, static_cast<uint32_t>(which));
        } else {
          throw Fail("interpret", "self opcode", in.line, 0);
        }
        uint64_t addr = at_slot(in.lhs);
        uint64_t cap = in.args.empty() ? in.imm_lo : static_cast<uint64_t>(static_cast<int32_t>(at_slot(in.args[0])));
        uint64_t n = static_cast<uint64_t>(text.size());
        if (static_cast<int64_t>(cap) < 0 || n > cap || (n > 0 && (addr == 0 || addr >= mem.cell.size() || n > mem.cell.size() - addr))) {
          const char* why = "self does not fit";
          if (in.imm == 0) why = "code does not fit";
          else if (in.imm == 1) why = "segment does not fit";
          else if (in.imm == 3) why = "index does not fit";
          throw Fail("interpret", why, in.line, 0);
        }
        for (uint64_t i = 0; i < n; ++i) {
          uint32_t abs = static_cast<uint32_t>(addr + i);
          mem.cell[abs] = static_cast<unsigned char>(text[static_cast<size_t>(i)]);
          if (mem.flag[abs] & kFlagTracked) mem.live[abs] = 1;
          remember(abs);
        }
        at_slot(in.dst) = n;
        note_slot(in.dst, in.line);
        break;
      }
      case Op::CoReset: {
        std::string prefix = in.note + ":";
        for (auto it = mem.sticky.begin(); it != mem.sticky.end();) {
          if (it->first.compare(0, prefix.size(), prefix) == 0) it = mem.sticky.erase(it);
          else ++it;
        }
        break;
      }
      default:
        apply_write(in);
        break;
    }
    ++ip;
  }
  if (fn.shape.outputs.empty()) return 0;
  throw Fail("interpret", "'" + fn.shape.name + "' did not return", 0, 0);
}

uint64_t run_fn(Program& prog, int index, const std::vector<uint64_t>& args, int caller, Active* active, Mem& mem, Jit* jit,
                const std::string& fork_src) {
  std::vector<uint64_t> live = args;
  for (int spin = 0;; ++spin) {
    if (spin >= 64) throw Fail("interpret", "halt did not settle", 0, 0);
    try {
      return run_once(prog, index, live, caller, active, mem, jit, fork_src);
    } catch (const Restart& r) {
      if (r.index != index) throw Fail("interpret", "halt of a running function", 0, 0);
      commit_halt(prog, index, r.child, jit, fork_src);
      live = r.args;
    }
  }
}

}  // namespace

int64_t interpret(Program& prog, const std::string& entry, Active* active, std::string* jit_log, bool* printed,
                  const std::string& fork_src) {
  int index = find_fn(prog, entry);
  if (index < 0) throw Fail("interpret", "no function '" + entry + "'", 0, 0);
  const BcFunc& fn = prog.fns[static_cast<size_t>(index)];
  if (!fn.shape.outputs.empty() && fn.shape.outputs[0].atom->family == Family::Float) {
    throw Fail("interpret", "this runner prints an integer result; " + fn.shape.outputs[0].atom->name + " stays in the bytecode", 0, 0);
  }
  if (active) {
    active->calls.assign(prog.fns.size(), 0);
    active->callers.assign(prog.fns.size(), {});
  }
  Mem mem;
  mem.printed = printed;
  Jit jit;
  jit_prepare(jit, prog);
  uint64_t bits = run_fn(prog, index, {}, -1, active, mem, &jit, fork_src);
  if (jit_log && jit.any) *jit_log = jit_report(prog, jit);
  if (fn.shape.outputs.empty()) return 0;
  return signed_result(bits, *fn.shape.outputs[0].atom);
}

int64_t call_value(Program& prog, uint32_t fn, const std::vector<uint64_t>& args) {
  if (fn >= prog.fns.size()) throw Fail("interpret", "no such function", 0, 0);
  const BcFunc& body = prog.fns[fn];
  if (body.shape.outputs.size() != 1 || !body.shape.outputs[0].atom) {
    throw Fail("interpret", "rewrite wants one result", 0, 0);
  }
  Mem mem;
  Jit jit;
  jit_prepare(jit, prog);
  uint64_t bits = run_fn(prog, static_cast<int>(fn), args, -1, nullptr, mem, &jit, "");
  return signed_result(bits, *body.shape.outputs[0].atom);
}

std::string active_report(const Program& prog, const Active& active) {
  std::string out;
  for (size_t i = 0; i < prog.fns.size(); ++i) {
    out += "symbol " + prog.fns[i].shape.name + " calls=" + std::to_string(i < active.calls.size() ? active.calls[i] : 0);
    out += " callers=";
    if (i >= active.callers.size() || active.callers[i].empty()) {
      out += "-";
    } else {
      for (size_t c = 0; c < active.callers[i].size(); ++c) {
        if (c) out += ",";
        out += active.callers[i][c];
      }
    }
    out += " cost=unknown\n";
  }
  return out;
}

}  // namespace tp
