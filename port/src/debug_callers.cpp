// SPDX-License-Identifier: GPL-3.0-or-later
// ra2port_callers (diagnostics): the calling code as text, for logs the units' dialect cannot symbolise
// itself (the game's glue builds without the system headers; yr/glue/yr_damage_log.cpp, RA2_NATIVE_DAMAGE_LOG).
#include <cxxabi.h>
#include <dlfcn.h>
#if defined(__ANDROID__)
#include <unwind.h>
// Android's libc has backtrace() only from API 33: the unwinder's walk instead.
namespace {
struct Walk { void **frames; int count, most; };
_Unwind_Reason_Code walk_frame(struct _Unwind_Context *context, void *arg)
{
    Walk *w = (Walk *)arg;
    uintptr_t pc = _Unwind_GetIP(context);
    if (pc && w->count < w->most) w->frames[w->count++] = (void *)pc;
    return w->count < w->most ? _URC_NO_REASON : _URC_END_OF_STACK;
}
int backtrace(void **frames, int most)
{
    Walk w = {frames, 0, most};
    _Unwind_Backtrace(walk_frame, &w);
    return w.count;
}
}  // namespace
#else
#include <execinfo.h>
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Up to `most` callers of the caller, each "name(module+0xoffset)", joined by " < "; frames whose symbol
// contains one of the '|'-separated words in `skip` are left out.
extern "C" void ra2port_callers(char *text, size_t size, int most, const char *skip)
{
    void *frames[32];
    int count = backtrace(frames, 32);
    size_t used = 0;
    int shown = 0;
    if (size) text[0] = 0;
    for (int i = 2; i < count && shown < most; ++i) {
        Dl_info info;
        const char *name = "?";
        char *plain = nullptr;
        uintptr_t offset = 0;
        const char *module = "?";
        if (dladdr(frames[i], &info)) {
            if (info.dli_sname) {
                int status = 0;
                plain = abi::__cxa_demangle(info.dli_sname, nullptr, nullptr, &status);
                name = plain ? plain : info.dli_sname;
            }
            if (info.dli_fname) {
                module = strrchr(info.dli_fname, '/');
                module = module ? module + 1 : info.dli_fname;
            }
            offset = (uintptr_t)frames[i] - (uintptr_t)info.dli_fbase;
        }
        bool skipped = false;
        for (const char *w = skip; w && *w;) {
            const char *end = strchr(w, '|');
            size_t len = end ? (size_t)(end - w) : strlen(w);
            char word[64];
            if (len && len < sizeof word) {
                memcpy(word, w, len);
                word[len] = 0;
                if (strstr(name, word)) skipped = true;
            }
            w = end ? end + 1 : w + len;
        }
        if (!skipped) {
            int n = snprintf(text + used, size - used, "%s%s(%s+0x%lx)", shown ? " < " : "", name, module, (unsigned long)offset);
            if (n > 0 && (size_t)n < size - used) used += n;
            ++shown;
        }
        free(plain);
    }
}
