import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "macos"))
from nid import nid

RESERVE = "sceKernelReserveVirtualRange"
DIRECT_SIZE = "sceKernelGetDirectMemorySize"

TEXT_FILE, TEXT, TEXT_SIZE = 0x400, 0x4000, 0xC00
RODATA_FILE, RODATA, RODATA_SIZE = 0x1000, 0x5000, 0x800
DATA_FILE, DATA, DATA_SIZE, DATA_MEMORY = 0x1800, 0x6000, 0x400, 0x800
PHDR = 64
DYNAMIC = RODATA + 0x700
GOT = DATA
VTABLE_HEADER = DATA + 0x100
VTABLE = VTABLE_HEADER + 0x10
VTABLE_SLOTS = 26
NEXT_VTABLE = VTABLE + VTABLE_SLOTS * 8
BASE_GLOBAL = DATA + 0x200
END_GLOBAL = BASE_GLOBAL + 8
PUBLISHED = BASE_GLOBAL + 0x10
OBJECT = DATA + 0x300
NAME = RODATA + 0x10
CONSTANTS = RODATA + 0x40
UNRELATED_CONSTANT = RODATA + 0x290
STRINGS = RODATA + 0x100
SYMBOLS = RODATA + 0x140
HASH = RODATA + 0x190
PLT_RELOCATIONS = RODATA + 0x1C0
RELOCATIONS = RODATA + 0x300
PLT = TEXT + 0x800
START = TEXT
GETTER = TEXT + 0x10
DESTRUCTOR = TEXT + 0x30
DELETING_DESTRUCTOR = TEXT + 0x50
EMPTY = TEXT + 0x70
TRUE_STUB = TEXT + 0x80
MALLOC = TEXT + 0x100
CONSTRUCTOR = TEXT + 0x200
CALLER = TEXT + 0x300
CONSTANT_USER = TEXT + 0x400
UNRELATED_USER = TEXT + 0x440
RODATA_USER = TEXT + 0x480
SECOND_GETTER = TEXT + 0x4C0
LENGTH_GLOBAL = DATA + 0x2A0
RESERVE_STUB = PLT + 0x10
DIRECT_SIZE_STUB = PLT + 0x20

RESERVATION = 0x8000000000
WINDOW = 0x7FC0000000
PAGE = 0x10000


def to_file(address):
    for start, offset, size in ((TEXT, TEXT_FILE, TEXT_SIZE), (RODATA, RODATA_FILE, RODATA_SIZE), (DATA, DATA_FILE, DATA_SIZE)):
        if start <= address < start + size:
            return offset + address - start
    raise AssertionError(f"unmapped address {address:#x}")


def signed(value):
    return -((1 << 64) - value) if value >= (1 << 63) else value


def register(register_number):
    return register_number & 7, (register_number >> 3) << 2


class Code:
    def __init__(self, image, address):
        self.image = image
        self.position = to_file(address)
        self.address = address
        self.fixups = []

    def emit(self, *parts):
        for part in parts:
            self.image[self.position:self.position + len(part)] = part
            self.position += len(part)
            self.address += len(part)

    def rip(self, opcode, target):
        self.fixups.append((self.position + len(opcode), target))
        self.emit(opcode, bytes(4))

    def lea(self, register_number, target):
        low, rex = register(register_number)
        self.rip(bytes([0x48 | rex, 0x8D, (low << 3) | 5]), target)

    def store(self, register_number, target):
        low, rex = register(register_number)
        self.rip(bytes([0x48 | rex, 0x89, (low << 3) | 5]), target)

    def load(self, register_number, target):
        low, rex = register(register_number)
        self.rip(bytes([0x48 | rex, 0x8B, (low << 3) | 5]), target)

    def call(self, target):
        self.rip(b"\xE8", target)

    def jump(self, target):
        self.rip(b"\xE9", target)

    def movabs(self, register_number, value):
        low, rex = register(register_number)
        self.emit(bytes([0x48 | rex >> 2, 0xB8 | low]), struct.pack("<Q", value))

    def move(self, destination, source):
        destination_low, destination_rex = register(destination)
        source_low, source_rex = register(source)
        self.emit(bytes([0x48 | destination_rex | source_rex, 0x89, 0xC0 | (source_low << 3) | destination_low]))

    def resolve(self):
        for position, target in self.fixups:
            struct.pack_into("<i", self.image, position, target - self.address_of(position + 4))

    @staticmethod
    def address_of(position):
        for start, offset, size in ((TEXT, TEXT_FILE, TEXT_SIZE), (RODATA, RODATA_FILE, RODATA_SIZE), (DATA, DATA_FILE, DATA_SIZE)):
            if offset <= position < offset + size:
                return start + position - offset
        raise AssertionError(position)


def rel32(image, position, target):
    displacement = target - Code.address_of(position + 4)
    struct.pack_into("<i", image, position, displacement)


def build(reserve_call=True, tail_call=False, constructor_pointer=False, duplicate_name=False, getter_in_table=True,
          unrelated_constant=True, reservation=RESERVATION, window=WINDOW, name="Binned3", wide_name=True, second_getter=False,
          duplicate_slot=False, inline_constructor=False, register_length=False, late_getter=False, short_vtable=False, zero_page=False, versioned_imports=False):
    image = bytearray(0x1C00)
    image[:16] = b"\x7fELF\x02\x01\x01" + bytes(9)
    struct.pack_into("<HHIQQQIHHHHHH", image, 16, 3, 62, 1, START, PHDR, 0, 0, 64, 56, 5, 0, 0, 0)
    headers = [
        (1, 5, TEXT_FILE, TEXT, TEXT, TEXT_SIZE, TEXT_SIZE, 0x100),
        (1, 4, RODATA_FILE, RODATA, RODATA, RODATA_SIZE, RODATA_SIZE, 0x100),
        (1, 6, DATA_FILE, DATA, DATA, DATA_SIZE, DATA_MEMORY, 0x100),
        (2, 6, RODATA_FILE + 0x700, DYNAMIC, DYNAMIC, 0x100, 0x100, 8),
        (4, 4, 0, 0, 0, 0, 0, 4),
    ]
    if zero_page:
        headers.append((1, 5, 0, 0, 0, 0x400, 0x400, 0x100))
        struct.pack_into("<H", image, 56, len(headers))
    for index, header in enumerate(headers):
        struct.pack_into("<IIQQQQQQ", image, PHDR + index * 56, *header)

    def function(address, fill=0xCC):
        start = to_file(address)
        image[start - 16:start] = bytes([fill]) * 16
        return Code(image, address)

    function(START).emit(b"\xC3")
    getter = function(GETTER)
    if late_getter:
        getter.emit(b"\xC3")
        late = function(SECOND_GETTER)
        late.emit(b"\x55\x48\x89\xE5" + b"\x90" * 61)
        late.lea(0, NAME)
        late.emit(b"\x5D\xC3")
        late.resolve()
    else:
        getter.emit(b"\x55\x48\x89\xE5")
        getter.lea(0, NAME)
        getter.emit(b"\x5D\xC3")
    function(DESTRUCTOR).emit(b"\xC3")
    function(DELETING_DESTRUCTOR).emit(b"\xC3")
    function(EMPTY).emit(b"\xC3")
    if second_getter:
        other = function(SECOND_GETTER)
        other.emit(b"\x55\x48\x89\xE5")
        other.lea(0, NAME)
        other.emit(b"\x5D\xC3")
        other.resolve()
    function(TRUE_STUB).emit(b"\xB8\x01\x00\x00\x00\xC3")
    function(MALLOC).emit(b"\x31\xC0\xC3")
    constructor = function(CONSTRUCTOR)
    constructor.emit(b"\x55\x48\x89\xE5\x41\x57\x41\x56\x41\x55\x41\x54\x53\x48\x81\xEC\x98\x02\x00\x00")
    constructor.load(0, END_GLOBAL)
    constructor.lea(0, VTABLE)
    constructor.emit(b"\x48\x89\x07\x48\x83\xC4\x08\x5D\xC3")
    caller = function(CALLER)
    caller.emit(b"\x55\x48\x89\xE5\x48\x8D\x7D\xC8\x31\xD2")
    if register_length:
        caller.load(3, LENGTH_GLOBAL)
    else:
        caller.movabs(3, reservation)
    caller.move(6, 3)
    if reserve_call:
        caller.call(RESERVE_STUB)
    caller.emit(b"\x48\x8B\x4D\xC8")
    caller.movabs(0, window)
    caller.store(1, BASE_GLOBAL)
    caller.emit(b"\x48\x01\xC8")
    caller.store(0, END_GLOBAL)
    caller.lea(3, OBJECT)
    caller.move(7, 3)
    if tail_call:
        caller.jump(CONSTRUCTOR)
    elif inline_constructor:
        caller.call(EMPTY)
    else:
        caller.call(CONSTRUCTOR)
    if not tail_call:
        caller.store(3, PUBLISHED)
        caller.emit(b"\xC3")
    user = function(CONSTANT_USER)
    user.load(0, BASE_GLOBAL)
    user.movabs(1, window)
    user.emit(b"\x48\x01\xC8\xC3")
    if unrelated_constant:
        unrelated = function(UNRELATED_USER)
        unrelated.movabs(0, window)
        unrelated.emit(b"\xC3")
    rodata_user = function(RODATA_USER)
    rodata_user.lea(0, CONSTANTS)
    rodata_user.load(1, BASE_GLOBAL)
    rodata_user.emit(b"\xC3")
    plt0 = function(PLT, 0)
    plt0.rip(b"\xFF\x35", GOT + 8)
    plt0.rip(b"\xFF\x25", GOT + 16)
    plt0.emit(b"\x0F\x1F\x40\x00")
    for index, (stub, slot) in enumerate(((RESERVE_STUB, GOT + 0x18), (DIRECT_SIZE_STUB, GOT + 0x20))):
        stub_code = Code(image, stub)
        stub_code.rip(b"\xFF\x25", slot)
        stub_code.emit(b"\x68", struct.pack("<I", index))
        stub_code.jump(PLT)
        stub_code.resolve()
    for code in (getter, constructor, caller, user, rodata_user, plt0):
        code.resolve()
    if second_getter:
        Code(image, SECOND_GETTER).resolve()
    if unrelated_constant:
        Code(image, UNRELATED_USER).resolve()

    struct.pack_into("<QQ", image, to_file(VTABLE_HEADER), 0, 0)
    slots = [DESTRUCTOR, DELETING_DESTRUCTOR] + [EMPTY] * 4 + [MALLOC, MALLOC, MALLOC, MALLOC, MALLOC, MALLOC, MALLOC]
    slots += [EMPTY] * 7 + [TRUE_STUB, TRUE_STUB, GETTER if getter_in_table else EMPTY, EMPTY, EMPTY, EMPTY]
    if short_vtable:
        slots[VTABLE_SLOTS - 2] = 0
        slots[VTABLE_SLOTS - 1] = 0
    assert len(slots) == VTABLE_SLOTS
    for index, target in enumerate(slots):
        struct.pack_into("<Q", image, to_file(VTABLE + 8 * index), target)
    struct.pack_into("<QQ", image, to_file(NEXT_VTABLE), 0, 0)
    struct.pack_into("<Q", image, to_file(NEXT_VTABLE + 0x10), MALLOC)

    name_text = (name + "\0").encode("utf-16-le") if wide_name else (name + "\0").encode()
    image[to_file(NAME) - 2:to_file(NAME)] = b"\0\0"
    image[to_file(NAME):to_file(NAME) + len(name_text)] = name_text
    if duplicate_name:
        image[to_file(RODATA + 0xA0):to_file(RODATA + 0xA0) + len(name_text)] = name_text
    for index, value in enumerate((window, PAGE, PAGE, PAGE)):
        struct.pack_into("<Q", image, to_file(CONSTANTS + 8 * index), value)
    if unrelated_constant:
        struct.pack_into("<QQ", image, to_file(UNRELATED_CONSTANT), window, PAGE)

    strings = b"\0" + nid(RESERVE).encode() + b"\0" + nid(DIRECT_SIZE).encode() + b"\0"
    second = 13
    if versioned_imports:
        strings = b"\0" + nid(RESERVE).encode() + b"#3#1\0" + nid(DIRECT_SIZE).encode() + b"#3#1\0"
        second = 17
    image[to_file(STRINGS):to_file(STRINGS) + len(strings)] = strings
    for index in (1, 2):
        struct.pack_into("<IBBHQQ", image, to_file(SYMBOLS + 24 * index), 1 if index == 1 else second, 0x12, 0, 0, 0, 0)
    struct.pack_into("<IIII", image, to_file(HASH), 1, 3, 0, 0)
    struct.pack_into("<II", image, to_file(HASH + 16), 0, 0)

    relocations = [(VTABLE + 8 * index, slots[index]) for index in range(VTABLE_SLOTS) if slots[index]]
    relocations += [(GOT + 16, PLT), (NEXT_VTABLE + 0x10, MALLOC)]
    if constructor_pointer:
        relocations.append((BASE_GLOBAL + 0x18, CONSTRUCTOR))
    relocations.append((BASE_GLOBAL + 0x20, (1 << 32) | 6))
    if duplicate_slot:
        relocations.append((BASE_GLOBAL + 0x28, GETTER))
    for index, (offset, info) in enumerate(relocations):
        addend = signed(info) if info < (1 << 32) else 0
        struct.pack_into("<QQq", image, to_file(RELOCATIONS + 24 * index), offset, info if info >= (1 << 32) else 8, addend)
        struct.pack_into("<Q", image, to_file(offset), 0)
    struct.pack_into("<Q", image, to_file(LENGTH_GLOBAL), RESERVATION)
    struct.pack_into("<QQq", image, to_file(PLT_RELOCATIONS), GOT + 0x18, (1 << 32) | 7, 0)
    struct.pack_into("<QQq", image, to_file(PLT_RELOCATIONS) + 24, GOT + 0x20, (2 << 32) | 7, 0)
    struct.pack_into("<QQ", image, to_file(GOT + 0x18), RESERVE_STUB + 6, DIRECT_SIZE_STUB + 6)

    tags = [(4, HASH), (5, STRINGS), (10, len(strings)), (6, SYMBOLS), (11, 24),
            (7, RELOCATIONS), (8, 24 * len(relocations)), (9, 24),
            (3, GOT), (2, 48), (20, 7), (23, PLT_RELOCATIONS), (0, 0)]
    for index, tag in enumerate(tags):
        struct.pack_into("<qQ", image, to_file(DYNAMIC) + 16 * index, *tag)
    return image
