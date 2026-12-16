// SPDX-License-Identifier: GPL-3.0-or-later
// Mods in the app (lane C16, mod support level 3): a .zip or .rar put in a Mods folder (on iOS the
// app's Documents/Mods, which the Files app shows) is unpacked into a folder of its name at the app's
// start (a .rar, RAR4 or RAR5, through libarchive: vendor/libarchive, Mac and iOS), and a mod's
// optional mod.ini names and describes it for the Enhancements page's Mod row.
// Native app code, not game code.
//
// mod.ini (optional, in the mod's folder, any case):
//   [Mod]
//   Name=Shown on the Mod row (else the folder's name)
//   Description=Shown under the page when the row is chosen
#include "mod_import.hpp"

#include <ctype.h>
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <string>
#include <vector>
#if defined(__APPLE__) || defined(__linux__)
// Linux (lane L7) unpacks a .zip as the Mac and iOS do: zlib is a system library there too
// (Windows has none, so its Mods folder takes folders only).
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

namespace {
bool is_dir(const std::string &p)
{
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}
bool make_dirs(const std::string &path)
{
    std::string at;
    for (size_t i = 0; i <= path.size(); ++i) {
        if (i == path.size() || path[i] == '/') {
            if (!at.empty() && !is_dir(at) && mkdir(at.c_str(), 0755) != 0) return false;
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

#if defined(__APPLE__) || defined(__linux__)
// Unpacks a .zip (stored and deflated entries; no ZIP64, no encryption) into folder. When every entry
// sits in one top folder, that folder's contents go to folder (a zipped mod folder). False on an
// archive it cannot read; nothing half written is left as the mod (the caller unpacks into a temporary
// folder and renames it).
bool unzip(const std::string &zip, const std::string &folder)
{
    FILE *f = fopen(zip.c_str(), "rb");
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
        FILE *o = fopen(out.c_str(), "wb");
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
    if (DIR *d = opendir(path.c_str())) {
        while (struct dirent *e = readdir(d)) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            std::string p = path + "/" + e->d_name;
            if (is_dir(p)) remove_tree(p); else remove(p.c_str());
        }
        closedir(d);
    }
    rmdir(path.c_str());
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
        if (archive_read_open_filename(a, path.c_str(), 65536) != ARCHIVE_OK) { archive_read_free(a); return nullptr; }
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
        FILE *o = fopen(out.c_str(), "wb");
        if (!o) { ok = false; break; }
        const void *block;
        size_t size;
        la_int64_t offset;
        while ((r = archive_read_data_block(a, &block, &size, &offset)) == ARCHIVE_OK) {
            if (fseeko(o, offset, SEEK_SET) != 0 || fwrite(block, 1, size, o) != size) { ok = false; break; }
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
// (ASCII), where such a name is lost. A UTF-8 locale for this thread, while unpacking, keeps them whole.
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

#if defined(__APPLE__) || defined(__linux__)
// Unpacks a mod's archive into folder: our own reader for a .zip, libarchive (where built) for a .rar and
// for a .zip our reader cannot read (ZIP64, another method).
bool unpack(const std::string &path, const std::string &folder)
{
    size_t len = path.size();
    bool zip = len > 4 && (!strcasecmp(path.c_str() + len - 4, ".zip") || !strcasecmp(path.c_str() + len - 4, ".exe"));
    if (zip && unzip(path, folder)) return true;                       // a self-extracting .exe is often a zip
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
#if defined(__APPLE__) || defined(__linux__)
    DIR *d = opendir(mods_dir.c_str());
    if (!d) return 0;
    std::vector<std::string> zips;
    while (struct dirent *e = readdir(d))
        if (archive_name(e->d_name)) zips.push_back(e->d_name);
    closedir(d);
    for (const std::string &zip : zips) {
        std::string name = zip.substr(0, zip.size() - 4);
        std::string folder = mods_dir + "/" + name;
        if (is_dir(folder)) continue;                                          // already unpacked
        std::string temp = mods_dir + "/.importing-" + name;
        remove_tree(temp);
        if (unpack(mods_dir + "/" + zip, temp) && rename(temp.c_str(), folder.c_str()) == 0) {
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

#ifdef __APPLE__
namespace {
bool map_file(const char *name)
{
    const char *dot = strrchr(name, '.');
    return dot && (!strcasecmp(dot, ".mmx") || !strcasecmp(dot, ".yro") || !strcasecmp(dot, ".mpr") ||
                   !strcasecmp(dot, ".yrm") || !strcasecmp(dot, ".map"));
}
// Moves the map files below dir (any depth) up to top; the first of a name wins.
int lift_maps(const std::string &dir, const std::string &top, int depth)
{
    int moved = 0;
    if (depth > 4) return 0;
    std::vector<std::string> subs;
    if (DIR *d = opendir(dir.c_str())) {
        while (struct dirent *e = readdir(d)) {
            if (e->d_name[0] == '.') continue;
            std::string p = dir + "/" + e->d_name;
            if (is_dir(p)) { subs.push_back(p); continue; }
            if (dir == top || !map_file(e->d_name)) continue;
            std::string to = top + "/" + e->d_name;
            struct stat st;
            if (stat(to.c_str(), &st) == 0) continue;
            if (rename(p.c_str(), to.c_str()) == 0) ++moved;
        }
        closedir(d);
    }
    for (const std::string &sub : subs) moved += lift_maps(sub, top, depth + 1);
    return moved;
}
}  // namespace
#endif

int gather_map_pack(const std::string &pack_dir)
{
    int moved = 0;
#ifdef __APPLE__
    std::vector<std::string> archives;
    if (DIR *d = opendir(pack_dir.c_str())) {
        while (struct dirent *e = readdir(d)) {
            size_t len = strlen(e->d_name);
            if (e->d_name[0] == '.' || len < 5) continue;
            if (archive_name(e->d_name) || !strcasecmp(e->d_name + len - 4, ".exe")) archives.push_back(e->d_name);
        }
        closedir(d);
    }
    for (const std::string &a : archives) {
        std::string marker = pack_dir + "/.unpacked-" + a;
        struct stat st;
        if (stat(marker.c_str(), &st) == 0) continue;
        std::string temp = pack_dir + "/.archive-" + a;
        remove_tree(temp);
        bool ok = unpack(pack_dir + "/" + a, temp);
        int n = ok ? lift_maps(temp, pack_dir, 0) : 0;
        // Maps straight at the archive's top (lift_maps moves only those below a top): moved here too.
        if (ok) {
            if (DIR *d = opendir(temp.c_str())) {
                while (struct dirent *e = readdir(d)) {
                    if (e->d_name[0] == '.' || !map_file(e->d_name)) continue;
                    std::string to = pack_dir + "/" + e->d_name;
                    if (stat(to.c_str(), &st) == 0) continue;
                    if (rename((temp + "/" + e->d_name).c_str(), to.c_str()) == 0) ++n;
                }
                closedir(d);
            }
        }
        remove_tree(temp);
        fprintf(stderr, "map pack: %s: %s (%d map files)\n", a.c_str(), ok ? "unpacked" : "not an archive read here", n);
        if (FILE *m = fopen(marker.c_str(), "w")) fclose(m);
        moved += n;
    }
    moved += lift_maps(pack_dir, pack_dir, 0);
#else
    (void)pack_dir;
#endif
    return moved;
}

namespace {
// A mod.ini section's <name>=<value> lines (any case for the file and section names; names without '/').
std::vector<std::pair<std::string, std::string>> ini_pairs(const std::string &mod_dir, const char *section, bool file_names = true)
{
    std::vector<std::pair<std::string, std::string>> out;
    std::string ini;
    if (DIR *d = opendir(mod_dir.c_str())) {
        while (struct dirent *e = readdir(d))
            if (!strcasecmp(e->d_name, "mod.ini")) ini = mod_dir + "/" + e->d_name;
        closedir(d);
    }
    FILE *f = ini.empty() ? nullptr : fopen(ini.c_str(), "r");
    if (!f) return out;
    char line[1024];
    bool in = false;
    while (fgets(line, sizeof line, f)) {
        std::string l = trim(line);
        if (l.empty() || l[0] == ';' || l[0] == '#') continue;
        if (l[0] == '[') { in = l.size() == strlen(section) + 2 && !strncasecmp(l.c_str() + 1, section, strlen(section)); continue; }
        size_t eq = l.find('=');
        if (!in || eq == std::string::npos) continue;
        std::string from = trim(l.substr(0, eq)), to = trim(l.substr(eq + 1));
        if (!from.empty() && (!to.empty() || !file_names) && (!file_names || (from.find('/') == std::string::npos && to.find('/') == std::string::npos)))
            out.push_back({from, to});
    }
    fclose(f);
    return out;
}
}  // namespace

std::vector<std::pair<std::string, std::string>> renames(const std::string &mod_dir)
{
    return ini_pairs(mod_dir, "Renames");
}

std::vector<std::pair<std::string, std::string>> sources(const std::string &mod_dir)
{
    return ini_pairs(mod_dir, "Sources");
}

std::vector<std::pair<std::string, std::string>> strings(const std::string &mod_dir)
{
    return ini_pairs(mod_dir, "Strings", false);
}

bool skips_startup(const std::string &mod_dir)
{
    for (const auto &kv : ini_pairs(mod_dir, "Mod", false)) {
        if (strcasecmp(kv.first.c_str(), "SkipStartup") != 0) continue;
        std::string v = kv.second;
        for (char &c : v) c = (char)tolower((unsigned char)c);
        return v == "yes" || v == "true" || v == "1";
    }
    return false;
}

bool needs_ares(const std::string &mod_dir)
{
    std::string ini;
    bool files = false;
    if (DIR *d = opendir(mod_dir.c_str())) {
        while (struct dirent *e = readdir(d)) {
            if (!strcasecmp(e->d_name, "mod.ini")) ini = mod_dir + "/" + e->d_name;
            if (!strcasecmp(e->d_name, "Ares.dll") || !strcasecmp(e->d_name, "Syringe.exe")) files = true;
        }
        closedir(d);
    }
    if (files) return true;
    FILE *f = ini.empty() ? nullptr : fopen(ini.c_str(), "r");
    if (!f) return false;
    char line[1024];
    bool in_mod = false, ares = false;
    while (fgets(line, sizeof line, f)) {
        std::string l = trim(line);
        if (l.empty() || l[0] == ';' || l[0] == '#') continue;
        if (l[0] == '[') { in_mod = !strcasecmp(l.c_str(), "[Mod]"); continue; }
        size_t eq = l.find('=');
        if (!in_mod || eq == std::string::npos) continue;
        std::string key = trim(l.substr(0, eq)), value = trim(l.substr(eq + 1));
        for (char &c : value) c = (char)tolower((unsigned char)c);
        if (!strcasecmp(key.c_str(), "Requires") && value.find("ares") != std::string::npos) ares = true;
        if (!strcasecmp(key.c_str(), "Ares") && (value == "yes" || value == "true" || value == "1")) ares = true;
    }
    fclose(f);
    return ares;
}

bool manifest(const std::string &mod_dir, std::string *name, std::string *description)
{
    std::string path;
    if (DIR *d = opendir(mod_dir.c_str())) {
        while (struct dirent *e = readdir(d))
            if (!strcasecmp(e->d_name, "mod.ini")) { path = mod_dir + "/" + e->d_name; break; }
        closedir(d);
    }
    FILE *f = path.empty() ? nullptr : fopen(path.c_str(), "r");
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

char game(const std::string &mod_dir)
{
    for (const auto &kv : ini_pairs(mod_dir, "Mod", false)) {
        if (strcasecmp(kv.first.c_str(), "Game") != 0) continue;
        std::string v = kv.second;
        for (char &ch : v) ch = (char)tolower((unsigned char)ch);
        if (v == "yr" || v == "yuri" || v == "yuri's revenge" || v == "ra2md" || v == "ra2yr") return 'y';
        if (v == "ra2" || v == "redalert2" || v == "red alert 2") return 'r';
    }
    bool yr = false, ra2 = false;
    if (DIR *d = opendir(mod_dir.c_str())) {
        while (struct dirent *e = readdir(d)) {
            std::string n = e->d_name;
            for (char &ch : n) ch = (char)tolower((unsigned char)ch);
            auto ends = [&](const char *x) { size_t k = strlen(x); return n.size() >= k && n.compare(n.size() - k, k, x) == 0; };
            if (n == "gamemd.exe" || n == "ares.dll" || n == "syringe.exe" || n.rfind("ra2md.", 0) == 0 ||
                ends("md.ini") || ends("md.mix") || n.rfind("expandmd", 0) == 0)
                yr = true;
            else if (n == "game.exe" || n == "ra2.mix" || n == "ra2.ini" || n == "rules.ini" || n == "art.ini" ||
                     n == "ai.ini" || (n.size() == 12 && n.rfind("expand", 0) == 0 && isdigit((unsigned char)n[6]) &&
                                       isdigit((unsigned char)n[7]) && ends(".mix")))   // expandNN.mix, not expandmo95.mix
                ra2 = true;
        }
        closedir(d);
    }
    // mod.ini: made for Ares (Yuri's Revenge only), or renaming Yuri's Revenge's own files (Mental Omega's
    // RULESMD.INI=RULESMO.INI; its folder has neither gamemd.exe nor, copied without its Windows files, Ares.dll).
    if (!yr && needs_ares(mod_dir)) yr = true;
    if (!yr)
        for (const auto &kv : ini_pairs(mod_dir, "Renames", false)) {
            std::string k = kv.first;
            for (char &ch : k) ch = (char)tolower((unsigned char)ch);
            if (k.find("md.") != std::string::npos || k.find("md##") != std::string::npos) { yr = true; break; }
        }
    return yr ? 'y' : ra2 ? 'r' : 0;
}

}  // namespace mods
