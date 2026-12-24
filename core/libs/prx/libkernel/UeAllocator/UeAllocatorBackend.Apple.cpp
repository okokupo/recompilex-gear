// Adapted from nxnative commit c7c4b992b1e3de9364725d9d3d93e00f35da1ee8, dm/host/hle_uemalloc.c: the malloc zone calls (lines 69, 139, 151 and 222).
// The original copyright and licence notice follows unchanged.
// MIT License
//
// Copyright (c) 2026 seedds
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.
#include "prx/libkernel/UeAllocator/UeAllocatorBackend.hpp"

#include <cstddef>
#include <malloc/malloc.h>
#include <new>

namespace {

class ZoneBackend final : public IUeAllocatorBackend {
public:
    ZoneBackend() : zone(malloc_create_zone(0, 0)) {
        if (zone == nullptr) throw std::bad_alloc();
        malloc_set_zone_name(zone, "guest Unreal heap");
    }

    void* Allocate(std::size_t size, std::size_t alignment) override {
        const std::size_t bytes = size != 0 ? size : 1;
        return alignment <= 16 ? malloc_zone_malloc(zone, bytes) : malloc_zone_memalign(zone, alignment, bytes);
    }

    void Release(void* pointer) override {
        malloc_zone_free(zone, pointer);
    }

    std::size_t UsableSize(const void* pointer) override {
        return malloc_size(pointer);
    }

    std::size_t GoodSize(std::size_t size) override {
        return malloc_good_size(size);
    }

    void* Reallocate(void* pointer, std::size_t size) override {
        return malloc_zone_realloc(zone, pointer, size);
    }

private:
    malloc_zone_t* zone;
};

}

std::unique_ptr<IUeAllocatorBackend> UeMakeAllocatorBackend() {
    return std::make_unique<ZoneBackend>();
}
