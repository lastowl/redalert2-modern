// SPDX-License-Identifier: GPL-3.0-or-later
// Mods in the app (lane C16, mod support level 3): a .zip or .rar put in a Mods folder (on iOS the
// app's Documents/Mods, which the Files app shows) is unpacked into a folder of its name at the app's
// start (a .rar, RAR4 or RAR5, through libarchive: vendor/libarchive, on the Mac, iOS, Linux and Windows),
// and a mod's optional mod.ini names and describes it for the Enhancements page's Mod row.
// Native app code, not game code.
//
// mod.ini (optional, in the mod's folder, any case):
//   [Mod]
//   Name=Shown on the Mod row (else the folder's name)
//   Description=Shown under the page when the row is chosen
#include "mod_import.hpp"

#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <string>
#include <vector>
// Where a Mods folder's archives are unpacked: everywhere the host runs. zlib is the system's on the Mac,
// iOS and Linux (lane L7), vendor/zlib on Windows (CMakeLists.txt ra2_zlib_sources).
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
#define RA2_MOD_ARCHIVES 1
#include <zlib.h>
#endif
#ifdef RA2_HAVE_LIBARCHIVE
#include <archive.h>
#include <archive_entry.h>
#include <locale.h>
#ifdef __APPLE__
#include <xlocale.h>   // newlocale and uselocale (glibc has them in locale.h)
#endif
#endif
#if defined(__linux__)
#include <unistd.h>   // rmdir (the Mac's headers bring it in)
#endif
#ifdef _WIN32
#include <wchar.h>
#endif

namespace {
// The file system by UTF-8 names. On Windows the C runtime's narrow calls read a name in the system's code
// page, where a mod's or an archive entry's non-ASCII name (RAR4's Unicode names, say) is lost: there each
// goes through the runtime's UTF-16 calls instead. (No <windows.h> here: the port's own Win32 names clash.)
#ifdef _WIN32
std::wstring wide(const std::string &s)
{
    std::wstring w;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        uint32_t cp = c;
        int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (more) cp = c & (0x3F >> more);
        ++i;
        for (int k = 0; k < more && i < s.size(); ++k, ++i) cp = cp << 6 | ((unsigned char)s[i] & 0x3F);
        if (cp >= 0x10000) {
            cp -= 0x10000;
            w += (wchar_t)(0xD800 + (cp >> 10));
            w += (wchar_t)(0xDC00 + (cp & 0x3FF));
        } else {
            w += (wchar_t)cp;
        }
    }
    return w;
}
std::string utf8(const wchar_t *w)
{
    std::string s;
    for (; *w; ++w) {
        uint32_t cp = (uint16_t)*w;
        if (cp >= 0xD800 && cp < 0xDC00 && w[1] >= 0xDC00 && w[1] < 0xE000) cp = 0x10000 + ((cp - 0xD800) << 10) + ((uint16_t)*++w - 0xDC00);
        if (cp < 0x80) s += (char)cp;
        else if (cp < 0x800) { s += (char)(0xC0 | cp >> 6); s += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { s += (char)(0xE0 | cp >> 12); s += (char)(0x80 | (cp >> 6 & 0x3F)); s += (char)(0x80 | (cp & 0x3F)); }
        else { s += (char)(0xF0 | cp >> 18); s += (char)(0x80 | (cp >> 12 & 0x3F)); s += (char)(0x80 | (cp >> 6 & 0x3F)); s += (char)(0x80 | (cp & 0x3F)); }
    }
    return s;
}
FILE *open_file(const std::string &p, const char *mode) { return _wfopen(wide(p).c_str(), wide(mode).c_str()); }
bool is_dir(const std::string &p)
{
    struct _stat64 st;
    return _wstat64(wide(p).c_str(), &st) == 0 && (st.st_mode & _S_IFMT) == _S_IFDIR;
}
bool new_dir(const std::string &p) { return _wmkdir(wide(p).c_str()) == 0; }
void remove_file(const std::string &p) { _wremove(wide(p).c_str()); }
void remove_dir(const std::string &p) { _wrmdir(wide(p).c_str()); }
bool move_to(const std::string &from, const std::string &to) { return _wrename(wide(from).c_str(), wide(to).c_str()) == 0; }
// A folder's names (without "." and ".."); empty when it cannot be read.
std::vector<std::string> list_dir(const std::string &p)
{
    std::vector<std::string> names;
    if (_WDIR *d = _wopendir(wide(p).c_str())) {
        while (struct _wdirent *e = _wreaddir(d))
            if (wcscmp(e->d_name, L".") && wcscmp(e->d_name, L"..")) names.push_back(utf8(e->d_name));
        _wclosedir(d);
    }
    return names;
}
#else
FILE *open_file(const std::string &p, const char *mode) { return fopen(p.c_str(), mode); }
bool is_dir(const std::string &p)
{
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}
bool new_dir(const std::string &p) { return mkdir(p.c_str(), 0755) == 0; }
void remove_file(const std::string &p) { remove(p.c_str()); }
void remove_dir(const std::string &p) { rmdir(p.c_str()); }
bool move_to(const std::string &from, const std::string &to) { return rename(from.c_str(), to.c_str()) == 0; }
std::vector<std::string> list_dir(const std::string &p)
{
    std::vector<std::string> names;
    if (DIR *d = opendir(p.c_str())) {
        while (struct dirent *e = readdir(d))
            if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) names.push_back(e->d_name);
        closedir(d);
    }
    return names;
}
#endif
bool make_dirs(const std::string &path)
{
    std::string at;
    for (size_t i = 0; i <= path.size(); ++i) {
        if (i == path.size() || path[i] == '/') {
            if (!at.empty() && !is_dir(at) && !new_dir(at)) return false;
        }
        if (i < path.size()) at += path[i];
    }
    return true;
}
std::string trim(std::string s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}
uint32_t rd32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
uint16_t rd16(const unsigned char *p) { return (uint16_t)(p[0] | p[1] << 8); }

// A path inside the archive that stays inside the folder: no absolute path, no "..", no drive.
bool safe_name(const std::string &name)
{
    if (name.empty() || name[0] == '/' || name[0] == '\\' || name.find(':') != std::string::npos) return false;
    size_t start = 0;
    while (start <= name.size()) {
        size_t end = name.find_first_of("/\\", start);
        if (end == std::string::npos) end = name.size();
        if (name.compare(start, end - start, "..") == 0 && end - start == 2) return false;
        start = end + 1;
    }
    return true;
}

#ifdef RA2_MOD_ARCHIVES
// Unpacks a .zip (stored and deflated entries; no ZIP64, no encryption) into folder. When every entry
// sits in one top folder, that folder's contents go to folder (a zipped mod folder). False on an
// archive it cannot read; nothing half written is left as the mod (the caller unpacks into a temporary
// folder and renames it).
bool unzip(const std::string &zip, const std::string &folder)
{
    FILE *f = open_file(zip, "rb");
    if (!f) return false;
    std::vector<unsigned char> data;
    unsigned char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) data.insert(data.end(), buf, buf + n);
    fclose(f);
    if (data.size() < 22) return false;
    size_t eocd = std::string::npos;
    for (size_t i = data.size() - 22 + 1; i-- > 0 && data.size() - i <= 22 + 65535;) {
        if (rd32(&data[i]) == 0x06054b50) { eocd = i; break; }
    }
    if (eocd == std::string::npos) return false;
    uint32_t entries = rd16(&data[eocd + 10]), dir_size = rd32(&data[eocd + 12]), dir_at = rd32(&data[eocd + 16]);
    if ((uint64_t)dir_at + dir_size > data.size()) return false;
    struct Entry { std::string name; uint32_t method, comp, size, local; bool link; };
    std::vector<Entry> list;
    size_t p = dir_at;
    for (uint32_t i = 0; i < entries; ++i) {
        if (p + 46 > data.size() || rd32(&data[p]) != 0x02014b50) return false;
        uint16_t flags = rd16(&data[p + 8]);
        Entry e;
        e.method = rd16(&data[p + 10]);
        e.comp = rd32(&data[p + 20]);
        e.size = rd32(&data[p + 24]);
        uint16_t name_len = rd16(&data[p + 28]), extra = rd16(&data[p + 30]), comment = rd16(&data[p + 32]);
        e.local = rd32(&data[p + 42]);
        // A symbolic link (a Unix zip: made by host 3, S_IFLNK in the external attributes' top half): skipped.
        e.link = data[p + 5] == 3 && ((rd32(&data[p + 38]) >> 16) & 0170000) == 0120000;
        if (p + 46 + name_len > data.size()) return false;
        e.name.assign((const char *)&data[p + 46], name_len);
        p += 46 + name_len + extra + comment;
        if (flags & 1) return false;                                           // encrypted
        if (e.comp == 0xFFFFFFFFu || e.size == 0xFFFFFFFFu || e.local == 0xFFFFFFFFu) return false;   // ZIP64
        for (char &c : e.name) if (c == '\\') c = '/';
        if (e.name.compare(0, 9, "__MACOSX/") == 0) continue;               // Finder's resource forks
        if (!safe_name(e.name)) return false;
        list.push_back(e);
    }
    // One top folder holding everything: strip it.
    std::string top;
    bool one_top = !list.empty();
    for (const Entry &e : list) {
        size_t slash = e.name.find('/');
        std::string first = slash == std::string::npos ? std::string() : e.name.substr(0, slash + 1);
        if (first.empty() || (!top.empty() && first != top)) { one_top = false; break; }
        top = first;
    }
    if (!make_dirs(folder)) return false;
    for (const Entry &e : list) {
        std::string name = one_top ? e.name.substr(top.size()) : e.name;
        if (name.empty() || e.link) continue;
        std::string out = folder + "/" + name;
        if (name.back() == '/') {
            if (!make_dirs(out.substr(0, out.size() - 1))) return false;
            continue;
        }
        size_t slash = out.find_last_of('/');
        if (!make_dirs(out.substr(0, slash))) return false;
        if ((uint64_t)e.local + 30 > data.size() || rd32(&data[e.local]) != 0x04034b50) return false;
        size_t at = e.local + 30 + rd16(&data[e.local + 26]) + rd16(&data[e.local + 28]);
        if ((uint64_t)at + e.comp > data.size()) return false;
        std::vector<unsigned char> bytes(e.size);
        if (e.method == 0) {
            if (e.comp != e.size) return false;
            if (e.size) memcpy(bytes.data(), &data[at], e.size);
        } else if (e.method == 8) {
            z_stream z = {};
            if (inflateInit2(&z, -15) != Z_OK) return false;
            z.next_in = &data[at];
            z.avail_in = e.comp;
            z.next_out = bytes.data();
            z.avail_out = e.size;
            int r = inflate(&z, Z_FINISH);
            inflateEnd(&z);
            if (r != Z_STREAM_END || z.total_out != e.size) return false;
        } else {
            return false;                                                      // another method
        }
        FILE *o = open_file(out, "wb");
        if (!o) return false;
        bool ok = fwrite(bytes.data(), 1, bytes.size(), o) == bytes.size();
        fclose(o);
        if (!ok) return false;
    }
    return true;
}
#endif

void remove_tree(const std::string &path)
{
    for (const std::string &name : list_dir(path)) {
        std::string p = path + "/" + name;
        if (is_dir(p)) remove_tree(p); else remove_file(p);
    }
    remove_dir(path);
}

#ifdef RA2_HAVE_LIBARCHIVE
// Unpacks a .rar (RAR4, RAR5; or a zip our reader cannot read) with libarchive, by unzip's rules: names
// that stay inside folder, Finder's __MACOSX/ left out, one top folder stripped, plain files and folders
// only (symbolic and hard links skipped). Two passes: the names first (for the top folder), then the data.
// A header's ARCHIVE_WARN (a name not convertible, say) still gives an entry; an unusable name refuses the archive.
bool unpack_libarchive_here(const std::string &path, const std::string &folder)
{
    auto open = [&]() -> struct archive * {
        struct archive *a = archive_read_new();
        archive_read_support_format_rar(a);
        archive_read_support_format_rar5(a);
        archive_read_support_format_zip(a);
#ifdef _WIN32
        // A RAR4 name without the Unicode flag in UTF-8 (what Unix tools write), as the Mac and Linux read it under
        // their UTF-8 locale, not in the system's code page (libarchive's choice on Windows; WinRAR flags any
        // non-ASCII name Unicode, and RAR5's names are always UTF-8).
        archive_read_set_format_option(a, "rar", "hdrcharset", "UTF-8");
        int opened = archive_read_open_filename_w(a, wide(path).c_str(), 65536);   // the name in UTF-16, as above
#else
        int opened = archive_read_open_filename(a, path.c_str(), 65536);
#endif
        if (opened != ARCHIVE_OK) { archive_read_free(a); return nullptr; }
        return a;
    };
    auto entry_name = [](struct archive_entry *e) {
        const char *n = archive_entry_pathname_utf8(e);
        if (!n) n = archive_entry_pathname(e);
        std::string name = n ? n : "";
        for (char &c : name) if (c == '\\') c = '/';
        // A RAR keeps a folder's name without the zip's '/': add it, so a mod folder's own entry
        // counts as that top folder.
        if (archive_entry_filetype(e) == AE_IFDIR && !name.empty() && name.back() != '/') name += '/';
        return name;
    };
    struct archive *a = open();
    if (!a) return false;
    std::vector<std::string> names;
    struct archive_entry *e;
    int r;
    while ((r = archive_read_next_header(a, &e)) == ARCHIVE_OK || r == ARCHIVE_WARN) {
        std::string name = entry_name(e);
        if (name.compare(0, 9, "__MACOSX/") == 0) continue;
        if (!safe_name(name)) { archive_read_free(a); return false; }
        names.push_back(name);
    }
    archive_read_free(a);
    if (r != ARCHIVE_EOF || names.empty()) return false;
    std::string top;
    bool one_top = true;
    for (const std::string &n : names) {
        size_t slash = n.find('/');
        std::string first = slash == std::string::npos ? std::string() : n.substr(0, slash + 1);
        if (first.empty() || (!top.empty() && first != top)) { one_top = false; break; }
        top = first;
    }
    if (!make_dirs(folder) || !(a = open())) return false;
    bool ok = true;
    while (ok && ((r = archive_read_next_header(a, &e)) == ARCHIVE_OK || r == ARCHIVE_WARN)) {
        std::string name = entry_name(e);
        if (name.compare(0, 9, "__MACOSX/") == 0 || !safe_name(name)) continue;
        if (one_top) name = name.substr(top.size());
        while (!name.empty() && name.back() == '/') name.pop_back();
        if (name.empty()) continue;
        std::string out = folder + "/" + name;
        mode_t type = archive_entry_filetype(e);
        if (type == AE_IFDIR) { ok = make_dirs(out); continue; }
        if (type != AE_IFREG || archive_entry_hardlink(e)) continue;        // links and devices: not a mod's
        if (!make_dirs(out.substr(0, out.find_last_of('/')))) { ok = false; break; }
        FILE *o = open_file(out, "wb");
        if (!o) { ok = false; break; }
        const void *block;
        size_t size;
        la_int64_t offset;
        while ((r = archive_read_data_block(a, &block, &size, &offset)) == ARCHIVE_OK) {
#ifdef _WIN32
            if (_fseeki64(o, offset, SEEK_SET) != 0 || fwrite(block, 1, size, o) != size) { ok = false; break; }
#else
            if (fseeko(o, offset, SEEK_SET) != 0 || fwrite(block, 1, size, o) != size) { ok = false; break; }
#endif
        }
        if (r != ARCHIVE_EOF) ok = false;
        if (fclose(o) != 0) ok = false;
    }
    if (ok && r != ARCHIVE_EOF) ok = false;
    if (!ok) fprintf(stderr, "mods: %s: %s\n", path.c_str(), archive_error_string(a) ? archive_error_string(a) : "unreadable");
    archive_read_free(a);
    return ok;
}

// RAR4 keeps Unicode names as UTF-16, which libarchive turns into the locale's character set: the app's is "C"
// (ASCII), where such a name is lost. A UTF-8 locale for this thread, while unpacking, keeps them whole. (Windows:
// libarchive keeps the UTF-16 name and archive_entry_pathname_utf8 converts it itself; no locale is needed.)
#ifdef _WIN32
bool unpack_libarchive(const std::string &path, const std::string &folder) { return unpack_libarchive_here(path, folder); }
#else
bool unpack_libarchive(const std::string &path, const std::string &folder)
{
    locale_t utf8 = newlocale(LC_CTYPE_MASK, "UTF-8", (locale_t)0);
    if (!utf8) utf8 = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);   // glibc's name (it has no bare "UTF-8")
    locale_t was = utf8 ? uselocale(utf8) : (locale_t)0;
    bool ok = unpack_libarchive_here(path, folder);
    if (utf8) {
        uselocale(was);
        freelocale(utf8);
    }
    return ok;
}
#endif
#endif

#ifdef RA2_MOD_ARCHIVES
// Unpacks a mod's archive into folder: our own reader for a .zip, libarchive (where built) for a .rar and
// for a .zip our reader cannot read (ZIP64, another method).
bool unpack(const std::string &path, const std::string &folder)
{
    size_t len = path.size();
    if (len > 4 && !strcasecmp(path.c_str() + len - 4, ".zip") && unzip(path, folder)) return true;
#ifdef RA2_HAVE_LIBARCHIVE
    remove_tree(folder);
    return unpack_libarchive(path, folder);
#else
    return false;
#endif
}

// A mod archive's name: <name>.zip, or <name>.rar where libarchive is built.
bool archive_name(const char *name)
{
    size_t len = strlen(name);
    if (name[0] == '.' || len < 5) return false;
    const char *ext = name + len - 4;
    if (!strcasecmp(ext, ".zip")) return true;
#ifdef RA2_HAVE_LIBARCHIVE
    if (!strcasecmp(ext, ".rar")) return true;
#endif
    return false;
}
#endif
}  // namespace

namespace mods {

int import_zips(const std::string &mods_dir)
{
    int imported = 0;
#ifdef RA2_MOD_ARCHIVES
    std::vector<std::string> zips;
    for (const std::string &name : list_dir(mods_dir))
        if (archive_name(name.c_str())) zips.push_back(name);
    for (const std::string &zip : zips) {
        std::string name = zip.substr(0, zip.size() - 4);
        std::string folder = mods_dir + "/" + name;
        if (is_dir(folder)) continue;                                          // already unpacked
        std::string temp = mods_dir + "/.importing-" + name;
        remove_tree(temp);
        if (unpack(mods_dir + "/" + zip, temp) && move_to(temp, folder)) {
            fprintf(stderr, "mods: %s unpacked into Mods/%s\n", zip.c_str(), name.c_str());
            ++imported;
        } else {
            remove_tree(temp);
            fprintf(stderr, "mods: %s could not be unpacked (a .zip of stored or deflated files, or a .rar, is needed)\n", zip.c_str());
        }
    }
#else
    (void)mods_dir;
#endif
    return imported;
}

bool manifest(const std::string &mod_dir, std::string *name, std::string *description)
{
    std::string path;
    for (const std::string &name : list_dir(mod_dir))
        if (!strcasecmp(name.c_str(), "mod.ini")) { path = mod_dir + "/" + name; break; }
    FILE *f = path.empty() ? nullptr : open_file(path, "r");
    if (!f) return false;
    char line[1024];
    bool in_mod = false, found = false;
    while (fgets(line, sizeof line, f)) {
        std::string l = trim(line);
        if (l.size() >= 3 && (unsigned char)l[0] == 0xEF && (unsigned char)l[1] == 0xBB && (unsigned char)l[2] == 0xBF) l = trim(l.substr(3));
        if (l.empty() || l[0] == ';' || l[0] == '#') continue;
        if (l[0] == '[') { in_mod = !strcasecmp(l.c_str(), "[Mod]"); continue; }
        size_t eq = l.find('=');
        if (!in_mod || eq == std::string::npos) continue;
        std::string key = trim(l.substr(0, eq)), value = trim(l.substr(eq + 1));
        if (!strcasecmp(key.c_str(), "Name") && !value.empty()) { if (name) *name = value; found = true; }
        else if (!strcasecmp(key.c_str(), "Description") && !value.empty()) { if (description) *description = value; found = true; }
    }
    fclose(f);
    return found;
}

}  // namespace mods
