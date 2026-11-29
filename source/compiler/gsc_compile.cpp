#include "stdinc.hpp"
#include "t6/t6.hpp"

#include "gsc_compile.hpp"

#include <cstdlib>
#include <new>
#include <mutex>
#include <cstring>

namespace {
std::mutex g_compileLock;
std::vector<std::uint8_t> g_out;
// Error text is per-thread: a compile on another thread must never replace
// the message this caller is about to read.
thread_local std::string t_error;

std::unique_ptr<xsk::arc::t6::context> g_ctx;

auto ensure_context() -> xsk::arc::t6::context&
{
    if (!g_ctx)
    {
        g_ctx = std::make_unique<xsk::arc::t6::context>(xsk::arc::t6::platform::ps4);

        g_ctx->init(xsk::arc::build::prod, [](std::string const& file) -> std::vector<std::uint8_t> {
            throw std::runtime_error("cannot read '" + file + "': no scripts on disk");
        });
    }

    return *g_ctx;
}
}

extern "C" const void* GSC_CompileT6(const char* name, const void* src, size_t srcLen, size_t* outLen)
{
    t_error.clear();

    if (outLen)
        *outLen = 0;

    if (!name || !src)
    {
        t_error = "no source given";
        return nullptr;
    }

    // The compiler context and output vector are shared process-wide. The
    // asset detour and the UI eager-validation path call this concurrently.
    std::lock_guard<std::mutex> guard(g_compileLock);

    const char* stage = "setup";
    try
    {
        // Each parse leaves AST nodes and assembly state in the shared context.
        // Reset it periodically so a long validation pass cannot exhaust the
        // game's heap. Eight is small enough to bound growth, large enough to
        // avoid churning a context per file.
        static int sinceReset = 0;
        if (g_ctx && ++sinceReset >= 8)
        {
            g_ctx->cleanup();
            g_ctx.reset();
            g_out.clear();
            g_out.shrink_to_fit();
            sinceReset = 0;
        }

        auto& ctx = ensure_context();

        auto const* bytes = static_cast<std::uint8_t const*>(src);
        stage = "source copy";
        auto data = std::vector<std::uint8_t>{ bytes, bytes + srcLen };

        auto path = std::string{ name };

        stage = "parse/AST";
        ctx.compiler().compile(path, data);
        stage = "assembly output";
        auto assembly = ctx.compiler().output();
        stage = "assemble";
        ctx.assembler().assemble(path, assembly);

        stage = "script output";
        g_out = ctx.assembler().output();

        if (g_out.empty())
        {
            t_error = "compiler produced nothing";
            return nullptr;
        }

        // Hand the caller its own copy. Returning g_out.data() would let a
        // later compile overwrite the bytes before the caller copies them.
        void* result = std::malloc(g_out.size());
        if (!result)
        {
            t_error = "out of memory";
            return nullptr;
        }
        std::memcpy(result, g_out.data(), g_out.size());

        if (outLen)
            *outLen = g_out.size();

        return result;
    }
    catch (std::bad_alloc const&)
    {
        t_error = std::string("bad allocation during ") + stage;
    }
    catch (std::exception const& e)
    {
        t_error = e.what();
    }
    catch (...)
    {
        t_error = "unknown compiler failure";
    }

    return nullptr;
}

extern "C" void GSC_CompileFree(void* p)
{
    std::free(p);
}

extern "C" const char* GSC_CompileError(void)
{
    return t_error.c_str();
}

extern "C" void GSC_CompileShutdown(void)
{
    std::lock_guard<std::mutex> guard(g_compileLock);
    g_ctx.reset();
    g_out.clear();
    g_out.shrink_to_fit();
    t_error.clear();
}
