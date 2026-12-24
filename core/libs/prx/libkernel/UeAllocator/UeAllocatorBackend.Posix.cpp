#include "prx/libkernel/UeAllocator/UeAllocatorBackend.hpp"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>
namespace {

constexpr std::size_t HeaderBytes = 24;
constexpr std::size_t GranuleBytes = 16;

struct Header {
    void* base;
    std::size_t usable;
    std::size_t alignment;
};

static_assert(sizeof(Header) <= HeaderBytes);

std::size_t RoundUp(std::size_t size) noexcept {
    const std::size_t mask = GranuleBytes - 1;
    if (size > SIZE_MAX - mask) return SIZE_MAX;
    return (size + mask) & ~mask;
}

void* Align(const void* address, std::size_t alignment) noexcept {
    const std::size_t value = reinterpret_cast<std::size_t>(address);
    const std::size_t remainder = value % alignment;
    return reinterpret_cast<void*>(value + (remainder != 0 ? alignment - remainder : 0));
}

class HeapBackend final : public IUeAllocatorBackend {
public:
    void* Allocate(std::size_t size, std::size_t alignment) override {
        const std::size_t usable = RoundUp(size != 0 ? size : 1);
        if (usable == SIZE_MAX || usable > SIZE_MAX - HeaderBytes - alignment) return nullptr;
        void* const base = std::malloc(HeaderBytes + alignment + usable);
        if (base == nullptr) return nullptr;
        auto* const user = static_cast<std::uint8_t*>(Align(static_cast<const std::uint8_t*>(base) + HeaderBytes, alignment));
        Write(user, base, usable, alignment);
        return user;
    }

    void Release(void* pointer) override {
        std::free(Read(pointer).base);
    }

    std::size_t UsableSize(const void* pointer) override {
        return Read(pointer).usable;
    }

    std::size_t GoodSize(std::size_t size) override {
        return RoundUp(size);
    }

    void* Reallocate(void* pointer, std::size_t size) override {
        const Header header = Read(pointer);
        if (header.alignment > GranuleBytes) {
            void* const moved = Allocate(size, header.alignment);
            if (moved == nullptr) return nullptr;
            std::memcpy(moved, pointer, header.usable < size ? header.usable : size);
            Release(pointer);
            return moved;
        }
        const std::size_t usable = RoundUp(size != 0 ? size : 1);
        if (usable == SIZE_MAX || usable > SIZE_MAX - HeaderBytes - header.alignment) return nullptr;
        void* const base = std::realloc(header.base, HeaderBytes + header.alignment + usable);
        if (base == nullptr) return nullptr;
        auto* const user = static_cast<std::uint8_t*>(Align(static_cast<const std::uint8_t*>(base) + HeaderBytes, header.alignment));
        Write(user, base, usable, header.alignment);
        return user;
    }

private:
    static const Header& Read(const void* pointer) noexcept {
        return *reinterpret_cast<const Header*>(static_cast<const std::uint8_t*>(pointer) - HeaderBytes);
    }

    static void Write(void* pointer, void* base, std::size_t usable, std::size_t alignment) noexcept {
        *reinterpret_cast<Header*>(static_cast<std::uint8_t*>(pointer) - HeaderBytes) = Header{base, usable, alignment};
    }
};

}

std::unique_ptr<IUeAllocatorBackend> UeMakeAllocatorBackend() {
    return std::make_unique<HeapBackend>();
}
