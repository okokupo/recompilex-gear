#include "BridgeTypes.h"

#include "rx/Bridge.hpp"

#include <cstdint>

extern "C" {

uint64_t host_install(void* self, uint32_t vtableImageOffset, uint32_t layoutKey) {
    return reinterpret_cast<uint64_t>(self) + (static_cast<uint64_t>(vtableImageOffset) << 8) + (static_cast<uint64_t>(layoutKey) << 24);
}

uint64_t host_slot_malloc(uint64_t self, uint64_t size, uint64_t alignment) {
    return (size * 5 + alignment * 7) ^ (self != 0 ? 1 : 0);
}

uint64_t host_slot_resize(uint64_t self, uint64_t pointer, uint64_t size) {
    return pointer * 3 + size * 11 + (self != 0 ? 1 : 0);
}

}

namespace {

[[maybe_unused]] const bool registered = [] {
    rx::RegisterBridge<&host_install>();
    rx::RegisterBridge<&host_slot_malloc>();
    rx::RegisterBridge<&host_slot_resize>();
    return true;
}();

}
