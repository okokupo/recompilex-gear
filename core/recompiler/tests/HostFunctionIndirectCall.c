#include "BridgeTypes.h"

extern uint64_t host_install(void* self, uint32_t vtableImageOffset, uint32_t layoutKey);
extern uint64_t host_slot_malloc(uint64_t self, uint64_t size, uint64_t alignment);
extern uint64_t host_slot_resize(uint64_t self, uint64_t pointer, uint64_t size);

typedef uint64_t (*Slot)(uint64_t, uint64_t, uint64_t);

struct Object {
    Slot* vtable;
    uint64_t extra;
};

static void (*rx_install_target)(void);
static Slot rx_slots[2];

static void rx_host_init(void) {
    if (rx_install_target == 0) {
        rx_install_target = (void (*)(void))host_install;
        rx_slots[0] = host_slot_malloc;
        rx_slots[1] = host_slot_resize;
    }
}

__asm__(
    ".text\n"
    ".globl rx_entry_trampoline\n"
    ".type rx_entry_trampoline, @function\n"
    "rx_entry_trampoline:\n"
    "movl $7, %esi\n"
    "movl $22, %edx\n"
    "movq rx_install_target(%rip), %rax\n"
    "jmp *%rax\n"
    ".size rx_entry_trampoline, . - rx_entry_trampoline\n"
    ".globl rx_host_tail\n"
    ".type rx_host_tail, @function\n"
    "rx_host_tail:\n"
    "movq rx_slots(%rip), %rax\n"
    "jmp *%rax\n"
    ".size rx_host_tail, . - rx_host_tail\n");

uint64_t rx_entry_trampoline(uint64_t self);
uint64_t rx_host_tail(uint64_t a, uint64_t b, uint64_t c);

uint64_t rx_host_entry_trampoline(uint64_t self, uint64_t b, uint64_t c) {
    (void)b;
    (void)c;
    rx_host_init();
    return rx_entry_trampoline(self);
}

uint64_t rx_host_indirect_call(uint64_t a, uint64_t b, uint64_t c) {
    rx_host_init();
    struct Object object;
    object.vtable = rx_slots;
    object.extra = a;
    const Slot* vtable = *(const Slot**)&object;
    return vtable[0]((uint64_t)&object, b, c) ^ vtable[1]((uint64_t)&object, a, b ^ c);
}

uint64_t rx_host_tail_caller(uint64_t a, uint64_t b, uint64_t c) {
    rx_host_init();
    return rx_host_tail(a, b, c);
}
