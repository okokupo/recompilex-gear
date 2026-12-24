#ifndef CORE_LIBS_PRX_LIBKERNEL_UEALLOCATOR_UEALLOCATORBACKEND_HPP
#define CORE_LIBS_PRX_LIBKERNEL_UEALLOCATOR_UEALLOCATORBACKEND_HPP

#include <cstddef>
#include <memory>

struct IUeAllocatorBackend {
    virtual ~IUeAllocatorBackend() = default;
    virtual void* Allocate(std::size_t size, std::size_t alignment) = 0;
    virtual void Release(void* pointer) = 0;
    virtual std::size_t UsableSize(const void* pointer) = 0;
    virtual std::size_t GoodSize(std::size_t size) = 0;
    virtual void* Reallocate(void* pointer, std::size_t size) = 0;
};

std::unique_ptr<IUeAllocatorBackend> UeMakeAllocatorBackend();

#endif
