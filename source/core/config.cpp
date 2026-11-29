#include "headers.hpp"
#include "config.hpp"
#include "ini.h"

#include <atomic>
#include <mutex>
#include <vector>
#include <string>

namespace config
{
    static constexpr const char* kConfigPath = "/data/DeadOps/deadops.ini";

    struct Entry {
        std::string section;
        std::string key;
        std::string value;
    };

    // Config is reached from the pad hook, the render thread and the init
    // thread. Every public entry point takes this lock; the Internal helpers
    // below are only called with it held.
    static std::mutex g_configLock;
    static std::vector<Entry> g_entries;
    static int64_t g_mtime = 0;
    static bool g_loaded = false;
    static bool g_firstBoot = false;
    static std::atomic<uint64_t> g_revision{0};

    static bool ieq(const std::string& a, const std::string& b) {
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i) {
            char x = a[i], y = b[i];
            if (x >= 'A' && x <= 'Z') x = (char)(x + ('a' - 'A'));
            if (y >= 'A' && y <= 'Z') y = (char)(y + ('a' - 'A'));
            if (x != y) return false;
        }
        return true;
    }

    static void setInternal(const char* section, const char* key, const char* value) {
        if (!section || !key) return;
        for (Entry& e : g_entries) {
            if (ieq(e.section, section) && ieq(e.key, key)) {
                e.value = value ? value : "";
                return;
            }
        }
        Entry e;
        e.section = section;
        e.key = key;
        e.value = value ? value : "";
        g_entries.push_back(e);
    }

    static const Entry* findInternal(const char* section, const char* key) {
        if (!section || !key) return nullptr;
        for (const Entry& e : g_entries)
            if (ieq(e.section, section) && ieq(e.key, key)) return &e;
        return nullptr;
    }

    static void parseBuffer(char* text) {
        std::string section;
        char* cursor = text;
        if ((unsigned char)cursor[0] == 0xEF && (unsigned char)cursor[1] == 0xBB &&
            (unsigned char)cursor[2] == 0xBF) cursor += 3; // UTF-8 BOM before a section
        while (cursor && *cursor) {
            char* line = cursor;
            char* nl = strchr(line, '\n');
            if (nl) { *nl = '\0'; cursor = nl + 1; }
            else cursor = nullptr;

            char* p = line;
            while (*p == ' ' || *p == '\t' || *p == '\r') ++p;
            if (*p == '\0' || *p == '#' || *p == ';') continue;

            if (*p == '[') {
                char* end = strchr(p, ']');
                if (end) {
                    *end = '\0';
                    section = p + 1;
                    iniTrim(&section[0]);
                }
                continue;
            }

            char* eq = strchr(p, '=');
            if (!eq) continue;
            *eq = '\0';
            char* key = p;
            char* value = eq + 1;
            iniTrim(key);
            iniTrim(value);
            char* semi = strchr(value, ';'); // inline comments, same as IniParser
            if (semi) { *semi = '\0'; iniTrim(value); }
            if (!*key) continue;

            // BOM from Windows-created ini files.
            if (strlen(key) >= 3 && (unsigned char)key[0] == 0xEF &&
                (unsigned char)key[1] == 0xBB && (unsigned char)key[2] == 0xBF)
                key += 3;

            setInternal(section.c_str(), key, value);
        }
    }

    static int64_t fileMtime() {
        SceKernelStat st;
        if (sceKernelStat(kConfigPath, &st) != 0) return 0;
        return (int64_t)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
    }

    // Caller holds g_configLock.
    static bool saveUnlocked() {
        static constexpr const char* kTmpPath = "/data/DeadOps/deadops.ini.tmp";
        int fd = sceKernelOpen(kTmpPath,
            SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_TRUNC, 0777);
        if (fd < 0) {
            DO_ERR("config", "cannot open %s for write (rc=%d)", kTmpPath, fd);
            return false;
        }

        auto writeLine = [&](const char* s) -> bool {
            const int len = (int)strlen(s);
            int off = 0;
            while (off < len) {
                int n = sceKernelWrite(fd, s + off, len - off);
                if (n <= 0) {
                    DO_ERR("config", "write to %s failed at offset %d (rc=%d)",
                        kTmpPath, off, n);
                    return false;
                }
                off += n;
            }
            return true;
        };

        std::vector<std::string> sections;
        for (const Entry& e : g_entries) {
            bool found = false;
            for (const std::string& s : sections) if (ieq(s, e.section)) { found = true; break; }
            if (!found && !e.section.empty()) sections.push_back(e.section);
        }

        for (const std::string& sec : sections) {
            std::string header = "[" + sec + "]\n";
            if (!writeLine(header.c_str())) { sceKernelClose(fd); return false; }
            for (const Entry& e : g_entries) {
                if (!ieq(e.section, sec)) continue;
                std::string line = e.key + "=" + e.value + "\n";
                if (!writeLine(line.c_str())) { sceKernelClose(fd); return false; }
            }
            if (!writeLine("\n")) { sceKernelClose(fd); return false; }
        }

        sceKernelClose(fd);
        if (sceKernelRename(kTmpPath, kConfigPath) < 0) {
            DO_ERR("config", "cannot replace %s with %s", kConfigPath, kTmpPath);
            return false;
        }
        g_mtime = fileMtime();
        g_revision.fetch_add(1, std::memory_order_acq_rel);
        return true;
    }

    void init() {
        std::lock_guard<std::mutex> lock(g_configLock);
        if (g_loaded) return;
        g_loaded = true;

        const bool absent = fileMtime() == 0;
        size_t len = 0;
        char* text = readWholeFile(kConfigPath, &len, 512 * 1024);
        if (!text) {
            // Only create the file when it genuinely does not exist. A read
            // failure on an existing file must never O_TRUNC it to empty.
            if (absent) { g_firstBoot = true; saveUnlocked(); }
            else DO_ERR("config", "read failed for %s - keeping defaults", kConfigPath);
        } else {
            parseBuffer(text);
            free(text);
        }

        g_mtime = fileMtime();
        g_revision.fetch_add(1, std::memory_order_acq_rel);
    }

    void reloadIfChanged() {
        // Read and parse under one lock: a save() between fileMtime() and the
        // parse used to be overwritten by the older text we had just read.
        std::lock_guard<std::mutex> lock(g_configLock);
        const int64_t m = fileMtime();
        if (m == 0 || m == g_mtime) return;
        size_t len = 0;
        char* text = readWholeFile(kConfigPath, &len, 512 * 1024);
        if (!text) {
            DO_WARN("config", "reload read failed for %s - keeping live settings", kConfigPath);
            return;
        }
        g_entries.clear();
        parseBuffer(text);
        free(text);
        g_mtime = m;
        g_revision.fetch_add(1, std::memory_order_acq_rel);
        logPrint("[config] ", "reloaded %s (%zu setting(s))", kConfigPath, g_entries.size());
    }

    bool firstBoot() { return g_firstBoot; }

    uint64_t revision() { return g_revision.load(std::memory_order_acquire); }

    // Copied into a per-thread buffer while under the lock so the returned
    // pointer stays valid even if another thread reloads the file. Valid until
    // the next config::str() call on this thread.
    const char* str(const char* section, const char* key, const char* def) {
        static thread_local char buf[512];
        std::lock_guard<std::mutex> lock(g_configLock);
        const Entry* e = findInternal(section, key);
        if (!e) return def;
        snprintf(buf, sizeof(buf), "%s", e->value.c_str());
        return buf;
    }

    int integer(const char* section, const char* key, int def) {
        const char* v = str(section, key, nullptr);
        if (!v || !*v) return def;
        char* end = nullptr;
        long n = strtol(v, &end, 10); // decimal only; leading zeros are not octal
        return end && *end ? def : (int)n;
    }

    bool boolean(const char* section, const char* key, bool def) {
        const char* v = str(section, key, nullptr);
        if (!v || !*v) return def;
        return !strcmp(v, "1") || !strcasecmp(v, "true") || !strcasecmp(v, "yes") || !strcasecmp(v, "on");
    }

    float real(const char* section, const char* key, float def) {
        const char* v = str(section, key, nullptr);
        if (!v || !*v) return def;
        char* end = nullptr;
        float f = strtof(v, &end);
        return end && *end ? def : f;
    }

    uint64_t hex(const char* section, const char* key, uint64_t def) {
        const char* v = str(section, key, nullptr);
        if (!v || !*v) return def;
        char* end = nullptr;
        unsigned long long n = strtoull(v, &end, 0);
        return end && *end ? def : (uint64_t)n;
    }

    bool save() {
        std::lock_guard<std::mutex> lock(g_configLock);
        return saveUnlocked();
    }

    void set(const char* section, const char* key, const char* value) {
        std::lock_guard<std::mutex> lock(g_configLock);
        setInternal(section, key, value);
    }

}
