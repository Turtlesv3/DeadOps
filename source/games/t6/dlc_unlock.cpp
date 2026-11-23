#include "dlc_unlock.hpp"
#include "headers.hpp"

#include <libsysmodule.h>
#include <app_content.h>

// ---------------------------------------------------------------------------
// Runtime DLC unlock for backported FPKG games.
//
// We detour the AppContent functions by taking their symbol address directly.
// Weak stubs in libSceAppContent_stub_weak.a resolve to the game's loaded
// libSceAppContent at load time, the same way as the pad hook. The game then
// sees our DLCs as owned/installed and mounts them from the base package.
// ---------------------------------------------------------------------------

// All constants below are provided by app_content.h on SDK 12.000. Keep
// fallbacks for older SDK headers without redefining existing macros.
#ifndef SCE_APP_CONTENT_ERROR_PARAMETER
#define SCE_APP_CONTENT_ERROR_PARAMETER (-2133262334)
#endif
#ifndef SCE_APP_CONTENT_ERROR_DRM_NO_ENTITLEMENT
#define SCE_APP_CONTENT_ERROR_DRM_NO_ENTITLEMENT (-2133262329)
#endif
#ifndef SCE_APP_CONTENT_ERROR_NOT_FOUND
#define SCE_APP_CONTENT_ERROR_NOT_FOUND (-2133262331)
#endif

// Our DLC table: entitlement labels = trailing 16 chars of the content ID.
struct DlcEntry { const char* label; uint32_t status; };
static const DlcEntry g_dlcs[] = {
    { "CODBO2SEASONPASS", SCE_APP_CONTENT_ADDCONT_DOWNLOAD_STATUS_INSTALLED },
    { "CODBO2CSMTICPACK", SCE_APP_CONTENT_ADDCONT_DOWNLOAD_STATUS_INSTALLED },
    { "CODBO2GAME000001", SCE_APP_CONTENT_ADDCONT_DOWNLOAD_STATUS_INSTALLED },
};
static const int g_dlcCount = (int)(sizeof(g_dlcs) / sizeof(g_dlcs[0]));

static int findDlc(const char* label) {
    if (!label) return -1;
    for (int i = 0; i < g_dlcCount; ++i)
        if (!strncmp(label, g_dlcs[i].label, 16))
            return i;
    return -1;
}

// ---------------------------------------------------------------------------
// AppContent hooks (declare detour + stub + handler)
// ---------------------------------------------------------------------------
declareDetour(sceAppContentInitialize);
static int32_t (*sceAppContentInitialize_s)(SceAppContentInitParam*, SceAppContentBootParam*) = nullptr;
static int32_t sceAppContentInitialize_h(SceAppContentInitParam*, SceAppContentBootParam*) { return SCE_OK; }

declareDetour(sceAppContentAppParamGetInt);
static int32_t (*sceAppContentAppParamGetInt_s)(SceAppContentAppParamId, int32_t*) = nullptr;
static int32_t sceAppContentAppParamGetInt_h(SceAppContentAppParamId paramId, int32_t* value) {
    if (paramId == SCE_APP_CONTENT_APPPARAM_ID_SKU_FLAG) {
        if (value) *value = SCE_APP_CONTENT_APPPARAM_SKU_FLAG_FULL;
        return SCE_OK;
    }
    return sceAppContentAppParamGetInt_s ? sceAppContentAppParamGetInt_s(paramId, value) : SCE_OK;
}

declareDetour(sceAppContentGetAddcontInfoList);
static int32_t (*sceAppContentGetAddcontInfoList_s)(SceNpServiceLabel, SceAppContentAddcontInfo*, uint32_t, uint32_t*) = nullptr;
static int32_t sceAppContentGetAddcontInfoList_h(SceNpServiceLabel, SceAppContentAddcontInfo* list, uint32_t listNum, uint32_t* hitNum) {
    if (listNum == 0 || list == nullptr) {
        if (hitNum) *hitNum = g_dlcCount;
        return SCE_OK;
    }
    int n = g_dlcCount < (int)listNum ? g_dlcCount : (int)listNum;
    for (int i = 0; i < n; ++i) {
        strncpy(list[i].entitlementLabel.data, g_dlcs[i].label, 16);
        list[i].entitlementLabel.data[16] = '\0';
        list[i].status = g_dlcs[i].status;
    }
    if (hitNum) *hitNum = n;
    return SCE_OK;
}

declareDetour(sceAppContentGetAddcontInfo);
static int32_t (*sceAppContentGetAddcontInfo_s)(SceNpServiceLabel, const SceNpUnifiedEntitlementLabel*, SceAppContentAddcontInfo*) = nullptr;
static int32_t sceAppContentGetAddcontInfo_h(SceNpServiceLabel, const SceNpUnifiedEntitlementLabel* label, SceAppContentAddcontInfo* info) {
    if (!label || !info) return SCE_APP_CONTENT_ERROR_PARAMETER;
    int idx = findDlc(label->data);
    if (idx < 0) return SCE_APP_CONTENT_ERROR_DRM_NO_ENTITLEMENT;
    strncpy(info->entitlementLabel.data, g_dlcs[idx].label, 16);
    info->entitlementLabel.data[16] = '\0';
    info->status = g_dlcs[idx].status;
    return SCE_OK;
}

declareDetour(sceAppContentGetEntitlementKey);
static int32_t (*sceAppContentGetEntitlementKey_s)(SceNpServiceLabel, const SceNpUnifiedEntitlementLabel*, SceAppContentEntitlementKey*) = nullptr;
static int32_t sceAppContentGetEntitlementKey_h(SceNpServiceLabel, const SceNpUnifiedEntitlementLabel* label, SceAppContentEntitlementKey* key) {
    if (!label || !key) return SCE_APP_CONTENT_ERROR_PARAMETER;
    if (findDlc(label->data) < 0) return SCE_APP_CONTENT_ERROR_DRM_NO_ENTITLEMENT;
    memset(key->data, 0, sizeof(key->data));
    return SCE_OK;
}

declareDetour(sceAppContentAddcontMount);
static int32_t (*sceAppContentAddcontMount_s)(SceNpServiceLabel, const SceNpUnifiedEntitlementLabel*, SceAppContentMountPoint*) = nullptr;
static int32_t sceAppContentAddcontMount_h(SceNpServiceLabel, const SceNpUnifiedEntitlementLabel* label, SceAppContentMountPoint* mp) {
    if (!label || !mp) return SCE_APP_CONTENT_ERROR_PARAMETER;
    // There is no real addcont mount for these entitlement-only unlocks.
    // Fabricating /app0/dlcXX makes the game try to read a directory that
    // does not exist while it builds its menu. Report the documented error
    // instead, which callers already know how to handle.
    (void)mp;
    return SCE_APP_CONTENT_ERROR_NOT_FOUND;
}

declareDetour(sceAppContentAddcontUnmount);
static int32_t (*sceAppContentAddcontUnmount_s)(const SceAppContentMountPoint*) = nullptr;
static int32_t sceAppContentAddcontUnmount_h(const SceAppContentMountPoint*) { return SCE_OK; }

declareDetour(sceAppContentAddcontDelete);
static int32_t (*sceAppContentAddcontDelete_s)(SceNpServiceLabel, const SceNpUnifiedEntitlementLabel*) = nullptr;
static int32_t sceAppContentAddcontDelete_h(SceNpServiceLabel, const SceNpUnifiedEntitlementLabel*) { return SCE_OK; }

// ---------------------------------------------------------------------------
// Lifecycle — detour by direct symbol address (weak stubs resolve at load).
// ---------------------------------------------------------------------------
static bool g_installed = false;

bool dlcunlock::init() {
    if (g_installed) return true;

    sceSysmoduleLoadModule(SCE_SYSMODULE_APP_CONTENT);

#define HOOK(name) createDetour(name, (uint64_t)(uintptr_t)name)
    HOOK(sceAppContentInitialize);
    HOOK(sceAppContentAppParamGetInt);
    HOOK(sceAppContentGetAddcontInfoList);
    HOOK(sceAppContentGetAddcontInfo);
    HOOK(sceAppContentGetEntitlementKey);
    HOOK(sceAppContentAddcontMount);
    HOOK(sceAppContentAddcontUnmount);
    HOOK(sceAppContentAddcontDelete);
#undef HOOK

    g_installed = (sceAppContentGetAddcontInfo_s != nullptr);
    dbgPrint("[dlc] AppContent unlock %s (getAddcontInfo stub=%p)",
             g_installed ? "INSTALLED" : "FAILED", (void*)sceAppContentGetAddcontInfo_s);
    return g_installed;
}

void dlcunlock::shutdown() {
    if (!g_installed) return;
    removeDetour(sceAppContentInitialize);
    removeDetour(sceAppContentAppParamGetInt);
    removeDetour(sceAppContentGetAddcontInfoList);
    removeDetour(sceAppContentGetAddcontInfo);
    removeDetour(sceAppContentGetEntitlementKey);
    removeDetour(sceAppContentAddcontMount);
    removeDetour(sceAppContentAddcontUnmount);
    removeDetour(sceAppContentAddcontDelete);
    g_installed = false;
}

bool dlcunlock::active() { return g_installed; }
