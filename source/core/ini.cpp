#include "ini.h"
#include <cstdlib>
#include <cstring>

void iniTrim(char* s) {
    if (!s) return;
    char* start = s;
    while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n') ++start;
    if (start != s) memmove(s, start, strlen(start) + 1);
    char* e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) {
        --e;
        *e = '\0';
    }
}

IniParser::IniParser(char* buffer) : m_buffer(buffer), m_cursor(buffer) {}

IniParser::~IniParser() {
    free(m_buffer);
}

bool IniParser::next(const char** key, const char** value) {
    while (m_cursor && *m_cursor) {
        char* line = m_cursor;
        char* nl = strchr(line, '\n');
        if (nl) { *nl = '\0'; m_cursor = nl + 1; }
        else { m_cursor = nullptr; }

        // Strip ';' comment.
        char* semi = strchr(line, ';');
        if (semi) *semi = '\0';

        iniTrim(line);
        if (line[0] == '\0' || line[0] == '#' || line[0] == '/') continue;

        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';

        char* k = line;
        char* v = eq + 1;
        iniTrim(k);
        iniTrim(v);

        *key = k;
        *value = v;
        return true;
    }
    return false;
}
