#include "tp/mutate.hpp"

#include "tp/arch.hpp"
#include "tp/diag.hpp"
#include "tp/flow.hpp"

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/wait.h>
#include <unordered_map>
#include <vector>

extern "C" {
char* tp_rel_export(const char* seg);
int tp_rel_import(const char* text);
int tp_rel_merge(const char* seg, const char* base, const char* theirs);
const char* tp_rel_error(void);
}

namespace tp {

std::string body_text(const BcFunc& fn) {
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

std::string tree_of(const std::string& repo, const std::string& body_hash, const std::string& seg_hash) {
  std::string path = repo + ".tree";
  {
    std::ofstream out(path);
    if (!out) throw Fail("mutate", "cannot write " + path, 0, 0);
    out << "100644 blob " << body_hash << "\tbody\n";
    out << "100644 blob " << seg_hash << "\tseg\n";
  }
  std::string id = git(repo, "mktree < " + quote(path));
  std::filesystem::remove(path);
  return id;
}

std::string seg_text(const std::string& name) {
  char* raw = tp_rel_export(name.c_str());
  if (!raw) throw Fail("mutate", tp_rel_error() && tp_rel_error()[0] ? tp_rel_error() : "rel snapshot", 0, 0);
  std::string text(raw);
  std::free(raw);
  return text;
}

std::string seg_at(const std::string& repo, const std::string& commit) {
  Sh out = run("git --git-dir=" + quote(repo) + " show " + commit + ":seg");
  if (out.code != 0) return "";
  if (!out.text.empty() && out.text.back() != '\n') out.text.push_back('\n');
  return out.text;
}

std::string diff_path(const std::string& src) {
  const std::string ext = ".tpth_s";
  if (src.size() >= ext.size() && src.compare(src.size() - ext.size(), ext.size(), ext) == 0) {
    return src.substr(0, src.size() - ext.size()) + ".tpth_d";
  }
  return src + ".tpth_d";
}

std::string why_line(const std::string& note) {
  if (note.empty()) return "why: mutate";
  if (note.compare(0, 4, "why:") == 0) return note;
  return "why: " + note;
}

std::unordered_map<std::string, std::string> g_section;

std::string short_name(const std::string& ref) {
  auto slash = ref.rfind('/');
  return slash == std::string::npos ? ref : ref.substr(slash + 1);
}

std::string section_of(const std::string& repo, const std::string& ref) {
  std::string list = git(repo, "rev-list --reverse " + ref);
  std::vector<std::string> ids;
  std::istringstream ls(list);
  std::string id;
  while (std::getline(ls, id)) {
    if (!id.empty()) ids.push_back(id);
  }
  std::string name = short_name(ref);
  std::ostringstream out;
  for (size_t i = 1; i < ids.size(); ++i) {
    std::string meta = git(repo, "log -1 --format='%H%n%P%n%b' " + ids[i]);
    std::istringstream ms(meta);
    std::string hash;
    std::string parents;
    std::getline(ms, hash);
    std::getline(ms, parents);
    std::string why = "why: none";
    std::string row;
    while (std::getline(ms, row)) {
      if (row.compare(0, 4, "why:") == 0) why = row;
    }
    std::string patch = git(repo, "diff --no-color --unified=0 " + ids[i - 1] + " " + ids[i]);
    out << "<<<diff>>>\n";
    out << "fn " << name << "\n";
    out << "commit " << hash << "\n";
    out << "parent " << parents << "\n";
    out << why << "\n";
    out << "<<<patch>>>\n";
    out << patch << "\n";
    out << "<<<end>>>\n";
  }
  return out.str();
}

void publish_sections(const std::string& src, bool force_disk) {
  std::vector<std::string> keys;
  keys.reserve(g_section.size());
  for (const auto& kv : g_section) keys.push_back(kv.first);
  std::sort(keys.begin(), keys.end());
  std::ostringstream out;
  for (const std::string& key : keys) out << g_section[key];
  publish_text(diff_path(src), out.str(), force_disk);
}

void refresh_diff(const std::string& src, const std::string& only = "") {
  std::string repo = src + ".tpth_fork.git";
  if (!std::filesystem::exists(repo)) return;
  if (!only.empty()) {
    std::string ref = "refs/heads/fn/" + only;
    Sh tip = run("git --git-dir=" + quote(repo) + " rev-parse --verify " + ref);
    std::string text = tip.code == 0 ? section_of(repo, ref) : "";
    if (text.empty()) g_section.erase(only);
    else g_section[only] = std::move(text);
  } else {
    std::unordered_map<std::string, std::string> cmp;
    for (const auto& kv : g_section) {
      if (kv.first.compare(0, 8, "compare ") == 0 || kv.first.compare(0, 6, "merge ") == 0) cmp.insert(kv);
    }
    g_section.clear();
    Sh refs = run("git --git-dir=" + quote(repo) + " for-each-ref --format='%(refname:short)' refs/heads/fn");
    if (refs.code != 0) throw Fail("mutate", refs.text.empty() ? "git failed" : refs.text, 0, 0);
    std::istringstream lines(refs.text);
    std::string ref;
    while (std::getline(lines, ref)) {
      if (ref.empty()) continue;
      std::string text = section_of(repo, ref);
      if (!text.empty()) g_section[short_name(ref)] = std::move(text);
    }
    for (const auto& kv : cmp) g_section[kv.first] = kv.second;
  }
  publish_sections(src, false);
}

void arm_repo(const std::string& repo) { git(repo, "config core.logAllRefUpdates always"); }

void keep_tips(const std::string& repo, const std::vector<std::string>& tips, const std::string& why) {
  std::vector<std::string> parents;
  Sh prev = run("git --git-dir=" + quote(repo) + " rev-parse --verify refs/heads/oplog");
  if (prev.code == 0 && !prev.text.empty()) parents.push_back(prev.text);
  for (const std::string& tip : tips) {
    if (tip.empty()) continue;
    bool seen = false;
    for (const std::string& have : parents) {
      if (have == tip) seen = true;
    }
    if (!seen) parents.push_back(tip);
  }
  if (parents.empty()) return;
  std::string cmd = "commit-tree " + tree_of(repo, blob(repo, why_line(why) + "\n"), blob(repo, "seg oplog\n"));
  for (const std::string& parent : parents) cmd += " -p " + parent;
  cmd += " -m " + quote(why_line(why));
  std::string id = git(repo, cmd);
  git(repo, "update-ref refs/heads/oplog " + id);
}

}  // namespace

struct Hist {
  std::vector<BcFunc> prior;
  std::vector<BcFunc> ahead;
};

std::unordered_map<std::string, Hist> g_hist;

void take_body(BcFunc& dst, const BcFunc& src);

void remember_body(const std::string& name, const BcFunc& old) {
  Hist& hist = g_hist[name];
  hist.ahead.clear();
  hist.prior.push_back(old);
}

bool recall_body(const std::string& name, BcFunc& out) {
  auto it = g_hist.find(name);
  if (it == g_hist.end() || it->second.prior.empty()) return false;
  out = std::move(it->second.prior.back());
  it->second.prior.pop_back();
  return true;
}

bool rollback_body(const std::string& name, const BcFunc& current, BcFunc& out) {
  auto it = g_hist.find(name);
  if (it == g_hist.end() || it->second.prior.empty()) return false;
  it->second.ahead.push_back(current);
  out = std::move(it->second.prior.back());
  it->second.prior.pop_back();
  return true;
}

void rollback_body_undo(const std::string& name, BcFunc popped) {
  Hist& hist = g_hist[name];
  if (!hist.ahead.empty()) hist.ahead.pop_back();
  hist.prior.push_back(std::move(popped));
}

void install_body(BcFunc& dst, const BcFunc& src) {
  remember_body(dst.shape.name, dst);
  take_body(dst, src);
}

void write_forks(const Program& before, const Program& after, const std::string& src) {
  Sh have = run("git --version");
  if (have.code != 0) throw Fail("mutate", "git is required", 0, 0);
  std::string repo = src + ".tpth_fork.git";
  std::filesystem::remove_all(repo);
  Sh made = run("git init --bare --quiet " + quote(repo));
  if (made.code != 0) throw Fail("mutate", made.text.empty() ? "git init failed" : made.text, 0, 0);
  arm_repo(repo);
  for (const BcFunc& old : before.fns) {
    const BcFunc* now = nullptr;
    for (const BcFunc& fn : after.fns) {
      if (fn.shape.name == old.shape.name) now = &fn;
    }
    if (!now) continue;
    std::string was = body_text(old);
    std::string got = body_text(*now);
    if (was == got || !same_boundary(old, *now)) continue;
    std::string name = branch_of(old.shape.name);
    std::string snap = seg_text(old.shape.name);
    std::string parent = git(repo, "commit-tree " + tree_of(repo, blob(repo, was), blob(repo, snap)) + " -m " + quote("parent " + name));
    std::string msg = "mutate " + name + " in " + std::to_string(old.shape.inputs.size()) + " out " +
                      std::to_string(old.shape.outputs.size()) + " rets " + std::to_string(rets_of(old));
    std::string child = git(repo, "commit-tree " + tree_of(repo, blob(repo, got), blob(repo, snap)) + " -p " + parent + " -m " + quote(msg) +
                                       " -m " + quote("why: eval"));
    git(repo, "update-ref refs/heads/fn/" + name + " " + child);
    keep_tips(repo, {child}, "eval");
  }
  refresh_diff(src);
}

int fork_live(const Program& prog, uint32_t parent, uint32_t child, const std::string& src, const std::string& note, bool keep_rets) {
  if (src.empty()) throw Fail("mutate", "no source path", 0, 0);
  if (parent >= prog.fns.size() || child >= prog.fns.size()) throw Fail("mutate", "no such function", 0, 0);
  const BcFunc& old = prog.fns[parent];
  const BcFunc& now = prog.fns[child];
  if (old.shape.inputs.size() != now.shape.inputs.size() || old.shape.outputs.size() != now.shape.outputs.size()) return 0;
  if (keep_rets && rets_of(old) != rets_of(now)) return 0;
  std::string was = body_text(old);
  std::string got = body_text(now);
  if (was == got) return 0;
  Sh have = run("git --version");
  if (have.code != 0) throw Fail("mutate", "git is required", 0, 0);
  std::string repo = src + ".tpth_fork.git";
  if (!std::filesystem::exists(repo)) {
    Sh made = run("git init --bare --quiet " + quote(repo));
    if (made.code != 0) throw Fail("mutate", made.text.empty() ? "git init failed" : made.text, 0, 0);
  }
  arm_repo(repo);
  std::string name = branch_of(old.shape.name);
  std::string snap = seg_text(old.shape.name);
  std::string ref = "refs/heads/fn/" + name;
  Sh tip = run("git --git-dir=" + quote(repo) + " rev-parse --verify " + ref);
  std::string base;
  if (tip.code == 0 && !tip.text.empty()) {
    base = tip.text;
  } else {
    base = git(repo, "commit-tree " + tree_of(repo, blob(repo, was), blob(repo, snap)) + " -m " + quote("parent " + name));
  }
  std::string msg = "mutate " + name + " in " + std::to_string(old.shape.inputs.size()) + " out " +
                    std::to_string(old.shape.outputs.size()) + " rets " + std::to_string(rets_of(old));
  if (!note.empty()) msg += " " + note;
  std::string second = git(repo, "commit-tree " + tree_of(repo, blob(repo, got), blob(repo, snap)) + " -p " + base + " -m " + quote(msg) +
                                      " -m " + quote(why_line(note)));
  keep_tips(repo, {second}, note.empty() ? "mutate" : note);
  git(repo, "update-ref " + ref + " " + second);
  refresh_diff(src, name);
  return 1;
}

int rollback_record(const std::string& src, const std::string& name) {
  if (src.empty()) return 0;
  std::string repo = src + ".tpth_fork.git";
  if (!std::filesystem::exists(repo)) return 0;
  std::string ref = "refs/heads/fn/" + branch_of(name);
  Sh tip = run("git --git-dir=" + quote(repo) + " rev-parse --verify " + ref);
  if (tip.code != 0 || tip.text.empty()) return 0;
  Sh parent = run("git --git-dir=" + quote(repo) + " rev-parse --verify " + tip.text + "^");
  if (parent.code != 0 || parent.text.empty()) return 0;
  arm_repo(repo);
  keep_tips(repo, {tip.text}, "rollback");
  git(repo, "update-ref " + ref + " " + parent.text);
  std::string snap = seg_at(repo, parent.text);
  if (!snap.empty() && !tp_rel_import(snap.c_str())) {
    git(repo, "update-ref " + ref + " " + tip.text);
    throw Fail("mutate", tp_rel_error() && tp_rel_error()[0] ? tp_rel_error() : "rel snapshot", 0, 0);
  }
  refresh_diff(src, branch_of(name));
  return 1;
}

int rollback_all(const std::string& src) {
  if (src.empty()) return 0;
  std::string repo = src + ".tpth_fork.git";
  if (!std::filesystem::exists(repo)) return 0;
  arm_repo(repo);
  Sh refs = run("git --git-dir=" + quote(repo) + " for-each-ref --format='%(refname)' refs/heads/fn");
  if (refs.code != 0) return 0;
  struct Move {
    std::string ref;
    std::string tip;
    std::string parent;
  };
  std::vector<Move> moves;
  std::istringstream lines(refs.text);
  std::string ref;
  while (std::getline(lines, ref)) {
    if (ref.empty()) continue;
    Sh tip = run("git --git-dir=" + quote(repo) + " rev-parse --verify " + ref);
    if (tip.code != 0 || tip.text.empty()) continue;
    Sh parent = run("git --git-dir=" + quote(repo) + " rev-parse --verify " + tip.text + "^");
    if (parent.code != 0 || parent.text.empty()) continue;
    moves.push_back(Move{ref, tip.text, parent.text});
  }
  if (moves.empty()) return 0;
  std::vector<std::string> abandoned;
  for (const Move& move : moves) abandoned.push_back(move.tip);
  keep_tips(repo, abandoned, "rollback");
  for (const Move& move : moves) git(repo, "update-ref " + move.ref + " " + move.parent);
  refresh_diff(src);
  return static_cast<int>(moves.size());
}

int compare_live(const std::string& src, const std::string& a, const std::string& b) {
  if (src.empty()) return 0;
  std::string repo = src + ".tpth_fork.git";
  if (!std::filesystem::exists(repo)) return 0;
  std::string left = branch_of(a);
  std::string right = branch_of(b);
  Sh ta = run("git --git-dir=" + quote(repo) + " rev-parse --verify refs/heads/fn/" + left);
  Sh tb = run("git --git-dir=" + quote(repo) + " rev-parse --verify refs/heads/fn/" + right);
  if (ta.code != 0 || tb.code != 0 || ta.text.empty() || tb.text.empty()) return 0;
  std::string patch = git(repo, "diff --no-color --unified=0 refs/heads/fn/" + left + " refs/heads/fn/" + right);
  std::ostringstream sec;
  sec << "<<<diff>>>\n";
  sec << "fn " << left << " " << right << "\n";
  sec << "commit " << ta.text << "\n";
  sec << "parent " << tb.text << "\n";
  sec << "why: compare\n";
  sec << "<<<patch>>>\n";
  sec << patch << "\n";
  sec << "<<<end>>>\n";
  g_section["compare " + left + " " + right] = sec.str();
  publish_sections(src, false);
  return patch.empty() ? 0 : 1;
}

int flush_annot(const Program& prog, const std::string& src) {
  if (src.empty()) return 0;
  write_flow_stored(prog, src);
  publish_sections(src, true);
  return 1;
}

bool body_tracked(const std::string& name) { return g_hist.find(name) != g_hist.end(); }

int merge_live(const std::string& src, const std::string& name) {
  if (src.empty()) return 0;
  std::string repo = src + ".tpth_fork.git";
  if (!std::filesystem::exists(repo)) return 0;
  std::string branch = branch_of(name);
  Sh tip = run("git --git-dir=" + quote(repo) + " rev-parse --verify refs/heads/fn/" + branch);
  if (tip.code != 0 || tip.text.empty()) return 0;
  Sh parent = run("git --git-dir=" + quote(repo) + " rev-parse --verify " + tip.text + "^");
  std::string base = parent.code == 0 ? seg_at(repo, parent.text) : "";
  if (base.empty()) base = "seg " + name + "\n";
  std::string theirs = seg_at(repo, tip.text);
  if (theirs.empty()) return 0;
  int got = tp_rel_merge(name.c_str(), base.c_str(), theirs.c_str());
  if (got < 0) throw Fail("mutate", tp_rel_error() && tp_rel_error()[0] ? tp_rel_error() : "rel snapshot", 0, 0);
  std::ostringstream sec;
  sec << "<<<diff>>>\n";
  sec << "fn " << branch << "\n";
  sec << "commit " << tip.text << "\n";
  sec << "parent " << (parent.code == 0 ? parent.text : "-") << "\n";
  sec << "why: merge\n";
  sec << "result " << got << "\n";
  sec << "<<<end>>>\n";
  g_section["merge " + branch] = sec.str();
  publish_sections(src, false);
  return got;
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

Sample sample_call(Program& prog, uint32_t fn, const std::vector<uint64_t>& args) {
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

std::string race_note(Program& prog, uint32_t parent, uint32_t child, bool& apply) {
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
    if (body_text(parent) == body_text(child)) throw Fail("mutate", "not a rewrite of " + parent.shape.name, 0, 0);
    bool use_child = false;
    std::string note = race_note(prog, req.parent, req.child, use_child);
    if (fork_live(prog, req.parent, req.child, src, note) != 1) throw Fail("mutate", "fork was not stored", 0, 0);
    if (note.find(" disagree") != std::string::npos) throw Fail("mutate", "rewrite disagrees", 0, 0);
    if (!use_child) continue;
    install_body(prog.fns[req.parent], prog.fns[req.child]);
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
