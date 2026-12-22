/* Process-wide relation table. The interpreter and the amd64 listing
   call these symbols. A handle is an index. 0 is absent. A copy of a
   rel names the same row. This is not a cell pointer and not a capability. */
#include <stdint.h>
#include <string.h>

enum { TP_REL_NODES = 4096, TP_REL_ROWS = 8192, TP_REL_NAME = 96 };

static char g_err[64];
static int g_fail;

static void tp_rel_ok(void) {
  g_fail = 0;
  g_err[0] = 0;
}

static void tp_rel_bad(const char* msg) {
  g_fail = 1;
  strncpy(g_err, msg, sizeof g_err - 1);
  g_err[sizeof g_err - 1] = 0;
}

int tp_rel_failed(void) { return g_fail; }

const char* tp_rel_error(void) { return g_err; }

typedef struct {
  char name[TP_REL_NAME];
  int live;
} TpNode;

typedef struct {
  uint32_t origin;
  uint32_t dest;
  int32_t dir;
  int32_t kind;
  double strength;
  double pattern;
  int live;
} TpRel;

static TpNode g_nodes[TP_REL_NODES];
static uint32_t g_nnodes;
static TpRel g_rels[TP_REL_ROWS];
static uint32_t g_nrels;

static int dir_ok(int32_t dir) { return dir == 1 || dir == 2 || dir == 3; }

static int kind_ok(int32_t kind) { return kind >= 0 && kind <= 3; }

static int node_ok(uint32_t id) { return id > 0 && id <= g_nnodes && g_nodes[id].live; }

static TpRel* row(uint64_t h) {
  if (h == 0 || h > g_nrels || h >= TP_REL_ROWS || !g_rels[h].live) return 0;
  return &g_rels[h];
}

/* 1 write, 0 held (gated, not a failure), -1 forbidden. */
static int writable(TpRel* r) {
  if (r->kind == 1) return 0;
  if (r->kind == 2) {
    tp_rel_bad("sealed rel");
    return -1;
  }
  if (r->kind == 3) {
    tp_rel_bad("opaque rel");
    return -1;
  }
  return 1;
}

uint64_t tp_rel_ref(const char* name) {
  uint32_t i;
  size_t n;
  tp_rel_ok();
  if (!name || !name[0]) {
    tp_rel_bad("ref wants a name");
    return 0;
  }
  n = strlen(name);
  if (n >= TP_REL_NAME) {
    tp_rel_bad("ref wants a name");
    return 0;
  }
  for (i = 1; i <= g_nnodes; ++i) {
    if (g_nodes[i].live && strcmp(g_nodes[i].name, name) == 0) return i;
  }
  if (g_nnodes + 1 >= TP_REL_NODES) {
    tp_rel_bad("rel table is full");
    return 0;
  }
  i = ++g_nnodes;
  memset(&g_nodes[i], 0, sizeof g_nodes[i]);
  memcpy(g_nodes[i].name, name, n + 1);
  g_nodes[i].live = 1;
  return i;
}

uint64_t tp_rel_link(uint32_t origin, uint32_t dest, int32_t dir) {
  TpRel* r;
  uint32_t id;
  tp_rel_ok();
  if (!node_ok(origin) || !node_ok(dest)) {
    tp_rel_bad("absent rel");
    return 0;
  }
  if (!dir_ok(dir)) {
    tp_rel_bad("ref direction");
    return 0;
  }
  if (g_nrels + 1 >= TP_REL_ROWS) {
    tp_rel_bad("rel table is full");
    return 0;
  }
  id = ++g_nrels;
  r = &g_rels[id];
  memset(r, 0, sizeof *r);
  r->origin = origin;
  r->dest = dest;
  r->dir = dir;
  r->kind = 0;
  r->strength = 1.0;
  r->pattern = 0.0;
  r->live = 1;
  return id;
}

static int64_t field_i(uint64_t h, int which) {
  TpRel* r;
  tp_rel_ok();
  r = row(h);
  if (!r) {
    tp_rel_bad("absent rel");
    return -1;
  }
  if (which == 0) return r->origin;
  if (which == 1) return r->dest;
  if (which == 2) return r->dir;
  return r->kind;
}

int64_t tp_rel_origin(uint64_t h) { return field_i(h, 0); }
int64_t tp_rel_dest(uint64_t h) { return field_i(h, 1); }
int64_t tp_rel_dir(uint64_t h) { return field_i(h, 2); }
int64_t tp_rel_kind(uint64_t h) { return field_i(h, 3); }

static double field_f(uint64_t h, int which) {
  TpRel* r;
  tp_rel_ok();
  r = row(h);
  if (!r) {
    tp_rel_bad("absent rel");
    return 0.0;
  }
  return which == 0 ? r->strength : r->pattern;
}

double tp_rel_strength(uint64_t h) { return field_f(h, 0); }
double tp_rel_pattern(uint64_t h) { return field_f(h, 1); }

int64_t tp_rel_walk(uint64_t h, uint32_t from) {
  TpRel* r;
  tp_rel_ok();
  r = row(h);
  if (!r) {
    tp_rel_bad("absent rel");
    return -1;
  }
  if (from != r->origin && from != r->dest) {
    tp_rel_bad("walk is not on this rel");
    return -1;
  }
  if (r->dir == 1 && from == r->origin) return r->dest;
  if (r->dir == 3 && from == r->dest) return r->origin;
  if (r->dir == 2 && from == r->origin) return r->dest;
  if (r->dir == 2 && from == r->dest) return r->origin;
  return 0;
}

int tp_rel_edit(uint64_t h, uint32_t origin, uint32_t dest, int32_t dir) {
  TpRel* r;
  int w;
  tp_rel_ok();
  r = row(h);
  if (!r) {
    tp_rel_bad("absent rel");
    return -1;
  }
  w = writable(r);
  if (w <= 0) return w;
  if (!node_ok(origin) || !node_ok(dest)) {
    tp_rel_bad("absent rel");
    return -1;
  }
  if (!dir_ok(dir)) {
    tp_rel_bad("ref direction");
    return -1;
  }
  r->origin = origin;
  r->dest = dest;
  r->dir = dir;
  return 1;
}

static int set_f(uint64_t h, double v, int which) {
  TpRel* r;
  int w;
  tp_rel_ok();
  r = row(h);
  if (!r) {
    tp_rel_bad("absent rel");
    return -1;
  }
  w = writable(r);
  if (w <= 0) return w;
  if (which == 0) r->strength = v;
  else r->pattern = v;
  return 1;
}

int tp_rel_setstrength(uint64_t h, double v) { return set_f(h, v, 0); }
int tp_rel_setpattern(uint64_t h, double v) { return set_f(h, v, 1); }

int tp_rel_setkind(uint64_t h, int32_t kind) {
  TpRel* r;
  int w;
  tp_rel_ok();
  r = row(h);
  if (!r) {
    tp_rel_bad("absent rel");
    return -1;
  }
  if (!kind_ok(kind)) {
    tp_rel_bad("rel kind");
    return -1;
  }
  w = writable(r);
  if (w <= 0) return w;
  r->kind = kind;
  return 1;
}

int tp_rel_seal(uint64_t h) {
  TpRel* r;
  tp_rel_ok();
  r = row(h);
  if (!r) {
    tp_rel_bad("absent rel");
    return -1;
  }
  if (r->kind == 2) return 1;
  if (r->kind == 1) return 0;
  if (r->kind == 3) {
    tp_rel_bad("opaque rel");
    return -1;
  }
  r->kind = 2;
  return 1;
}

int tp_rel_admit(uint64_t h) {
  TpRel* r;
  tp_rel_ok();
  r = row(h);
  if (!r) {
    tp_rel_bad("absent rel");
    return -1;
  }
  if (r->kind != 1) {
    tp_rel_bad("admit wants a gated rel");
    return -1;
  }
  r->kind = 0;
  return 1;
}
