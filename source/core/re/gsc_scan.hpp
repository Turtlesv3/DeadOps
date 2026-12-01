#pragma once

#include "../app/definitions.hpp"

// Dump one already-loaded parse tree to /data/DeadOps/dump.
void dumpGscAsset(const char* name, scriptParseTree* tree);

// Start a cancellable full-memory GSC blob scan (single instance).
void dumpAllGscMemory();

// Cancel and join the scanner. Called from stop_thread before teardown.
void stopDumpThread();
