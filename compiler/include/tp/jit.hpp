#pragma once

#include "tp/bytecode.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace tp {

/* One dispatch slot. The program names the function. This record holds the
   other page and the flip. It is not a pointer the program can load. */
struct JitSlot {
  bool inlined = false;
  bool dirty = false;
  bool dropped = false;
  void* page = nullptr;
  void* code = nullptr;
  int64_t compile_us = 0;
  int64_t native_us = 0;
  int64_t interp_us = 0;
  uint64_t native_calls = 0;
  uint64_t interp_calls = 0;
  std::string check = "-";
  /* Set by the replace hook before a new page exists. Native exec stays off
     until the swap has been checked. The old page is not written. */
  bool held = false;
  int warn = 0;
  std::string hook = "-";
  std::optional<BcFunc> body;
};

struct Jit {
  std::vector<JitSlot> slot;
  bool any = false;
  int gen = 0;
};

void jit_prepare(Jit& jit, const Program& prog);
/* After the interpreter has run this call. Compiles an @inlined function
   once, checks the native result against that oracle, then flips the slot. */
void jit_consider(Jit& jit, const Program& prog, int index, const std::vector<uint64_t>& args, uint64_t oracle);
bool jit_native(Jit& jit, const Program& prog, int index, const std::vector<uint64_t>& args, uint64_t& result);
/* Ahead of a swap. The next exec of this function is refused until jit_swap
   clears the hold. warn counts how many times the hook ran. */
void jit_hook(Jit& jit, int index);
bool jit_held(const Jit& jit, int index);
/* Compile body under its own name, check it, then point the slot at the new
   page. The previous page is closed only after that. A failed check leaves
   the hold set, so the old page is not entered either. */
bool jit_swap(Jit& jit, int index, BcFunc body, const std::vector<uint64_t>& args, uint64_t oracle);
std::string jit_report(const Program& prog, const Jit& jit);

}  // namespace tp
