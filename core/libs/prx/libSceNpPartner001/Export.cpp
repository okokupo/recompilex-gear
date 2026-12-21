#include "prx/libSceNpPartner001/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <atomic>
#include <cerrno>
#include <stdexcept>
#include <string>

namespace {
std::atomic<bool> g_initialized{false};
constexpr int NP_ERROR_INVALID_ARGUMENT = static_cast<int>(0x80550003);
constexpr int NP_ERROR_ALREADY_INITIALIZED = static_cast<int>(0x80558002);
constexpr int NP_ERROR_NOT_INITIALIZED = static_cast<int>(0x80558001);
}

extern "C" {

int APS5_VABI sceNpEAAccessInitialize(void) {
    bool expected = false;
    if (!g_initialized.compare_exchange_strong(expected, true)) {
        APS5_LOG_ERR("libSceNpPartner001: %s: already initialized", __func__);
        return NP_ERROR_ALREADY_INITIALIZED;
    }
    return 0;
}

int APS5_VABI sceNpEAAccessTerminate(void) {
    bool expected = true;
    if (!g_initialized.compare_exchange_strong(expected, false)) {
        APS5_LOG_ERR("libSceNpPartner001: %s: not initialized", __func__);
        return NP_ERROR_NOT_INITIALIZED;
    }
    return 0;
}

int APS5_VABI sceNpHasEAAccessSubscription(int userId, bool* result) {
    (void)userId;
    if (!g_initialized.load()) {
        APS5_LOG_ERR("libSceNpPartner001: %s: not initialized", __func__);
        return NP_ERROR_NOT_INITIALIZED;
    }
    if (result == nullptr) {
        APS5_LOG_ERR("libSceNpPartner001: %s: null result", __func__);
        return NP_ERROR_INVALID_ARGUMENT;
    }
    const bool subscribed = false;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(result, &subscribed, sizeof(subscribed));
    errno = savedErrno;
    if (!copied) {
        APS5_LOG_ERR("libSceNpPartner001: %s: unwritable result", __func__);
        return NP_ERROR_INVALID_ARGUMENT;
    }
    return 0;
}

int APS5_VABI sceNpHasEAAccessSubscriptionAbortRequest(void) {
    if (!g_initialized.load()) {
        APS5_LOG_ERR("libSceNpPartner001: %s: not initialized", __func__);
        return NP_ERROR_NOT_INITIALIZED;
    }
    return 0;
}

}
