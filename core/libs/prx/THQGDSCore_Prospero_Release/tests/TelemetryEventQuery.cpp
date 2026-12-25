#include "../Export.cpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "THQGDSCore telemetry check failed at line %u\n", location.line());
    std::abort();
}

constexpr std::uint32_t EventHashes[] = {
    0x00000000, 0x00000001, 0x7fffffff, 0x80000000, 0xffffffff, 0xcef01b98, 0x22492577, 0xd5e504d4, 0xfa2229b6,
};
constexpr const char* Signatures[] = {
    nullptr,
    "",
    "GDSt_ui32 GDSgf_log_test_info(GDSgt_event_test_info *, GDSt_ui32)",
    "GDSt_ui32 GDSgf_log_player_died(GDSgt_event_player_died *, GDSt_ui32)",
};

}

int main() {
    for (const std::uint32_t hash : EventHashes) {
        for (const char* signature : Signatures) {
            const std::uint32_t collected = THQGDSUnknown_xSRiP_plus_Ik3KA_nid_no_patch(hash, signature);
            Require(collected != 0);
            Require(collected == THQGDSUnknown_xSRiP_plus_Ik3KA_nid_no_patch(hash, signature));
        }
    }
    Require(THQGDSUnknown_A2NfoORwW5g_nid_no_patch() == nullptr);
    Require(THQGDSUnknown_LicOXMdxflU_nid_no_patch() == 0);
    return 0;
}
