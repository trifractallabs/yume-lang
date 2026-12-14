#pragma once

#include "tp/token.hpp"
#include "tp/types.hpp"

#include <memory>
#include <string>
#include <vector>

namespace tp {

enum class ExprKind : uint8_t {
  Imm, Name, Bin, Not, Neg, Call, Addr, Load, Index, Field, Bump, Cast, State
};

enum class StmtKind : uint8_t {
  Decl, Assign, Return, If, Loop, Leave, Store, CallStmt, Do, Lock, Unlock, Hold, Fork, Finish, Time, Continue, Pause, Init, Defer, OnFail, FailDefer
};

struct Expr {
  ExprKind kind = ExprKind::Imm;
  const Atom* atom = nullptr;
  std::string name;
  std::string op;
  uint64_t bits = 0;
  bool is_float = false;
  /* Bump: 1 means prefix. Field: 1 means the object is an address (HERE).
     Call: 1 means `start`. Call: 2 means `run` (fork, then start). */
  int aux = 0;
  std::unique_ptr<Expr> lhs;
  std::unique_ptr<Expr> rhs;
  std::vector<std::unique_ptr<Expr>> args;
  int line = 1;
  int col = 1;
};

struct Stmt {
  StmtKind kind = StmtKind::Return;
  VarShape var;
  std::unique_ptr<Expr> expr;
  std::unique_ptr<Expr> other;
  std::vector<Stmt> yes;
  std::vector<Stmt> no;
  std::vector<std::unique_ptr<Expr>> list;
  std::string label;
  /* @vectorize on this statement. A do the compiler cannot widen stays scalar. */
  bool vectorize = false;
  int line = 1;
  int col = 1;
};

struct Function {
  FnShape shape;
  std::vector<Stmt> body;
  std::unique_ptr<Expr> require;
  int divzero = 0;
  int parallel = 0;
  /* Empty, or one of mul_pow2, ident, all. Stage 1.3. Not a pass by itself. */
  std::string jit_hint;
  bool method = false;
  const Atom* here = nullptr;
  /* out[here]. The body is a template. lower skips it. */
  bool abstract_fn = false;
  bool chain = false;
  std::string chain_param;
  int chain_at = -1;
  const Atom* chain_in = nullptr;
  const Atom* chain_out = nullptr;
  /* 0 off, 1 @comptime, 2 @compeval. */
  int comptime = 0;
  bool gpu = false;
  /* @vectorize. A do that is not a straight map warns and stays scalar. */
  bool vectorize = false;
};

struct Unit {
  std::vector<Function> fns;
  const Atom* atom_i32 = nullptr;
  const Atom* atom_i64 = nullptr;
  const Atom* atom_bool = nullptr;
  const Atom* atom_f64 = nullptr;
  const Atom* atom_i32x8 = nullptr;
  const Atom* atom_f64x4 = nullptr;
};

/* Bind names to the type map. The tree still has every width. */
Unit bind_unit(const std::vector<Token>& toks, TypeMap& types);

std::string dump_tokens(const std::vector<Token>& toks);
std::string dump_unit(const Unit& unit);

}  // namespace tp
