#include "tp/mutate.hpp"

#include "tp/arch.hpp"
#include "tp/diag.hpp"

#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <cstdio>
#include <string>
#include <sys/wait.h>
#include <vector>

namespace tp {
namespace {

struct Sh {
  int code = 1;
  std::string text;
};

std::string quote(const std::string& s) {
  std::string out = "'";
  for (char c : s) {
    if (c == '\'') out += "'\\''";
    else out += c;
  }
  out += "'";
  return out;
}

Sh run(const std::string& cmd) {
  FILE* pipe = popen(("(" + cmd + ") 2>&1").c_str(), "r");
  Sh out;
  if (!pipe) return out;
  char buf[512];
  while (fgets(buf, sizeof buf, pipe)) out.text += buf;
  int status = pclose(pipe);
  out.code = WIFEXITED(status) ? WEXITSTATUS(status) : status;
  while (!out.text.empty() && (out.text.back() == '\n' || out.text.back() == '\r')) out.text.pop_back();
  return out;
}

std::string git(const std::string& repo, const std::string& args) {
  Sh out = run("GIT_AUTHOR_NAME=mutate GIT_AUTHOR_EMAIL=mutate@local GIT_COMMITTER_NAME=mutate GIT_COMMITTER_EMAIL=mutate@local git --git-dir=" +
               quote(repo) + " " + args);
  if (out.code != 0) throw Fail("mutate", out.text.empty() ? "git failed" : out.text, 0, 0);
  return out.text;
}

std::string branch_of(const std::string& name) {
  std::string out;
  for (char c : name) out += (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ? c : '_';
  if (out.empty()) out = "fn";
  return out;
}

int rets_of(const BcFunc& fn) {
  int n = 0;
  for (const Insn& in : fn.code)
    if (in.op == Op::Ret) ++n;
  return n;
}

std::string body_of(const BcFunc& fn) {
  std::ostringstream o;
  for (const Insn& in : fn.code) {
    o << arch_op_name(in.op);
    o << " t" << in.dst << " t" << in.lhs << " t" << in.rhs;
    o << " imm " << static_cast<int64_t>(in.imm);
    if (in.op == Op::BrRange) o << " lo " << static_cast<int64_t>(in.imm_lo) << " hi " << static_cast<int64_t>(in.imm_hi);
    o << "\n";
  }
  return o.str();
}

bool same_boundary(const BcFunc& a, const BcFunc& b) {
  return a.shape.inputs.size() == b.shape.inputs.size() && a.shape.outputs.size() == b.shape.outputs.size() &&
         rets_of(a) == rets_of(b);
}

std::string blob(const std::string& repo, const std::string& text) {
  std::string path = repo + ".body";
  {
    std::ofstream out(path);
    if (!out) throw Fail("mutate", "cannot write " + path, 0, 0);
    out << text;
  }
  std::string hash = git(repo, "hash-object -w " + quote(path));
  std::filesystem::remove(path);
  return hash;
}

std::string tree_of(const std::string& repo, const std::string& hash) {
  std::string path = repo + ".tree";
  {
    std::ofstream out(path);
    if (!out) throw Fail("mutate", "cannot write " + path, 0, 0);
    out << "100644 blob " << hash << "\tbody\n";
  }
  std::string id = git(repo, "mktree < " + quote(path));
  std::filesystem::remove(path);
  return id;
}

}  // namespace

void write_forks(const Program& before, const Program& after, const std::string& src) {
  Sh have = run("git --version");
  if (have.code != 0) throw Fail("mutate", "git is required", 0, 0);
  std::string repo = src + ".tpth_fork.git";
  std::filesystem::remove_all(repo);
  Sh made = run("git init --bare --quiet " + quote(repo));
  if (made.code != 0) throw Fail("mutate", made.text.empty() ? "git init failed" : made.text, 0, 0);
  for (const BcFunc& old : before.fns) {
    const BcFunc* now = nullptr;
    for (const BcFunc& fn : after.fns) {
      if (fn.shape.name == old.shape.name) now = &fn;
    }
    if (!now) continue;
    std::string was = body_of(old);
    std::string got = body_of(*now);
    if (was == got || !same_boundary(old, *now)) continue;
    std::string name = branch_of(old.shape.name);
    std::string parent = git(repo, "commit-tree " + tree_of(repo, blob(repo, was)) + " -m " + quote("parent " + name));
    std::string msg = "mutate " + name + " in " + std::to_string(old.shape.inputs.size()) + " out " +
                      std::to_string(old.shape.outputs.size()) + " rets " + std::to_string(rets_of(old));
    std::string child = git(repo, "commit-tree " + tree_of(repo, blob(repo, got)) + " -p " + parent + " -m " + quote(msg));
    git(repo, "update-ref refs/heads/fn/" + name + " " + child);
  }
}

int fork_live(const Program& prog, uint32_t parent, uint32_t child, const std::string& src, const std::string& note) {
  if (src.empty()) throw Fail("mutate", "no source path", 0, 0);
  if (parent >= prog.fns.size() || child >= prog.fns.size()) throw Fail("mutate", "no such function", 0, 0);
  const BcFunc& old = prog.fns[parent];
  const BcFunc& now = prog.fns[child];
  if (!same_boundary(old, now)) return 0;
  std::string was = body_of(old);
  std::string got = body_of(now);
  if (was == got) return 0;
  Sh have = run("git --version");
  if (have.code != 0) throw Fail("mutate", "git is required", 0, 0);
  std::string repo = src + ".tpth_fork.git";
  if (!std::filesystem::exists(repo)) {
    Sh made = run("git init --bare --quiet " + quote(repo));
    if (made.code != 0) throw Fail("mutate", made.text.empty() ? "git init failed" : made.text, 0, 0);
  }
  std::string name = branch_of(old.shape.name);
  std::string first = git(repo, "commit-tree " + tree_of(repo, blob(repo, was)) + " -m " + quote("parent " + name));
  std::string msg = "mutate " + name + " in " + std::to_string(old.shape.inputs.size()) + " out " +
                    std::to_string(old.shape.outputs.size()) + " rets " + std::to_string(rets_of(old));
  if (!note.empty()) msg += " " + note;
  std::string second = git(repo, "commit-tree " + tree_of(repo, blob(repo, got)) + " -p " + first + " -m " + quote(msg));
  git(repo, "update-ref refs/heads/fn/" + name + " " + second);
  return 1;
}

bool atoms_match(const FnShape& a, const FnShape& b) {
  if (a.inputs.size() != b.inputs.size() || a.outputs.size() != b.outputs.size()) return false;
  for (size_t i = 0; i < a.inputs.size(); ++i) {
    if (!a.inputs[i].atom || !b.inputs[i].atom || a.inputs[i].atom->name != b.inputs[i].atom->name) return false;
  }
  for (size_t i = 0; i < a.outputs.size(); ++i) {
    if (!a.outputs[i].atom || !b.outputs[i].atom || a.outputs[i].atom->name != b.outputs[i].atom->name) return false;
  }
  return true;
}

void take_body(BcFunc& dst, const BcFunc& src) {
  std::string name = dst.shape.name;
  std::vector<VarShape> inputs = dst.shape.inputs;
  std::vector<VarShape> outputs = dst.shape.outputs;
  std::vector<Mutator> mutators = dst.shape.mutators;
  uint16_t mark = dst.fn_mark;
  int parallel = dst.parallel;
  bool require = dst.require;
  dst = src;
  dst.shape.name = std::move(name);
  dst.shape.inputs = std::move(inputs);
  dst.shape.outputs = std::move(outputs);
  dst.shape.mutators = std::move(mutators);
  dst.fn_mark = mark;
  dst.parallel = parallel;
  dst.require = require;
}

struct Sample {
  bool threw = false;
  int64_t value = 0;
  std::string why;
};

Sample sample_call(const Program& prog, uint32_t fn, const std::vector<uint64_t>& args) {
  Sample s;
  try {
    s.value = call_value(prog, fn, args);
  } catch (const Fail& err) {
    s.threw = true;
    s.why = err.what();
  }
  return s;
}

bool scalar_name(const Atom* atom) {
  return atom && (atom->name == "i32" || atom->name == "i64" || atom->name == "bool");
}

std::vector<uint64_t> witness_values(const Atom* atom) {
  if (!atom) return {};
  if (atom->name == "bool") return {0, 1};
  return {0, 1, static_cast<uint64_t>(static_cast<int64_t>(-1))};
}

std::string race_note(const Program& prog, uint32_t parent, uint32_t child, bool& apply) {
  const BcFunc& old = prog.fns[parent];
  const BcFunc& now = prog.fns[child];
  apply = false;
  if (old.shape.outputs.size() != 1 || !scalar_name(old.shape.outputs[0].atom)) {
    throw Fail("mutate", "rewrite is not checked", 0, 0);
  }
  for (const VarShape& in : old.shape.inputs) {
    if (!scalar_name(in.atom)) throw Fail("mutate", "rewrite is not checked", 0, 0);
  }
  std::vector<std::vector<uint64_t>> rows(1);
  for (const VarShape& in : old.shape.inputs) {
    std::vector<std::vector<uint64_t>> next;
    for (const auto& row : rows) {
      for (uint64_t v : witness_values(in.atom)) {
        auto got = row;
        got.push_back(v);
        next.push_back(std::move(got));
      }
    }
    rows.swap(next);
    if (rows.size() > 64) throw Fail("mutate", "rewrite is not checked", 0, 0);
  }
  bool agree = true;
  std::vector<uint64_t> timed;
  bool have_timed = false;
  for (const auto& args : rows) {
    Sample a = sample_call(prog, parent, args);
    Sample b = sample_call(prog, child, args);
    if (a.threw != b.threw || (a.threw && a.why != b.why) || (!a.threw && a.value != b.value)) agree = false;
    if (!have_timed && !a.threw && !b.threw) {
      timed = args;
      have_timed = true;
    }
  }
  std::string origin = "origin " + old.shape.name + " child " + now.shape.name;
  if (!agree) return origin + " disagree";
  if (!have_timed) return origin + " agree keep";
  auto us = [&](uint32_t fn) {
    timespec t0{};
    timespec t1{};
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (int i = 0; i < 64; ++i) call_value(prog, fn, timed);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    return (t1.tv_sec - t0.tv_sec) * 1000000L + (t1.tv_nsec - t0.tv_nsec) / 1000L;
  };
  (void)us(parent);
  (void)us(child);
  long parent_us = us(parent);
  long child_us = us(child);
  apply = parent_us > 0 && child_us * 100 < parent_us * 95;
  std::string which = apply ? "apply" : "keep";
  return origin + " agree parent_us " + std::to_string(parent_us) + " child_us " + std::to_string(child_us) + " " + which;
}

void apply_rewrites(Program& prog, const std::string& src) {
  struct Req {
    uint32_t at = 0;
    uint32_t ip = 0;
    uint32_t parent = 0;
    uint32_t child = 0;
  };
  std::vector<Req> reqs;
  for (uint32_t fi = 0; fi < prog.fns.size(); ++fi) {
    const BcFunc& fn = prog.fns[fi];
    for (uint32_t ip = 0; ip < fn.code.size(); ++ip) {
      const Insn& in = fn.code[ip];
      if (in.op != Op::Mutate) continue;
      reqs.push_back(Req{fi, ip, in.lhs, in.rhs});
    }
  }
  std::vector<char> replaced(prog.fns.size(), 0);
  std::vector<char> applied(reqs.size(), 0);
  for (size_t i = 0; i < reqs.size(); ++i) {
    const Req& req = reqs[i];
    if (req.parent >= prog.fns.size() || req.child >= prog.fns.size()) throw Fail("mutate", "no such function", 0, 0);
    BcFunc& parent = prog.fns[req.parent];
    const BcFunc& child = prog.fns[req.child];
    if (!atoms_match(parent.shape, child.shape) || rets_of(parent) != rets_of(child)) {
      throw Fail("mutate", "rewrite changes the signature of " + parent.shape.name, 0, 0);
    }
    if (body_of(parent) == body_of(child)) throw Fail("mutate", "not a rewrite of " + parent.shape.name, 0, 0);
    bool use_child = false;
    std::string note = race_note(prog, req.parent, req.child, use_child);
    if (fork_live(prog, req.parent, req.child, src, note) != 1) throw Fail("mutate", "fork was not stored", 0, 0);
    if (note.find(" disagree") != std::string::npos) throw Fail("mutate", "rewrite disagrees", 0, 0);
    if (!use_child) continue;
    take_body(prog.fns[req.parent], prog.fns[req.child]);
    replaced[req.parent] = 1;
    applied[i] = 1;
  }
  for (size_t i = 0; i < reqs.size(); ++i) {
    const Req& req = reqs[i];
    if (replaced[req.at]) continue;
    Insn& in = prog.fns[req.at].code[req.ip];
    if (in.op != Op::Mutate) continue;
    in.op = Op::Imm;
    in.imm = applied[i] ? 1 : 0;
    in.lhs = 0;
    in.rhs = 0;
    in.args.clear();
  }
}

}  // namespace tp
