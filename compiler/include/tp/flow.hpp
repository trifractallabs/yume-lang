#pragma once

#include "tp/bytecode.hpp"

#include <string>

namespace tp {

/* disk: the files next to the source. ram: the same names on a tmpfs, so a
   live edit does not rewrite the stored copy. both: write the pair together.
   The bytecode is the program. These files are an index of it. */
enum class AnnotWhere { Disk = 0, Ram = 1, Both = 2 };

bool set_annot_where(const std::string& name);
AnnotWhere annot_where();

/* Where a stored path is mirrored when the residence includes ram.
   /dev/shm/yume-<stored path, with slashes turned into underscores>. */
std::string ram_path_for(const std::string& stored);

/* After eval, and again after a live body change. One generation is stamped
   on every copy this call writes. A reader treats a lower gen as stale. */
void write_flow(const Program& prog, const std::string& source_path);
/* Always updates the stored files. Also updates ram unless the residence is
   disk only. Used by flush. */
void write_flow_stored(const Program& prog, const std::string& source_path);

/* Stamp and write one summary. force_disk writes the stored path even in
   ram residence. */
void publish_text(const std::string& stored, const std::string& text, bool force_disk);

/* The human flow record of one function, rebuilt from the bytecode. The same
   lines a publish writes for that function and for the hidden loops it owns:
   effect, callers, blocks, edges, and the attribute marks. Not a file, and
   not a generation stamp. */
std::string flow_text(const Program& prog, uint32_t fn);

}  // namespace tp
