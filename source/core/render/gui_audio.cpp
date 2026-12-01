#include "gui_audio.hpp"
#include "../app/menu.hpp"
#include "../app/thread_util.hpp"
#include "../ui/options.hpp"
#include "../app/embedded_assets.hpp"
#include "../log/log.hpp"

#include <liborbisrender.h>
#include <ime_dialog.h>
#include <libsysmodule.h>
#include <user_service.h>
#include <liborbisutil.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <memory>

#define OVL_LOG(fmt, ...) DO_INFO("overlay", fmt, ##__VA_ARGS__)
#define OVL_WARN(fmt, ...) DO_WARN("overlay", fmt, ##__VA_ARGS__)

// ---- Menu audio backend: real UI sounds -----------------------------------
static liborbisutil::audio::player g_menuAudio;
static std::atomic<bool> g_menuAudioReady{false};
static std::shared_ptr<liborbisutil::audio::track> g_sfxSelect;
static std::shared_ptr<liborbisutil::audio::track> g_sfxBack;
static std::shared_ptr<liborbisutil::audio::track> g_sfxNav;
static std::shared_ptr<liborbisutil::audio::track> g_sfxUpDown;
static std::shared_ptr<liborbisutil::audio::track> g_sfxOpen;
static std::shared_ptr<liborbisutil::audio::track> g_sfxClose;

// Native PS4 on-screen keyboard on its own worker. The request API never
// blocks; the render thread polls completion from imgm::draw().
namespace {
ScePthread g_imeThread{};
std::atomic<bool> g_imeBusy{false};
std::atomic<bool> g_imeCancel{false};
std::atomic<int> g_imeResult{0}; // 0 waiting, 1 accepted, 2 failed
double g_imeValue = 0.0;
double g_imeMin = 0.0;
double g_imeMax = 0.0;
double g_imeInitial = 0.0;
wchar_t g_imeBuffer[64];
std::function<void(double)> g_imeApply;
}

static void* imeThread(void*) {
    auto finish = [](int code) {
        g_imeResult.store(code, std::memory_order_release);
        g_imeBusy.store(false, std::memory_order_release);
    };

    swprintf(g_imeBuffer, 64, L"%.6g", g_imeInitial);
    if (sceSysmoduleLoadModule(SCE_SYSMODULE_IME_DIALOG) < 0 &&
        sceSysmoduleIsLoaded(SCE_SYSMODULE_IME_DIALOG) != SCE_SYSMODULE_LOADED) {
        DO_WARN("ime", "cannot load IME dialog module");
        finish(2);
        return nullptr;
    }

    SceUserServiceUserId uid = SCE_USER_SERVICE_USER_ID_INVALID;
    sceUserServiceGetInitialUser(&uid);
    SceImeDialogParam param;
    sceImeDialogParamInit(&param);
    param.userId = uid;
    param.type = SCE_IME_TYPE_NUMBER;
    param.enterLabel = SCE_IME_ENTER_LABEL_DEFAULT;
    param.inputMethod = SCE_IME_INPUT_METHOD_DEFAULT;
    param.maxTextLength = 31;
    param.inputTextBuffer = g_imeBuffer;
    param.title = L"Value";
    param.placeholder = L"Enter number";

    if (sceImeDialogInit(&param, nullptr) != 0) {
        DO_WARN("ime", "sceImeDialogInit failed");
        finish(2);
        return nullptr;
    }
    for (int i = 0; i < 3000 && !g_imeCancel.load(std::memory_order_acquire) &&
         sceImeDialogGetStatus() == SCE_IME_DIALOG_STATUS_RUNNING; ++i)
        sceKernelUsleep(10000);

    SceImeDialogResult result{};
    int code = 2;
    if (!g_imeCancel.load(std::memory_order_acquire) &&
        sceImeDialogGetResult(&result) == 0 &&
        result.endstatus == SCE_IME_DIALOG_END_STATUS_OK) {
        g_imeValue = std::clamp(wcstod(g_imeBuffer, nullptr), g_imeMin, g_imeMax);
        code = 1;
    } else {
        DO_WARN("ime", "dialog ended without OK (status=%d)", (int)result.endstatus);
    }
    sceImeDialogTerm();
    finish(code);
    return nullptr;
}

namespace deadops_ui {

bool numeditBegin(double current, double min, double max,
                  std::function<void(double)> apply) {
    if (g_imeBusy.load(std::memory_order_acquire)) return false;
    g_imeInitial = current;
    g_imeMin = min;
    g_imeMax = max;
    g_imeValue = current;
    g_imeResult.store(0, std::memory_order_release);
    g_imeCancel.store(false, std::memory_order_release);
    g_imeApply = std::move(apply);
    g_imeBusy.store(true, std::memory_order_release);
    if (!thread_util::spawn(&g_imeThread, imeThread, nullptr, "DeadOps IME")) {
        g_imeApply = nullptr;
        g_imeBusy.store(false, std::memory_order_release);
        DO_WARN("ime", "cannot create worker");
        return false;
    }
    return true;
}

int numeditPoll(double& out) {
    const int code = g_imeResult.exchange(0, std::memory_order_acq_rel);
    if (code == 0) return 0;
    out = g_imeValue;
    if (code == 1 && g_imeApply) g_imeApply(g_imeValue);
    g_imeApply = nullptr;
    return code;
}

bool numeditBusy() { return g_imeBusy.load(std::memory_order_acquire); }

void numeditCancel() {
    g_imeCancel.store(true, std::memory_order_release);
    if (g_imeBusy.load(std::memory_order_acquire)) {
        scePthreadJoin(g_imeThread, nullptr);
        g_imeBusy.store(false, std::memory_order_release);
    }
    g_imeApply = nullptr;
    g_imeResult.store(0, std::memory_order_release);
}

} // namespace deadops_ui

static void menuSound(const deadops_ui::soundData& s) {
    if (!g_menuAudioReady) return;
    std::shared_ptr<liborbisutil::audio::track> chosen;
    if (s.m_id == "OPEN") chosen = g_sfxOpen;
    else if (s.m_id == "CLOSE") chosen = g_sfxClose;
    else if (s.m_id == "BACK") chosen = g_sfxBack;
    else if (s.m_id == "NAV_UP_DOWN") chosen = g_sfxUpDown;
    else if (s.m_id == "NAV_LEFT_RIGHT") chosen = g_sfxNav;
    else chosen = g_sfxSelect;
    if (!chosen) return;
    chosen->stop();   // restart one-shots on rapid input
    chosen->play();
}

void installEmbeddedSfx() {
    sceKernelMkdir("/data/DeadOps/sfx", 0777); // EEXIST is fine
    struct Asset { const char* name; const unsigned char* data; int size; };
    static const Asset kAssets[] = {
        {"back.wav",   embedded::sfx_back,   (int)sizeof(embedded::sfx_back)},
        {"close.wav",  embedded::sfx_close,  (int)sizeof(embedded::sfx_close)},
        {"nav.wav",    embedded::sfx_nav,    (int)sizeof(embedded::sfx_nav)},
        {"open.wav",   embedded::sfx_open,   (int)sizeof(embedded::sfx_open)},
        {"select.wav", embedded::sfx_select, (int)sizeof(embedded::sfx_select)},
        {"updown.wav", embedded::sfx_updown, (int)sizeof(embedded::sfx_updown)},
    };
    for (const auto& a : kAssets) {
        char path[160];
        snprintf(path, sizeof(path), "/data/DeadOps/sfx/%s", a.name);
        SceKernelStat st;
        if (sceKernelStat(path, &st) == 0 && !SCE_KERNEL_S_ISDIR(st.st_mode))
            continue; // never overwrite a user-edited sound
        int fd = sceKernelOpen(path, SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT |
                                    SCE_KERNEL_O_TRUNC, 0777);
        if (fd < 0) {
            DO_WARN("audio", "cannot stage sfx %s (open rc=%d)", a.name, fd);
            continue;
        }
        const unsigned char* p = a.data;
        int left = a.size;
        while (left > 0) {
            int n = sceKernelWrite(fd, p, (size_t)left);
            if (n <= 0) {
                DO_WARN("audio", "short write staging sfx %s (rc=%d)", a.name, n);
                break;
            }
            p += n; left -= n;
        }
        sceKernelClose(fd);
    }
}

void initMenuAudio() {
    deadops_ui::sprite arrow; arrow.id = "arrow";
    deadops_ui::sprite toggle; toggle.id = "toggle";
    deadops_ui::sprite updown; updown.id = "updown";
    deadops_ui::g_soundSink.store(menuSound, std::memory_order_release);
    // Number editing runs on its own worker; no blocking hook here.

    g_menuAudioReady = g_menuAudio.initialize(liborbisutil::audio::player::main_only);
    if (!g_menuAudioReady) { OVL_WARN("menu audio unavailable - menu sfx disabled"); return; }
    auto load = [&](const char* path) {
        auto tr = std::make_shared<liborbisutil::audio::track>();
        if (tr->load(path)) { tr->set_volume(0.25f); tr->set_loop(false); g_menuAudio.add_track(tr); }
        else { OVL_WARN("sfx load FAILED: %s", path); tr.reset(); }
        return tr;
    };
    g_sfxSelect = load("/data/DeadOps/sfx/select.wav");
    g_sfxBack   = load("/data/DeadOps/sfx/back.wav");
    g_sfxNav    = load("/data/DeadOps/sfx/nav.wav");
    g_sfxUpDown = load("/data/DeadOps/sfx/updown.wav");
    g_sfxOpen   = load("/data/DeadOps/sfx/open.wav");
    g_sfxClose  = load("/data/DeadOps/sfx/close.wav");
    OVL_LOG("menu audio ready");
}

void shutdownMenuAudio() {
    deadops_ui::numeditCancel();
    deadops_ui::g_soundSink.store(nullptr, std::memory_order_release);
    g_sfxSelect.reset(); g_sfxBack.reset(); g_sfxNav.reset(); g_sfxUpDown.reset();
    g_sfxOpen.reset(); g_sfxClose.reset();
    if (g_menuAudioReady) { g_menuAudio.shutdown(); g_menuAudioReady = false; }
}

