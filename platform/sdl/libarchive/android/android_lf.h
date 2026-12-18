/* SPDX-License-Identifier: BSD-2-Clause */
/* libarchive's archive.h and archive_entry.h read this on Android (__ANDROID__ with __LIBARCHIVE_BUILD). Upstream's
   copy (contrib/android/include) maps the file calls to their 64-bit names for 32-bit Android; the Android build is
   arm64 only (lane A1), where off_t is already 64 bits, so there is nothing to map. */
#ifndef ARCHIVE_ANDROID_LF_H_INCLUDED
#define ARCHIVE_ANDROID_LF_H_INCLUDED
#if !defined(__LP64__)
#error "the Android build is arm64 only (off_t is 32 bits here)"
#endif
#endif
