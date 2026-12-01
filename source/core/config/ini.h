#pragma once

#include <cstddef>

// Minimal INI-style config parser for the on-console .ini/.conf files.
// Splits each line on '=', strips ';' comments and surrounding whitespace,
// and skips blank lines / lines starting with '#' or '/'.
//
// The parser owns the buffer (freed in the destructor) and NUL-terminates
// key/value pairs in place, so returned pointers are valid until the next
// call to next() or destruction.
class IniParser {
public:
    // Takes ownership of `buffer` (allocated with malloc / readWholeFile).
    explicit IniParser(char* buffer);
    ~IniParser();

    IniParser(const IniParser&) = delete;
    IniParser& operator=(const IniParser&) = delete;

    // Returns true and fills key/value for the next key=value line.
    bool next(const char** key, const char** value);

private:
    char* m_buffer;
    char* m_cursor;
};

// Trim leading/trailing whitespace in place.
void iniTrim(char* s);
