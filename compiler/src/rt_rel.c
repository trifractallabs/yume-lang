/* Process-wide relation table. The interpreter and the amd64 listing
   call these symbols. A handle is a stable index. 0 is absent. A copy
   of a rel names the same row. The index is never refilled.

   The segment is the function that created the row. Only that function
   may write it. Nodes stay interned by name for the whole process.
   This is not a cell pointer and not a capability. */
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { TP_REL_NODES = 4096, TP_REL_ROWS = 8192, TP_REL_NAME = 96 };

static char g_err[160];
static int g_fail;
static _Thread_local char g_seg[TP_REL_NAME];

static void tp_rel_ok(void) {
  g_fail = 0;
  g_err[0] = 0;
}

static void tp_rel_bad(const char* msg) {
  g_fail = 1;
  snprintf(g_err, sizeof g_err, "%s", msg);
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
  char owner[TP_REL_NAME];
} TpRel;

typedef struct {
  uint32_t origin;
  uint32_t dest;
  int32_t dir;
  int32_t kind;
  uint64_t strength;
  uint64_t pattern;
  int live;
  int present;
} Snap;

static TpNode g_nodes[TP_REL_NODES];
static uint32_t g_nnodes;
static TpRel g_rels[TP_REL_ROWS];
static uint32_t g_nrels;

static int dir_ok(int32_t dir) { return dir == 1 || dir == 2 || dir == 3; }

static int kind_ok(int32_t kind) { return kind >= 0 && kind <= 3; }

static int node_ok(uint32_t id) { return id > 0 && id <= g_nnodes && g_nodes[id].live; }

static int seg_ok(const char* name) {
  size_t n;
  size_t i;
  if (!name || !name[0]) return 0;
  n = strlen(name);
  if (n >= TP_REL_NAME) return 0;
  for (i = 0; i < n; ++i) {
    unsigned char c = (unsigned char)name[i];
    if (c <= 32 || c == 127) return 0;
  }
  return 1;
}

static TpRel* row(uint64_t h) {
  if (h == 0 || h > g_nrels || h >= TP_REL_ROWS || !g_rels[h].live) return 0;
  return &g_rels[h];
}

static int owner_ok(const TpRel* r) {
  if (!g_seg[0]) {
    tp_rel_bad("rel has no segment");
    return -1;
  }
  if (strcmp(r->owner, g_seg) != 0) {
    snprintf(g_err, sizeof g_err, "rel owned by %s", r->owner);
    g_fail = 1;
    return -1;
  }
  return 1;
}

/* 1 write, 0 held (gated, not a failure), -1 forbidden. */
static int writable(TpRel* r) {
  int own = owner_ok(r);
  if (own <= 0) return own;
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

void tp_rel_enter(const char* name) {
  size_t n;
  tp_rel_ok();
  if (!seg_ok(name)) {
    tp_rel_bad("rel segment");
    g_seg[0] = 0;
    return;
  }
  n = strlen(name);
  memcpy(g_seg, name, n + 1);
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
  size_t n;
  tp_rel_ok();
  if (!g_seg[0]) {
    tp_rel_bad("rel has no segment");
    return 0;
  }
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
  n = strlen(g_seg);
  memcpy(r->owner, g_seg, n + 1);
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
  int own;
  tp_rel_ok();
  r = row(h);
  if (!r) {
    tp_rel_bad("absent rel");
    return -1;
  }
  own = owner_ok(r);
  if (own <= 0) return own;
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
  int own;
  tp_rel_ok();
  r = row(h);
  if (!r) {
    tp_rel_bad("absent rel");
    return -1;
  }
  own = owner_ok(r);
  if (own <= 0) return own;
  if (r->kind != 1) {
    tp_rel_bad("admit wants a gated rel");
    return -1;
  }
  r->kind = 0;
  return 1;
}

static uint64_t bits_of(double v) {
  uint64_t bits = 0;
  memcpy(&bits, &v, 8);
  return bits;
}

static double bits_to_d(uint64_t bits) {
  double v = 0;
  memcpy(&v, &bits, 8);
  return v;
}

char* tp_rel_export(const char* seg) {
  size_t cap;
  char* buf;
  int n;
  uint32_t i;
  tp_rel_ok();
  if (!seg_ok(seg)) {
    tp_rel_bad("rel segment");
    return 0;
  }
  cap = 128 + (size_t)g_nrels * 96;
  buf = (char*)malloc(cap);
  if (!buf) {
    tp_rel_bad("rel table is full");
    return 0;
  }
  n = snprintf(buf, cap, "seg %s\n", seg);
  for (i = 1; i <= g_nrels && n > 0 && (size_t)n < cap; ++i) {
    if (strcmp(g_rels[i].owner, seg) != 0) continue;
    n += snprintf(buf + n, cap - (size_t)n,
                  "%" PRIu32 " %" PRIu32 " %" PRIu32 " %" PRId32 " %" PRId32 " %016" PRIx64 " %016" PRIx64 " %d\n",
                  i, g_rels[i].origin, g_rels[i].dest, g_rels[i].dir, g_rels[i].kind, bits_of(g_rels[i].strength),
                  bits_of(g_rels[i].pattern), g_rels[i].live);
  }
  if (n < 0 || (size_t)n >= cap) {
    free(buf);
    tp_rel_bad("rel table is full");
    return 0;
  }
  return buf;
}

static int parse_snap(const char* text, char* seg, Snap* rows) {
  const char* p;
  char name[TP_REL_NAME];
  int i;
  if (!text) return 0;
  if (sscanf(text, "seg %95s", name) != 1 || !seg_ok(name)) return 0;
  memcpy(seg, name, strlen(name) + 1);
  p = strchr(text, '\n');
  if (!p) return 1;
  ++p;
  for (i = 0; i < TP_REL_ROWS; ++i) rows[i].present = 0;
  while (*p) {
    unsigned id = 0, origin = 0, dest = 0;
    int dir = 0, kind = 0, live = 0;
    unsigned long long sb = 0, pb = 0;
    int got;
    if (*p == '\n') {
      ++p;
      continue;
    }
    got = sscanf(p, "%u %u %u %d %d %llx %llx %d", &id, &origin, &dest, &dir, &kind, &sb, &pb, &live);
    if (got != 8 || id == 0 || id >= TP_REL_ROWS) return 0;
    rows[id].origin = origin;
    rows[id].dest = dest;
    rows[id].dir = dir;
    rows[id].kind = kind;
    rows[id].strength = (uint64_t)sb;
    rows[id].pattern = (uint64_t)pb;
    rows[id].live = live ? 1 : 0;
    rows[id].present = rows[id].live;
    p = strchr(p, '\n');
    if (!p) break;
    ++p;
  }
  return 1;
}

static void apply_snap(uint32_t id, const Snap* s) {
  TpRel* r = &g_rels[id];
  r->origin = s->origin;
  r->dest = s->dest;
  r->dir = s->dir;
  r->kind = s->kind;
  r->strength = bits_to_d(s->strength);
  r->pattern = bits_to_d(s->pattern);
  r->live = s->live ? 1 : 0;
}

int tp_rel_import(const char* text) {
  char seg[TP_REL_NAME];
  Snap* rows;
  char seen[TP_REL_ROWS];
  uint32_t i;
  tp_rel_ok();
  rows = (Snap*)calloc(TP_REL_ROWS, sizeof(Snap));
  if (!rows) {
    tp_rel_bad("rel table is full");
    return 0;
  }
  memset(seen, 0, sizeof seen);
  if (!parse_snap(text, seg, rows)) {
    free(rows);
    tp_rel_bad("rel snapshot");
    return 0;
  }
  for (i = 1; i < TP_REL_ROWS; ++i) {
    if (!rows[i].present) continue;
    if (i > g_nrels || (g_rels[i].owner[0] && strcmp(g_rels[i].owner, seg) != 0)) {
      free(rows);
      tp_rel_bad("rel snapshot");
      return 0;
    }
  }
  for (i = 1; i < TP_REL_ROWS; ++i) {
    if (!rows[i].present || i > g_nrels) continue;
    seen[i] = 1;
    apply_snap(i, &rows[i]);
  }
  free(rows);
  for (i = 1; i <= g_nrels; ++i) {
    if (strcmp(g_rels[i].owner, seg) != 0) continue;
    if (!seen[i]) g_rels[i].live = 0;
  }
  return 1;
}

static int same_snap(const Snap* a, const Snap* b) {
  return a->present == b->present && a->origin == b->origin && a->dest == b->dest && a->dir == b->dir &&
         a->kind == b->kind && a->strength == b->strength && a->pattern == b->pattern && a->live == b->live;
}

static int locked_kind(int32_t kind) { return kind == 2 || kind == 3; }

static int locked_row(const Snap* s) { return s->present && locked_kind(s->kind); }

static int pick_u32(uint32_t b, uint32_t o, uint32_t t, uint32_t* out) {
  int od = o != b;
  int td = t != b;
  if (od && td && o != t) return 0;
  *out = td ? t : o;
  return 1;
}

static int pick_i32(int32_t b, int32_t o, int32_t t, int32_t* out) {
  int od = o != b;
  int td = t != b;
  if (od && td && o != t) return 0;
  *out = td ? t : o;
  return 1;
}

static int pick_u64(uint64_t b, uint64_t o, uint64_t t, uint64_t* out) {
  int od = o != b;
  int td = t != b;
  if (od && td && o != t) return 0;
  *out = td ? t : o;
  return 1;
}

static void live_snap(const char* seg, Snap* rows) {
  uint32_t i;
  memset(rows, 0, sizeof(Snap) * TP_REL_ROWS);
  for (i = 1; i <= g_nrels; ++i) {
    if (strcmp(g_rels[i].owner, seg) != 0 || !g_rels[i].live) continue;
    rows[i].origin = g_rels[i].origin;
    rows[i].dest = g_rels[i].dest;
    rows[i].dir = g_rels[i].dir;
    rows[i].kind = g_rels[i].kind;
    rows[i].strength = bits_of(g_rels[i].strength);
    rows[i].pattern = bits_of(g_rels[i].pattern);
    rows[i].live = 1;
    rows[i].present = 1;
  }
}

int tp_rel_merge(const char* seg, const char* base_text, const char* theirs_text) {
  char base_seg[TP_REL_NAME];
  char their_seg[TP_REL_NAME];
  Snap* base;
  Snap* theirs;
  Snap* ours;
  Snap* out;
  uint32_t i;
  uint32_t top;
  int rc = 1;
  tp_rel_ok();
  if (!seg_ok(seg)) {
    tp_rel_bad("rel segment");
    return -1;
  }
  base = (Snap*)calloc(4 * (size_t)TP_REL_ROWS, sizeof(Snap));
  if (!base) {
    tp_rel_bad("rel table is full");
    return -1;
  }
  theirs = base + TP_REL_ROWS;
  ours = theirs + TP_REL_ROWS;
  out = ours + TP_REL_ROWS;
  if (!parse_snap(base_text, base_seg, base) || strcmp(base_seg, seg) != 0 ||
      !parse_snap(theirs_text, their_seg, theirs) || strcmp(their_seg, seg) != 0) {
    free(base);
    tp_rel_bad("rel snapshot");
    return -1;
  }
  live_snap(seg, ours);
  top = g_nrels;
  for (i = 1; i <= top; ++i) {
    int in_b = base[i].present;
    int in_o = ours[i].present;
    int in_t = theirs[i].present;
    if (!in_b && !in_o && !in_t) continue;
    if ((in_t || in_b) && (g_rels[i].owner[0] && strcmp(g_rels[i].owner, seg) != 0)) {
      rc = -1;
      tp_rel_bad("rel snapshot");
      break;
    }
    if (!in_b && in_o && !in_t) {
      out[i] = ours[i];
      continue;
    }
    if (!in_b && !in_o && in_t) {
      out[i] = theirs[i];
      continue;
    }
    if (!in_b && in_o && in_t) {
      if (!same_snap(&ours[i], &theirs[i])) {
        rc = 0;
        break;
      }
      out[i] = ours[i];
      continue;
    }
    if (in_b && !in_o && !in_t) {
      out[i] = base[i];
      out[i].live = 0;
      out[i].present = 1;
      continue;
    }
    if (in_b && in_o && !in_t) {
      if (!same_snap(&ours[i], &base[i])) {
        rc = 0;
        break;
      }
      out[i] = base[i];
      out[i].live = 0;
      out[i].present = 1;
      continue;
    }
    if (in_b && !in_o && in_t) {
      if (!same_snap(&theirs[i], &base[i])) {
        rc = 0;
        break;
      }
      out[i] = base[i];
      out[i].live = 0;
      out[i].present = 1;
      continue;
    }
    if (same_snap(&ours[i], &theirs[i]) || same_snap(&theirs[i], &base[i])) {
      out[i] = ours[i];
      continue;
    }
    if (same_snap(&ours[i], &base[i])) {
      out[i] = theirs[i];
      continue;
    }
    if (locked_row(&base[i]) || locked_row(&ours[i]) || locked_row(&theirs[i])) {
      rc = 0;
      break;
    }
    out[i].present = 1;
    out[i].live = 1;
    if (!pick_u32(base[i].origin, ours[i].origin, theirs[i].origin, &out[i].origin) ||
        !pick_u32(base[i].dest, ours[i].dest, theirs[i].dest, &out[i].dest) ||
        !pick_i32(base[i].dir, ours[i].dir, theirs[i].dir, &out[i].dir) ||
        !pick_i32(base[i].kind, ours[i].kind, theirs[i].kind, &out[i].kind) ||
        !pick_u64(base[i].strength, ours[i].strength, theirs[i].strength, &out[i].strength) ||
        !pick_u64(base[i].pattern, ours[i].pattern, theirs[i].pattern, &out[i].pattern) ||
        locked_kind(out[i].kind)) {
      rc = 0;
      break;
    }
  }
  if (rc == 1) {
    for (i = 1; i <= top; ++i) {
      if (!out[i].present) continue;
      if (strcmp(g_rels[i].owner, seg) != 0) continue;
      apply_snap(i, &out[i]);
    }
  }
  free(base);
  return rc;
}
