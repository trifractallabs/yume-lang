#pragma once

#include "tp/bytecode.hpp"

#include <string>

namespace tp {

/* A mutation is a fork, not a coordinate. The parent commit is the body
   before eval. The child is the body after. Git is required. The repo is
   not the source checkout. */
void write_forks(const Program& before, const Program& after, const std::string& src);

/* Called by the running program. 1 if the child was committed on the parent.
   0 if the boundary differs or the bodies are the same. Git is required. */
int fork_live(const Program& prog, uint32_t parent, uint32_t child, const std::string& src, const std::string& note = "");

/* Compile-time rewrite. Each mutate in the program replaces the parent's
   interior with the child's, keeping the parent's name and signature.
   The git fork is the history. Later stages, including flow, see the child. */
void apply_rewrites(Program& prog, const std::string& src);

}  // namespace tp
