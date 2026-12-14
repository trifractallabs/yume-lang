# Pages

What 1.3 runs. A page is 4096 bytes, 512 cells. The interpreter's frame allocator bumps to the next page when the frame does not fit the cells left on this one. Cell 0 is empty, so the first frame starts at 1 and a small frame does not move. An array is one contiguous run. An amd64 frame larger than 4096 bytes is rounded up to a page. A `@mutex` static slab is aligned to 64 bytes. Other static slabs are aligned to 8.

A vector is consecutive cells. The amd64 listing gathers them with `vpinsrd` or `vpinsrq` into `ymm`. It does not issue one aligned vector load of the object, so the page rule does not also force a 32-byte base. There is no second allocator. `freemem` is still the operating system's free-byte count. The JIT word "page" is still the `dlopen` handle of a compiled function.

`@blockinit`, `@blockpack`, `@paged`, and `@memory_hard` are not tokens. A 2 MiB page is not selected. Two lanes of a pure worker do not share a cell, so the gap between them is not a second placement rule.
