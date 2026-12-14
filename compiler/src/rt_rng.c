/* mt19937_64, the C++11 engine, plus the unbiased range and randf from USE.
   Linked into tpcc and into an amd64 program that calls rng. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct TpRng {
  uint64_t mt[312];
  size_t idx;
} TpRng;

static void tp_twist(TpRng* r) {
  const uint64_t matrix = 0xB5026F5AA96619E9ULL;
  const uint64_t lower = 0x7FFFFFFFULL;
  const uint64_t upper = ~lower;
  int i;
  for (i = 0; i < 312; i++) {
    uint64_t x = (r->mt[i] & upper) | (r->mt[(i + 1) % 312] & lower);
    uint64_t xa = x >> 1;
    if (x & 1ULL) xa ^= matrix;
    r->mt[i] = r->mt[(i + 156) % 312] ^ xa;
  }
  r->idx = 0;
}

void tp_rng_seed(TpRng* r, uint64_t seed) {
  const uint64_t f = 6364136223846793005ULL;
  int i;
  r->mt[0] = seed;
  for (i = 1; i < 312; i++) {
    uint64_t x = r->mt[i - 1];
    r->mt[i] = f * (x ^ (x >> 62)) + (uint64_t)i;
  }
  r->idx = 312;
}

TpRng* tp_rng_new(uint64_t seed) {
  TpRng* r = (TpRng*)malloc(sizeof(TpRng));
  if (!r) return 0;
  tp_rng_seed(r, seed);
  return r;
}

TpRng* tp_rng_clone(const TpRng* src) {
  TpRng* r;
  if (!src) return 0;
  r = (TpRng*)malloc(sizeof(TpRng));
  if (!r) return 0;
  memcpy(r, src, sizeof(TpRng));
  return r;
}

uint64_t tp_rng_next(TpRng* r) {
  uint64_t y;
  if (r->idx >= 312) tp_twist(r);
  y = r->mt[r->idx++];
  y ^= (y >> 29) & 0x5555555555555555ULL;
  y ^= (y << 17) & 0x71D67FFFEDA60000ULL;
  y ^= (y << 37) & 0xFFF7EEE000000000ULL;
  y ^= (y >> 43);
  return y;
}

int64_t tp_rand_range(TpRng* r, int64_t lo, int64_t hi, int bits) {
  uint64_t n;
  uint64_t rem;
  uint64_t w;
  if (bits >= 64 && lo == (int64_t)((uint64_t)1 << 63) && hi == (int64_t)(((uint64_t)1 << 63) - 1)) {
    return (int64_t)tp_rng_next(r);
  }
  n = (uint64_t)(hi - lo) + 1ULL;
  if (n == 0) return (int64_t)tp_rng_next(r);
  rem = (-n) % n;
  do {
    w = tp_rng_next(r);
  } while (w < rem);
  return lo + (int64_t)(w % n);
}

double tp_randf(TpRng* r) {
  uint64_t w = tp_rng_next(r) >> 11;
  return (double)w * (1.0 / 9007199254740992.0);
}

int32_t tp_dpbusd(uint32_t a, uint32_t b, int32_t acc) {
  int32_t s = acc;
  int i;
  for (i = 0; i < 4; i++) {
    uint32_t ua = (a >> (8 * i)) & 255u;
    int32_t sb = (int32_t)(int8_t)((b >> (8 * i)) & 255u);
    s += (int32_t)ua * sb;
  }
  return s;
}

static int tp_trit_digit(unsigned raw) {
  if (raw == 0) return -1;
  if (raw == 1) return 0;
  if (raw == 2) return 1;
  exit(1);
  return 0;
}

static unsigned tp_trit_enc(int digit) {
  if (digit == -1) return 0;
  if (digit == 0) return 1;
  return 2;
}

uint64_t tp_trit_neg(uint64_t bits, int n) {
  uint64_t out = 0;
  int i;
  for (i = 0; i < n; i++) {
    int d = -tp_trit_digit((unsigned)((bits >> (2 * i)) & 3ull));
    out |= (uint64_t)tp_trit_enc(d) << (2 * i);
  }
  return out;
}

uint64_t tp_trit_add(uint64_t a, uint64_t b, int n) {
  int carry = 0;
  uint64_t out = 0;
  int i;
  for (i = 0; i < n; i++) {
    int ta = tp_trit_digit((unsigned)((a >> (2 * i)) & 3ull));
    int tb = tp_trit_digit((unsigned)((b >> (2 * i)) & 3ull));
    int s = ta + tb + carry;
    int digit;
    if (s > 1) {
      digit = s - 3;
      carry = 1;
    } else if (s < -1) {
      digit = s + 3;
      carry = -1;
    } else {
      digit = s;
      carry = 0;
    }
    out |= (uint64_t)tp_trit_enc(digit) << (2 * i);
  }
  return out;
}

int64_t tp_trit_to_int(uint64_t bits, int n) {
  int64_t mag = 0;
  int64_t place = 1;
  int i;
  for (i = 0; i < n; i++) {
    mag += (int64_t)tp_trit_digit((unsigned)((bits >> (2 * i)) & 3ull)) * place;
    place *= 3;
  }
  return mag;
}

uint64_t tp_int_to_trit(int64_t v, int n) {
  int64_t mod = 1;
  int64_t half;
  uint64_t out = 0;
  int i;
  for (i = 0; i < n; i++) mod *= 3;
  half = (mod - 1) / 2;
  if (v < -half || v > half) exit(1);
  for (i = 0; i < n; i++) {
    int64_t r = v % 3;
    int64_t q;
    int digit;
    if (r < 0) r += 3;
    q = v / 3;
    if ((v % 3) < 0) q -= 1;
    if (r == 2) {
      digit = -1;
      v = q + 1;
    } else {
      digit = (int)r;
      v = q;
    }
    out |= (uint64_t)tp_trit_enc(digit) << (2 * i);
  }
  return out;
}
