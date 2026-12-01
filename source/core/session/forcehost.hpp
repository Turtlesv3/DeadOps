#pragma once

// BO2 force-host, ported from the verified BelgiumModz donor.
// All heavy work (base/module scan + dvar search) runs on a dedicated worker;
// the menu only posts toggle requests.

namespace forcehost {

void init();
void shutdown();

// Request an enable/disable toggle. Processed asynchronously on the worker.
void requestToggle();

bool active();
bool working();

// Short status for the SESSION row: WORKING, ON, OFF or ERR n.
const char* status();

// True only for BO2 MP/ZM, the modes supported by the donor patch tables.
bool supported();

} // namespace forcehost
