#pragma once

#include "tp/bytecode.hpp"

#include <string>

namespace tp {

/* The bytecode text of one function. This is the body the interpreter runs.
   It is not source, and it is not a program counter. */
std::string body_text(const BcFunc& fn);

/* A mutation is a fork, not a coordinate. The parent commit is the body
   before eval. The child is the body after. Git is required. The repo is
   not the source checkout. */
void write_forks(const Program& before, const Program& after, const std::string& src);

/* Called by the running program. 1 if the child was committed on the parent.
   0 if the signature differs or the bodies are the same. Git is required.
   keep_rets rejects a different return count. replace passes false: an
   early return is still the same signature, and it still has to be recorded. */
int fork_live(const Program& prog, uint32_t parent, uint32_t child, const std::string& src, const std::string& note = "",
              bool keep_rets = true);

/* Compile-time rewrite. Each mutate in the program replaces the parent's
   interior with the child's, keeping the parent's name and signature.
   The git fork is the history. Later stages, including flow, see the child. */
void apply_rewrites(Program& prog, const std::string& src);

/* Keep the parent's name, signature, and marks. Copy the child's body. */
void take_body(BcFunc& dst, const BcFunc& src);

/* The body that was installed, so a later rollback can put it back.
   prior is the undo stack. ahead keeps a body that was stepped back from,
   until the next install starts a new timeline. The text in the git fork
   is the diff the summary reads. It is not a second bytecode. */
void remember_body(const std::string& name, const BcFunc& old);
bool recall_body(const std::string& name, BcFunc& out);
/* Pop one prior body. current is kept on the ahead stack until this step
   is undone or a new install clears it. */
bool rollback_body(const std::string& name, const BcFunc& current, BcFunc& out);
void rollback_body_undo(const std::string& name, BcFunc popped);
void install_body(BcFunc& dst, const BcFunc& src);

/* Move fn/<name> back one commit and rewrite that function's summary.
   0 if there is no parent commit. Does not restore a running body.
   Restores that function's relation rows from the parent snapshot.
   Rows owned by any other function stay. The commit that was left stays
   reachable from refs/heads/oplog. */
int rollback_record(const std::string& src, const std::string& name);
/* Every function branch, one commit each. Returns how many moved. */
int rollback_all(const std::string& src);

/* Diff two function branches into the summary. 1 if both exist and differ.
   0 if they match or either branch is absent. Does not change bytecode. */
int compare_live(const std::string& src, const std::string& a, const std::string& b);
/* 3-way merge of one function's relation rows. Base is the parent snapshot,
   theirs is the branch tip, ours is the live table. 1 applies. 0 is a
   conflict and changes nothing. A row only one side has comes along.
   Sealed and opaque rows are not merged field by field. */
int merge_live(const std::string& src, const std::string& name);
/* True after this process has installed a body for name. A segment-only
   rollback is allowed only when this is false. */
bool body_tracked(const std::string& name);
/* Write the stored index from the bytecode and the stored summary from
   the records already in memory. Returns 1. */
int flush_annot(const Program& prog, const std::string& src);

}  // namespace tp
