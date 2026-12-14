#pragma once

#include <fstream>
#include <sstream>
#include <string>

namespace tp {

inline bool vec_name(const std::string& n) { return n == "i32x8" || n == "i64x4" || n == "f64x4"; }

inline int vec_lanes(const std::string& n) {
  if (n == "i32x8") return 8;
  if (n == "i64x4" || n == "f64x4") return 4;
  return 0;
}

inline bool host_has_avx() {
  static int cached = -1;
  if (cached >= 0) return cached != 0;
  std::ifstream in("/proc/cpuinfo");
  std::stringstream ss;
  ss << in.rdbuf();
  std::string flags = ss.str();
  cached = flags.find(" avx ") != std::string::npos || flags.find(" avx\n") != std::string::npos ? 1 : 0;
  return cached != 0;
}

inline bool host_has_vnni() {
  static int cached = -1;
  if (cached >= 0) return cached != 0;
  std::ifstream in("/proc/cpuinfo");
  std::stringstream ss;
  ss << in.rdbuf();
  std::string flags = ss.str();
  cached = flags.find(" avx512_vnni ") != std::string::npos || flags.find(" avx512_vnni\n") != std::string::npos ? 1 : 0;
  return cached != 0;
}

}  // namespace tp
