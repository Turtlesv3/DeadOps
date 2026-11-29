#include "gui_audio.hpp"
#include "menu.hpp"
#include "ui/options.hpp"
#include "embedded_assets.hpp"
#include "log.hpp"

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

// Native PS4 on-screen keyboard for editable number rows.
static bool menuNumberEdit(float& value, float min, float max) {
    static wchar_t buffer[64];
    swprintf(buffer, 64, L"%.2f", value);
    if (sceSysmoduleLoadModule(SCE_SYSMODULE_IME_DIALOG) < 0 &&
        sceSysmoduleIsLoaded(SCE_SYSMODULE_IME_DIALOG) != SCE_SYSMODULE_LOADED) {
        DO_WARN("ime", "cannot load IME dialog module");
        return false;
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
    param.inputTextBuffer = buffer;
    param.title = L"Value";
    param.placeholder = L"Enter number";

    if (sceImeDialogInit(&param, nullptr) != 0) {
        DO_WARN("ime", "sceImeDialogInit failed");
        return false;
    }
    for (int i = 0; i < 3000 &&
         sceImeDialogGetStatus() == SCE_IME_DIALOG_STATUS_RUNNING; ++i)
        sceKernelUsleep(10000); // up to 30 s, off the render hot path
    SceImeDialogResult result{};
    if (sceImeDialogGetResult(&result) == 0 &&
        result.endstatus == SCE_IME_DIALOG_END_STATUS_OK) {
        const double parsed = wcstod(buffer, nullptr);
        value = std::clamp((float)parsed, min, max);
        sceImeDialogTerm();
        return true;
    }
    DO_WARN("ime", "dialog ended without OK (status=%d)", (int)result.endstatus);
    sceImeDialogTerm();
    return false;
}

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
    deadops_ui::g_soundSink = menuSound;
    deadops_ui::g_numberEditHook = menuNumberEdit;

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
    deadops_ui::g_soundSink = nullptr;
    deadops_ui::g_numberEditHook = nullptr;
    g_sfxSelect.reset(); g_sfxBack.reset(); g_sfxNav.reset(); g_sfxUpDown.reset();
    g_sfxOpen.reset(); g_sfxClose.reset();
    if (g_menuAudioReady) { g_menuAudio.shutdown(); g_menuAudioReady = false; }
}

