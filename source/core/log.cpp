#include "log.hpp"
#include "build_info.hpp"
#include "config.hpp"
#include "utilities.hpp"

#include <kernel.h>

#include <atomic>
#include <mutex>
#include <stdio.h>
#include <string.h>

namespace deadops
{
	namespace log
	{
		namespace
		{
			constexpr const char* kLogPath = "/data/DeadOps/log.txt";
			constexpr const char* kReportPath = "/data/DeadOps/bugreport.txt";
			constexpr size_t kMaxLogBytes = 256u * 1024u;
			constexpr size_t kRingCap = 64;
			constexpr size_t kErrorCap = 24;
			constexpr size_t kScriptCap = 64;
			constexpr size_t kMsgCap = 384;
			constexpr size_t kLineCap = 1024;

			struct RingEntry
			{
				uint64_t timeUs;
				uint32_t threadId;
				Level level;
				char tag[24];
				char text[kMsgCap];
			};

			struct ErrorEntry
			{
				char subsystem[24];
				char text[kMsgCap];
			};

			std::mutex g_lock;
			std::atomic<bool> g_verbose{false};
			std::atomic<bool> g_ready{false};
			size_t g_bytesWritten = 0;
			char g_stamp[256] = {0};

			RingEntry g_ring[kRingCap];
			size_t g_ringNext = 0;

			ErrorEntry g_errors[kErrorCap];
			size_t g_errorCount = 0;

			char g_game[48] = {0};
			char g_titleId[32] = {0};
			char g_sprxPath[128] = "/data/DeadOps/DeadOps.sprx";
			uint64_t g_moduleBase = 0;
			uint64_t g_moduleSize = 0;

			char g_scripts[kScriptCap][256];
			size_t g_scriptCount = 0;

			const char* levelName(Level lvl)
			{
				switch (lvl)
				{
				case Level::Error: return "ERROR";
				case Level::Warn:  return "WARN ";
				case Level::Info:  return "INFO ";
				case Level::Debug: return "DEBUG";
				case Level::Trace: return "TRACE";
				default:           return "?????";
				}
			}

			const char* fileName(const char* path)
			{
				if (!path) return "?";
				const char* a = strrchr(path, '\\');
				const char* b = strrchr(path, '/');
				const char* p = a > b ? a : b;
				return p ? p + 1 : path;
			}

			// Bounded printf into a caller buffer. Never returns a negative length.
			void append(char* buf, size_t cap, size_t& used, const char* fmt, ...)
			{
				if (!buf || cap == 0 || !fmt) return;
				if (used >= cap - 1) return;
				va_list va;
				va_start(va, fmt);
				int n = vsnprintf(buf + used, cap - used, fmt, va);
				va_end(va);
				if (n < 0) { buf[used] = '\0'; return; }
				used += ((size_t)n < cap - used - 1) ? (size_t)n : cap - used - 1;
				buf[used] = '\0';
			}

			// Caller holds g_lock. No other logger is called from here.
			bool writeFileLocked(const char* path, const char* data, size_t len, bool truncate)
			{
				if (!path || !data || len == 0) return false;
				int flags = SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT |
					(truncate ? SCE_KERNEL_O_TRUNC : SCE_KERNEL_O_APPEND);
				int fd = sceKernelOpen(path, flags, 0777);
				if (fd < 0) return false;

				size_t off = 0;
				bool ok = true;
				while (off < len)
				{
					int n = sceKernelWrite(fd, data + off, len - off);
					if (n <= 0) { ok = false; break; }
					off += (size_t)n;
				}
				sceKernelClose(fd);
				return ok;
			}

			// Caller holds g_lock. Rotates by truncating once the cap is passed;
			// no rename, no unbounded growth, silent on any file error.
			void writeLogLocked(const char* line, size_t len)
			{
				bool rotate = g_bytesWritten + len > kMaxLogBytes;
				if (!rotate)
				{
					if (writeFileLocked(kLogPath, line, len, false))
						g_bytesWritten += len;
					return;
				}

				static const char kRotated[] = "--- log rotated (size cap reached) ---\n";
				char buf[kLineCap + sizeof(kRotated)];
				size_t used = 0;
				append(buf, sizeof(buf), used, "%s", kRotated);
				if (len <= sizeof(buf) - used - 1)
				{
					memcpy(buf + used, line, len);
					used += len;
					buf[used] = '\0';
				}
				if (writeFileLocked(kLogPath, buf, used, true))
					g_bytesWritten = used;
			}

			// Cheap fingerprint of the loaded module: hash a small, verified
			// readable slice of our own code. Stable for a given built SPRX.
			uint32_t sampledModuleHash()
			{
				uintptr_t p = (uintptr_t)(void*)&sampledModuleHash;
				SceKernelVirtualQueryInfo info;
				if (sceKernelVirtualQuery((void*)p, 0, &info, sizeof(info)) < 0)
					return 0;
				if (!(info.protection & 1)) return 0;
				uintptr_t start = (uintptr_t)info.start;
				uintptr_t end = (uintptr_t)info.end;
				if (end <= p || p < start) return 0;
				size_t n = 256;
				if (p + n > end) n = (size_t)(end - p);
				if (n < 16) return 0;
				return adler32((const uint8_t*)p, n);
			}

			void buildStampLocked()
			{
				snprintf(g_stamp, sizeof(g_stamp),
					"DeadOps %s | git %s | %s | %s | sprx %08X",
					DEADOPS_VERSION, DEADOPS_GIT_COMMIT,
#if defined(_DEBUG)
					"Debug",
#else
					"Release",
#endif
					DEADOPS_BUILD_DATE, sampledModuleHash());

				char line[320];
				size_t used = 0;
				append(line, sizeof(line), used, "[STAMP] %s\n", g_stamp);
				writeLogLocked(line, used);
			}

			// Human-readable elapsed time: H:MM:SS.mmm instead of a raw
			// microsecond counter padded to six digits.
			void formatElapsed(uint64_t us, char* out, size_t cap)
			{
				const uint64_t totalMs = us / 1000ULL;
				const uint64_t hours = totalMs / 3600000ULL;
				const uint64_t mins = (totalMs / 60000ULL) % 60ULL;
				const uint64_t secs = (totalMs / 1000ULL) % 60ULL;
				const uint64_t ms = totalMs % 1000ULL;
				snprintf(out, cap, "%llu:%02llu:%02llu.%03llu",
					(unsigned long long)hours, (unsigned long long)mins,
					(unsigned long long)secs, (unsigned long long)ms);
			}

			void formatEntry(char* out, size_t cap, const RingEntry& e)
			{
				char elapsed[32];
				formatElapsed(e.timeUs, elapsed, sizeof(elapsed));
				snprintf(out, cap, "[+%s][tid=%04X][%s][%s] %s\n",
					elapsed, e.threadId & 0xFFFFu, levelName(e.level), e.tag, e.text);
			}

			void recentToTextLocked(char* out, size_t cap)
			{
				if (!out || cap == 0) return;
				out[0] = '\0';
				if (g_ringNext == 0) return;

				size_t used = 0;
				size_t count = g_ringNext < kRingCap ? g_ringNext : kRingCap;
				for (size_t i = 0; i < count; ++i)
				{
					size_t idx = (g_ringNext - count + i) % kRingCap;
					char line[kLineCap];
					formatEntry(line, sizeof(line), g_ring[idx]);
					append(out, cap, used, "%s", line);
				}
			}

			void lastErrorsToTextLocked(char* out, size_t cap)
			{
				if (!out || cap == 0) return;
				out[0] = '\0';
				size_t used = 0;
				bool any = false;
				for (size_t i = 0; i < g_errorCount; ++i)
				{
					const ErrorEntry& e = g_errors[i];
					if (!e.subsystem[0]) continue;
					append(out, cap, used, "[%s] %s\n", e.subsystem, e.text);
					any = true;
				}
				if (!any) append(out, cap, used, "(none)\n");
			}

			void setLastErrorLocked(const char* subsystem, const char* text)
			{
				if (!subsystem || !text) return;
				for (size_t i = 0; i < g_errorCount; ++i)
				{
					if (!strncmp(g_errors[i].subsystem, subsystem, sizeof(g_errors[i].subsystem)))
					{
						snprintf(g_errors[i].text, sizeof(g_errors[i].text), "%s", text);
						return;
					}
				}
				if (g_errorCount >= kErrorCap) return;
				ErrorEntry& e = g_errors[g_errorCount++];
				snprintf(e.subsystem, sizeof(e.subsystem), "%s", subsystem);
				snprintf(e.text, sizeof(e.text), "%s", text);
			}

			void sanitizeValue(const char* value, char* out, size_t cap)
			{
				if (!value || cap == 0) { if (cap) out[0] = '\0'; return; }
				if (value[0] == '/' && strncmp(value, "/data/DeadOps", 13) != 0)
				{
					snprintf(out, cap, "<path omitted>");
					return;
				}
				size_t n = 0;
				for (const char* p = value; *p && n + 1 < cap; ++p)
				{
					unsigned char c = (unsigned char)*p;
					out[n++] = (c < 32 || c == '=' || c == '\r' || c == '\n') ? '_' : (char)c;
				}
				out[n] = '\0';
			}
		}

		void init()
		{
			std::lock_guard<std::mutex> lock(g_lock);
			if (g_ready.load(std::memory_order_acquire)) return;
			g_ready.store(true, std::memory_order_release);
			g_bytesWritten = 0;
			g_ringNext = 0;
			g_errorCount = 0;
			g_scriptCount = 0;

			// Fresh log every launch: user-facing bug reports describe this run.
			int fd = sceKernelOpen(kLogPath, SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT |
				SCE_KERNEL_O_TRUNC, 0777);
			if (fd >= 0) sceKernelClose(fd);
			buildStampLocked();
		}

		void writev(Level lvl, const char* tag, const char* fmt, va_list va)
		{
			char body[kMsgCap];
			vsnprintf(body, sizeof(body), fmt ? fmt : "", va);
			body[sizeof(body) - 1] = '\0';

			uint64_t now = sceKernelGetProcessTime();
			uint32_t tid = (uint32_t)(uintptr_t)scePthreadSelf() & 0xFFFFu;
			const char* safeTag = tag ? tag : "core";

			{
				std::lock_guard<std::mutex> lock(g_lock);
				RingEntry& e = g_ring[g_ringNext++ % kRingCap];
				e.timeUs = now;
				e.threadId = tid;
				e.level = lvl;
				snprintf(e.tag, sizeof(e.tag), "%s", safeTag);
				snprintf(e.text, sizeof(e.text), "%s", body);
				if (lvl == Level::Error) setLastErrorLocked(safeTag, body);
			}

			const bool immediate = (lvl <= Level::Info) || kVerboseBuild ||
				g_verbose.load(std::memory_order_acquire);
			if (!immediate) return;

			char line[kLineCap];
			size_t used = 0;
			char elapsed[32];
			formatElapsed(now, elapsed, sizeof(elapsed));
			append(line, sizeof(line), used, "[+%s][tid=%04X][%s][%s] %s\n",
				elapsed, tid, levelName(lvl), safeTag, body);
			if (used == 0) return;

			std::lock_guard<std::mutex> lock(g_lock);
			writeLogLocked(line, used);
		}

		void write(Level lvl, const char* tag, const char* fmt, ...)
		{
			va_list va;
			va_start(va, fmt);
			writev(lvl, tag, fmt, va);
			va_end(va);
		}

		void writeLoc(Level lvl, const char* tag, const char* file, int line,
			const char* fmt, ...)
		{
			char body[768];
			va_list va;
			va_start(va, fmt);
			vsnprintf(body, sizeof(body), fmt ? fmt : "", va);
			va_end(va);
			body[sizeof(body) - 1] = '\0';

			char full[832];
			snprintf(full, sizeof(full), "%s (%s:%d)", body, fileName(file), line);
			write(lvl, tag, "%s", full);
		}

		void setVerbose(bool on) { g_verbose.store(on, std::memory_order_release); }
		bool isVerbose() { return kVerboseBuild || g_verbose.load(std::memory_order_acquire); }

		void writeBuildStamp()
		{
			std::lock_guard<std::mutex> lock(g_lock);
			buildStampLocked();
		}

		const char* buildStamp() { return g_stamp; }

		void setLastError(const char* subsystem, const char* fmt, ...)
		{
			char body[kMsgCap];
			va_list va;
			va_start(va, fmt);
			vsnprintf(body, sizeof(body), fmt ? fmt : "", va);
			va_end(va);
			std::lock_guard<std::mutex> lock(g_lock);
			setLastErrorLocked(subsystem, body);
		}

		void clearLastError(const char* subsystem)
		{
			if (!subsystem) return;
			std::lock_guard<std::mutex> lock(g_lock);
			for (size_t i = 0; i < g_errorCount; ++i)
			{
				if (!strncmp(g_errors[i].subsystem, subsystem, sizeof(g_errors[i].subsystem)))
				{
					g_errors[i].subsystem[0] = '\0';
					g_errors[i].text[0] = '\0';
					return;
				}
			}
		}

		bool lastError(const char* subsystem, char* out, size_t cap)
		{
			if (!subsystem || !out || cap == 0) return false;
			std::lock_guard<std::mutex> lock(g_lock);
			for (size_t i = 0; i < g_errorCount; ++i)
			{
				if (g_errors[i].subsystem[0] &&
					!strncmp(g_errors[i].subsystem, subsystem, sizeof(g_errors[i].subsystem)))
				{
					snprintf(out, cap, "%s", g_errors[i].text);
					return true;
				}
			}
			out[0] = '\0';
			return false;
		}

		size_t lastErrorsToText(char* out, size_t cap)
		{
			if (!out || cap == 0) return 0;
			std::lock_guard<std::mutex> lock(g_lock);
			lastErrorsToTextLocked(out, cap);
			return strlen(out);
		}

		size_t recentToText(char* out, size_t cap)
		{
			if (!out || cap == 0) return 0;
			std::lock_guard<std::mutex> lock(g_lock);
			recentToTextLocked(out, cap);
			return strlen(out);
		}

		void dumpRecent()
		{
			static char recent[kLineCap * kRingCap];
			{
				std::lock_guard<std::mutex> lock(g_lock);
				recentToTextLocked(recent, sizeof(recent));
				if (!recent[0]) return;
				char header[128];
				size_t used = 0;
				append(header, sizeof(header), used, "--- last events ---\n");
				writeLogLocked(header, used);
				writeLogLocked(recent, strlen(recent));
			}
		}

		void setContext(const char* game, const char* titleId,
			uint64_t moduleBase, uint64_t moduleSize, const char* sprxPath)
		{
			std::lock_guard<std::mutex> lock(g_lock);
			snprintf(g_game, sizeof(g_game), "%s", game ? game : "unknown");
			snprintf(g_titleId, sizeof(g_titleId), "%s", titleId ? titleId : "unknown");
			g_moduleBase = moduleBase;
			g_moduleSize = moduleSize;
			if (sprxPath && sprxPath[0])
				snprintf(g_sprxPath, sizeof(g_sprxPath), "%s", sprxPath);
		}

		void addScriptPath(const char* path)
		{
			if (!path || !path[0]) return;
			std::lock_guard<std::mutex> lock(g_lock);
			for (size_t i = 0; i < g_scriptCount; ++i)
				if (!strcmp(g_scripts[i], path)) return;
			if (g_scriptCount >= kScriptCap) return;
			char* dst = g_scripts[g_scriptCount++];
			if (!strncmp(path, "/data/DeadOps", 13))
				snprintf(dst, 256, "%s", path);
			else
				snprintf(dst, 256, "<external path omitted>");
		}

		void clearScripts()
		{
			std::lock_guard<std::mutex> lock(g_lock);
			g_scriptCount = 0;
		}

		bool writeBugReport()
		{
			static char report[24576];
			static char cfg[4096];
			static char recent[kLineCap * kRingCap];
			static char errors[8192];

			// Gather caller-owned data before taking the log lock: config::str()
			// takes its own lock and must never be called while holding ours.
			size_t cfgUsed = 0;
			cfg[0] = '\0';
			static const char* const kKeys[][2] = {
				{"general", "debug"}, {"general", "dump_gsc"},
				{"overlay", "enabled"}, {"overlay", "font_size"},
				{"overlay", "fov"}, {"overlay", "fov_lock"},
				{"overlay", "width"}, {"overlay", "height"},
				{"overlay", "pos_x"}, {"overlay", "pos_y"},
				{"overlay", "font_face"}, {"overlay", "info_overlay"},
				{"overlay", "info_ip"},
				{"overlay", "opacity"},
				{"overlay", "open_bind"},
				{"overlay", "allow_analog"}, {"overlay", "modern_menu"},
				{"overlay", "repeat_delay_ms"}, {"overlay", "repeat_rate_ms"},
				{"overlay", "t7_delay_ms"}, {"overlay", "t9_delay_ms"},
				{"overlay", "t9_render"}, {"overlay", "cbuf_rva"},
				{"gui", "pos_x"}, {"gui", "pos_y"},
				{"gui", "width"}, {"gui", "padding"},
				{"gui", "header_size"}, {"gui", "option_size"},
				{"gui", "font_body"}, {"gui", "font_title"},
				{"gui", "color_schema"}, {"gui", "color_edited"},
				{"probe", "statprobe"}, {"sprx", "hudelems"},
			};
			for (const auto& kv : kKeys)
			{
				const char* v = config::str(kv[0], kv[1], nullptr);
				if (!v) continue;
				char safe[96];
				sanitizeValue(v, safe, sizeof(safe));
				append(cfg, sizeof(cfg), cfgUsed, "%s.%s=%s\n", kv[0], kv[1], safe);
			}
			if (cfgUsed == 0) append(cfg, sizeof(cfg), cfgUsed, "(no saved settings)\n");

			size_t reportUsed = 0;
			report[0] = '\0';
			{
				std::lock_guard<std::mutex> lock(g_lock);
				recentToTextLocked(recent, sizeof(recent));
				lastErrorsToTextLocked(errors, sizeof(errors));

				if (!g_ready.load(std::memory_order_acquire)) buildStampLocked();

				append(report, sizeof(report), reportUsed, "=== DeadOps bug report ===\n");
				append(report, sizeof(report), reportUsed, "Build: %s\n", g_stamp);
				append(report, sizeof(report), reportUsed, "Log: %s\n", kLogPath);
				append(report, sizeof(report), reportUsed, "\n[detected game]\n");
				append(report, sizeof(report), reportUsed, "game=%s\n", g_game[0] ? g_game : "unknown");
				append(report, sizeof(report), reportUsed, "title_id=%s\n", g_titleId[0] ? g_titleId : "unknown");
				append(report, sizeof(report), reportUsed, "module_base=0x%llX\n", (unsigned long long)g_moduleBase);
				append(report, sizeof(report), reportUsed, "module_size=0x%llX\n", (unsigned long long)g_moduleSize);
				append(report, sizeof(report), reportUsed, "\n[loaded module]\n");
				append(report, sizeof(report), reportUsed, "sprx=%s\n", g_sprxPath);
				append(report, sizeof(report), reportUsed, "\n[configuration - sanitized]\n%s", cfg);
				append(report, sizeof(report), reportUsed, "\n[configured scripts]\n");
				if (g_scriptCount == 0) append(report, sizeof(report), reportUsed, "(none)\n");
				for (size_t i = 0; i < g_scriptCount; ++i)
					append(report, sizeof(report), reportUsed, "%s\n", g_scripts[i]);
				append(report, sizeof(report), reportUsed, "\n[last error per subsystem]\n%s", errors);
				append(report, sizeof(report), reportUsed, "\n[last %d log events]\n%s",
					(int)(g_ringNext < kRingCap ? g_ringNext : kRingCap), recent);
				append(report, sizeof(report), reportUsed, "=== end of report ===\n");

				if (!writeFileLocked(kReportPath, report, reportUsed, true))
					return false;
			}

			write(Level::Info, "report", "bug report written: %s", kReportPath);
			dumpRecent();
			return true;
		}

		void fatal(const char* tag, const char* fmt, ...)
		{
			char body[kMsgCap];
			va_list va;
			va_start(va, fmt);
			vsnprintf(body, sizeof(body), fmt ? fmt : "", va);
			va_end(va);
			write(Level::Error, tag ? tag : "fatal", "%s", body);
			dumpRecent();
			writeBugReport();
		}
	}
}
