#pragma once

#include <stdint.h>

// One authoritative config file: /data/DeadOps/deadops.ini.
namespace config
{
    // Load the unified file, creating it on first boot. Safe to call more than once.
    void init();

    // Pick up edits made on the console without a plugin reload.
    void reloadIfChanged();

    // True only for the first boot of an absent config; main uses it to
    // write the full default file once runtime defaults are live.
    bool firstBoot();

    // Increments whenever the config is loaded or re-read from disk. Consumers
    // use this to re-apply live settings (overlay layout, fonts, etc.).
    uint64_t revision();

    const char* str(const char* section, const char* key, const char* def);
    int         integer(const char* section, const char* key, int def);
    bool        boolean(const char* section, const char* key, bool def);
    float       real(const char* section, const char* key, float def);
    uint64_t    hex(const char* section, const char* key, uint64_t def);

    // Update an in-memory value. Call save() once after a batch of edits.
    void set(const char* section, const char* key, const char* value);
    bool save();

}
