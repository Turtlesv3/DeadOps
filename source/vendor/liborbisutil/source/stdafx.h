// liborbisutil precompiled header
// Include this file first in all .cpp files
#pragma once

// ============================================================================
// C Standard Library
// ============================================================================
#include <stdio.h>
#include <cstdint>
#include <csetjmp>

// ============================================================================
// C++ Standard Library
// ============================================================================
#include <string>
#include <vector>
#include <algorithm>
#include <sstream>
#include <iostream>
#include <memory>
#include <functional>

// Threading
#include <mutex>
#include <thread>
#include <atomic>
#include <future>
#include <condition_variable>
#include <queue>

// Containers
#include <set>
#include <unordered_map>

// ============================================================================
// PlayStation 4 SDK Headers
// ============================================================================
#include <kernel.h>
#include <KernelExt.h>
#include <libsysmodule.h>

#include <gnmx.h>

#include <pad.h>

#include <net.h>
#include <libhttp.h>
#include <rtcExt.h>

// ============================================================================
// Third-party Libraries
// ============================================================================
#include <fmt/core.h>
#include <fmt/format.h>
#include <fmt/os.h>

#include <minhook.h>

// ============================================================================
// Library Linkage
// ============================================================================
