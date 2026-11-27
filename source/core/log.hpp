#pragma once

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

// Tiered, bounded logger for DeadOps.
//
// Release builds keep ERROR/WARN/INFO in /data/DeadOps/log.txt and retain
// DEBUG/TRACE in a small ring buffer that is written out on a fatal path or
// when the user asks for a bug report. Debug builds write every level as it
// happens. Nothing here ever allocates from the game heap or recurses back
// into another logger.

namespace deadops
{
	namespace log
	{
		enum class Level
		{
			Error = 0,
			Warn,
			Info,
			Debug,
			Trace,
		};

#if defined(_DEBUG)
		constexpr bool kVerboseBuild = true;
#else
		constexpr bool kVerboseBuild = false;
#endif

		// Truncate log.txt, write the one-line build stamp, and prepare state.
		// Safe to call more than once; the second call is a no-op.
		void init();

		// Core sinks. writeLoc() appends the calling file/line as context and is
		// what the DO_* macros use.
		void writev(Level lvl, const char* tag, const char* fmt, va_list va);
		void write(Level lvl, const char* tag, const char* fmt, ...);
		void writeLoc(Level lvl, const char* tag, const char* file, int line,
			const char* fmt, ...);

		// debug.txt can turn verbose logging on at runtime in a release build.
		void setVerbose(bool on);
		bool isVerbose();

		// One-line stamp: version, git commit, configuration, timestamp, hash.
		void writeBuildStamp();
		const char* buildStamp();

		// Last error per subsystem (bounded, no allocation).
		void setLastError(const char* subsystem, const char* fmt, ...);
		void clearLastError(const char* subsystem);
		bool lastError(const char* subsystem, char* out, size_t cap);
		size_t lastErrorsToText(char* out, size_t cap);

		// Recent events ring (bounded).
		size_t recentToText(char* out, size_t cap);
		void dumpRecent();

		// /data/DeadOps/bugreport.txt. Returns true only when the file was
		// fully written. Also dumps the recent ring to log.txt.
		bool writeBugReport();

		// Log at ERROR, then dump the ring and write a bug report.
		void fatal(const char* tag, const char* fmt, ...);

		// Context captured at runtime for the bug report.
		void setContext(const char* game, const char* titleId,
			uint64_t moduleBase, uint64_t moduleSize, const char* sprxPath);
		void addScriptPath(const char* path);
		void clearScripts();
	}
}

// Short macros so failure paths read cleanly. Tag is a subsystem name such as
// "overlay", "config", "detour", "goldhen" - never a format string.
#define DO_ERR(tag, ...)   ::deadops::log::writeLoc(::deadops::log::Level::Error,   tag, __FILE__, __LINE__, __VA_ARGS__)
#define DO_WARN(tag, ...)  ::deadops::log::writeLoc(::deadops::log::Level::Warn,    tag, __FILE__, __LINE__, __VA_ARGS__)
#define DO_INFO(tag, ...)  ::deadops::log::writeLoc(::deadops::log::Level::Info,    tag, __FILE__, __LINE__, __VA_ARGS__)
#define DO_DBG(tag, ...)   ::deadops::log::writeLoc(::deadops::log::Level::Debug,   tag, __FILE__, __LINE__, __VA_ARGS__)
#define DO_TRACE(tag, ...) ::deadops::log::writeLoc(::deadops::log::Level::Trace,   tag, __FILE__, __LINE__, __VA_ARGS__)
#define DO_FATAL(tag, ...) ::deadops::log::fatal(tag, __VA_ARGS__)
