#pragma once

#include "tp/bytecode.hpp"

#include <string>

namespace tp {

/* After eval. Writes source.tpth_f and source.tpth_fh. Does not run the program.
   Bytecode stays the program. The files are an index of it. */
void write_flow(const Program& prog, const std::string& source_path);

}  // namespace tp
