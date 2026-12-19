// SPDX-License-Identifier: GPL-3.0-or-later
// The backtrace the diagnostics write, per platform. bionic only has the execinfo one from API 33; on Android
// this header supplies the same two calls from the NDK's unwinder (_Unwind_Backtrace links at every API level).
// Frames are raw addresses: resolve them with llvm-symbolizer/addr2line against the unstripped .so.
// From shietgrupe-cpu13's Android port (github.com/shietgrupe-cpu13/redalert2-modern, GPL-3.0-or-later).
#pragma once
#if defined(__ANDROID__)
#include <stdint.h>
#include <stdio.h>
#include <unwind.h>
#include <unistd.h>

namespace ra2port_bt {

struct Capture {
    void **frames;
    int size;
    int count;
};

inline _Unwind_Reason_Code capture(_Unwind_Context *context, void *arg)
{
    Capture *c = (Capture *)arg;
    if (c->count >= c->size) return _URC_END_OF_STACK;
    c->frames[c->count++] = (void *)_Unwind_GetIP(context);
    return _URC_NO_REASON;
}

inline int backtrace(void **frames, int size)
{
    Capture c = {frames, size, 0};
    _Unwind_Backtrace(capture, &c);
    return c.count;
}

inline void backtrace_symbols_fd(void *const *frames, int count, int fd)
{
    char line[32];
    for (int i = 0; i < count; ++i) {
        int n = snprintf(line, sizeof line, "%d 0x%016llx\n", i, (unsigned long long)(uintptr_t)frames[i]);
        if (n > 0) (void)!write(fd, line, (size_t)n);
    }
}

}  // namespace ra2port_bt

using ra2port_bt::backtrace;
using ra2port_bt::backtrace_symbols_fd;
#else
#include <execinfo.h>
#endif
