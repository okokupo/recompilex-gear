#include "Translator.hpp"
#include "TranslationPartition.hpp"
#include "CheckedSize.hpp"

#include <Zydis/Zydis.h>

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <limits>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

namespace rx {
namespace {

struct Decoded {
    std::uint64_t address = 0;
    ZydisDecodedInstruction instruction{};
    ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT]{};

    std::uint64_t Next() const { return address + instruction.length; }
    const ZydisDecodedOperand& Op(unsigned index) const { return operands[index]; }
    unsigned Visible() const { return instruction.operand_count_visible; }
};

std::string Literal(std::uint64_t value) {
    return std::format("0x{:x}ull", value);
}

std::string LiteralAsLongAs(std::uint64_t value, std::uint64_t other) {
    return std::format("0x{:0{}x}ull", value, std::format("{:x}", other).size());
}

std::string Unsigned(unsigned bits) {
    switch (bits) {
    case 8: return "std::uint8_t";
    case 16: return "std::uint16_t";
    case 32: return "std::uint32_t";
    case 64: return "std::uint64_t";
    default: throw std::logic_error(std::format("no integer type of {} bits", bits));
    }
}

std::string Signed(unsigned bits) {
    switch (bits) {
    case 8: return "std::int8_t";
    case 16: return "std::int16_t";
    case 32: return "std::int32_t";
    case 64: return "std::int64_t";
    default: throw std::logic_error(std::format("no integer type of {} bits", bits));
    }
}

std::uint64_t Mask(unsigned bits) {
    return bits >= 64 ? ~0ull : (1ull << bits) - 1;
}

int GprIndex(ZydisRegister reg) {
    const ZydisRegister enclosing = ZydisRegisterGetLargestEnclosing(ZYDIS_MACHINE_MODE_LONG_64, reg);
    if (enclosing >= ZYDIS_REGISTER_RAX && enclosing <= ZYDIS_REGISTER_R15) return enclosing - ZYDIS_REGISTER_RAX;
    return -1;
}

bool IsHighByte(ZydisRegister reg) {
    return reg == ZYDIS_REGISTER_AH || reg == ZYDIS_REGISTER_CH || reg == ZYDIS_REGISTER_DH || reg == ZYDIS_REGISTER_BH;
}

int VectorIndex(ZydisRegister reg) {
    if (reg >= ZYDIS_REGISTER_XMM0 && reg <= ZYDIS_REGISTER_XMM15) return reg - ZYDIS_REGISTER_XMM0;
    if (reg >= ZYDIS_REGISTER_YMM0 && reg <= ZYDIS_REGISTER_YMM15) return reg - ZYDIS_REGISTER_YMM0;
    return -1;
}

bool IsGpr(const ZydisDecodedOperand& operand) {
    return operand.type == ZYDIS_OPERAND_TYPE_REGISTER && GprIndex(operand.reg.value) >= 0;
}

bool IsVector(const ZydisDecodedOperand& operand) {
    return operand.type == ZYDIS_OPERAND_TYPE_REGISTER && VectorIndex(operand.reg.value) >= 0;
}

bool IsSt(const ZydisDecodedOperand& operand) {
    return operand.type == ZYDIS_OPERAND_TYPE_REGISTER && operand.reg.value >= ZYDIS_REGISTER_ST0 && operand.reg.value <= ZYDIS_REGISTER_ST7;
}

bool IsX87(ZydisMnemonic mnemonic) {
    switch (mnemonic) {
    case ZYDIS_MNEMONIC_FLD: case ZYDIS_MNEMONIC_FLD1: case ZYDIS_MNEMONIC_FLDZ: case ZYDIS_MNEMONIC_FST: case ZYDIS_MNEMONIC_FSTP:
    case ZYDIS_MNEMONIC_FXCH: case ZYDIS_MNEMONIC_FCHS: case ZYDIS_MNEMONIC_FABS: case ZYDIS_MNEMONIC_FILD: case ZYDIS_MNEMONIC_FIST:
    case ZYDIS_MNEMONIC_FISTP: case ZYDIS_MNEMONIC_FISTTP: case ZYDIS_MNEMONIC_FUCOMI: case ZYDIS_MNEMONIC_FUCOMIP: case ZYDIS_MNEMONIC_FCOM:
    case ZYDIS_MNEMONIC_FCOMP: case ZYDIS_MNEMONIC_FCOMPP: case ZYDIS_MNEMONIC_FUCOM: case ZYDIS_MNEMONIC_FUCOMP: case ZYDIS_MNEMONIC_FADD:
    case ZYDIS_MNEMONIC_FADDP: case ZYDIS_MNEMONIC_FMUL: case ZYDIS_MNEMONIC_FMULP: case ZYDIS_MNEMONIC_FSUB: case ZYDIS_MNEMONIC_FSUBP:
    case ZYDIS_MNEMONIC_FSUBR: case ZYDIS_MNEMONIC_FSUBRP: case ZYDIS_MNEMONIC_FDIV: case ZYDIS_MNEMONIC_FDIVP: case ZYDIS_MNEMONIC_FDIVR:
    case ZYDIS_MNEMONIC_FDIVRP: case ZYDIS_MNEMONIC_FIADD: case ZYDIS_MNEMONIC_FIMUL: case ZYDIS_MNEMONIC_FISUB: case ZYDIS_MNEMONIC_FISUBR:
    case ZYDIS_MNEMONIC_FIDIV: case ZYDIS_MNEMONIC_FIDIVR: case ZYDIS_MNEMONIC_FCMOVB: case ZYDIS_MNEMONIC_FCMOVE: case ZYDIS_MNEMONIC_FCMOVBE:
    case ZYDIS_MNEMONIC_FCMOVU: case ZYDIS_MNEMONIC_FCMOVNB: case ZYDIS_MNEMONIC_FCMOVNE: case ZYDIS_MNEMONIC_FCMOVNBE: case ZYDIS_MNEMONIC_FCMOVNU:
    case ZYDIS_MNEMONIC_FNINIT: case ZYDIS_MNEMONIC_FNCLEX: case ZYDIS_MNEMONIC_FNOP: case ZYDIS_MNEMONIC_FWAIT:
        return true;
    default:
        return false;
    }
}

bool IsGather(ZydisMnemonic mnemonic) {
    switch (mnemonic) {
    case ZYDIS_MNEMONIC_VGATHERDPS: case ZYDIS_MNEMONIC_VGATHERDPD: case ZYDIS_MNEMONIC_VGATHERQPS: case ZYDIS_MNEMONIC_VGATHERQPD:
    case ZYDIS_MNEMONIC_VPGATHERDD: case ZYDIS_MNEMONIC_VPGATHERDQ: case ZYDIS_MNEMONIC_VPGATHERQD: case ZYDIS_MNEMONIC_VPGATHERQQ:
        return true;
    default:
        return false;
    }
}

bool GatherUsesWideIndex(ZydisMnemonic mnemonic) {
    return mnemonic == ZYDIS_MNEMONIC_VGATHERQPS || mnemonic == ZYDIS_MNEMONIC_VGATHERQPD || mnemonic == ZYDIS_MNEMONIC_VPGATHERQD ||
        mnemonic == ZYDIS_MNEMONIC_VPGATHERQQ;
}

bool GatherUsesWideData(ZydisMnemonic mnemonic) {
    return mnemonic == ZYDIS_MNEMONIC_VGATHERDPD || mnemonic == ZYDIS_MNEMONIC_VGATHERQPD || mnemonic == ZYDIS_MNEMONIC_VPGATHERDQ ||
        mnemonic == ZYDIS_MNEMONIC_VPGATHERQQ;
}

bool IsMemory(const ZydisDecodedOperand& operand) {
    return operand.type == ZYDIS_OPERAND_TYPE_MEMORY && operand.mem.type != ZYDIS_MEMOP_TYPE_AGEN;
}

std::string Condition(ZydisMnemonic mnemonic) {
    switch (mnemonic) {
    case ZYDIS_MNEMONIC_JO: case ZYDIS_MNEMONIC_SETO: case ZYDIS_MNEMONIC_CMOVO: return "flags.of";
    case ZYDIS_MNEMONIC_JNO: case ZYDIS_MNEMONIC_SETNO: case ZYDIS_MNEMONIC_CMOVNO: return "!flags.of";
    case ZYDIS_MNEMONIC_JB: case ZYDIS_MNEMONIC_SETB: case ZYDIS_MNEMONIC_CMOVB: return "flags.cf";
    case ZYDIS_MNEMONIC_JNB: case ZYDIS_MNEMONIC_SETNB: case ZYDIS_MNEMONIC_CMOVNB: return "!flags.cf";
    case ZYDIS_MNEMONIC_JZ: case ZYDIS_MNEMONIC_SETZ: case ZYDIS_MNEMONIC_CMOVZ: return "flags.zf";
    case ZYDIS_MNEMONIC_JNZ: case ZYDIS_MNEMONIC_SETNZ: case ZYDIS_MNEMONIC_CMOVNZ: return "!flags.zf";
    case ZYDIS_MNEMONIC_JBE: case ZYDIS_MNEMONIC_SETBE: case ZYDIS_MNEMONIC_CMOVBE: return "(flags.cf || flags.zf)";
    case ZYDIS_MNEMONIC_JNBE: case ZYDIS_MNEMONIC_SETNBE: case ZYDIS_MNEMONIC_CMOVNBE: return "!(flags.cf || flags.zf)";
    case ZYDIS_MNEMONIC_JS: case ZYDIS_MNEMONIC_SETS: case ZYDIS_MNEMONIC_CMOVS: return "flags.sf";
    case ZYDIS_MNEMONIC_JNS: case ZYDIS_MNEMONIC_SETNS: case ZYDIS_MNEMONIC_CMOVNS: return "!flags.sf";
    case ZYDIS_MNEMONIC_JP: case ZYDIS_MNEMONIC_SETP: case ZYDIS_MNEMONIC_CMOVP: return "flags.pf";
    case ZYDIS_MNEMONIC_JNP: case ZYDIS_MNEMONIC_SETNP: case ZYDIS_MNEMONIC_CMOVNP: return "!flags.pf";
    case ZYDIS_MNEMONIC_JL: case ZYDIS_MNEMONIC_SETL: case ZYDIS_MNEMONIC_CMOVL: return "(flags.sf != flags.of)";
    case ZYDIS_MNEMONIC_JNL: case ZYDIS_MNEMONIC_SETNL: case ZYDIS_MNEMONIC_CMOVNL: return "(flags.sf == flags.of)";
    case ZYDIS_MNEMONIC_JLE: case ZYDIS_MNEMONIC_SETLE: case ZYDIS_MNEMONIC_CMOVLE: return "(flags.zf || flags.sf != flags.of)";
    case ZYDIS_MNEMONIC_JNLE: case ZYDIS_MNEMONIC_SETNLE: case ZYDIS_MNEMONIC_CMOVNLE: return "(!flags.zf && flags.sf == flags.of)";
    case ZYDIS_MNEMONIC_JRCXZ: return "(r1 == 0)";
    case ZYDIS_MNEMONIC_JECXZ: return "(static_cast<std::uint32_t>(r1) == 0)";
    default: return {};
    }
}

bool IsConditionalJump(ZydisMnemonic mnemonic) {
    switch (mnemonic) {
    case ZYDIS_MNEMONIC_JO: case ZYDIS_MNEMONIC_JNO: case ZYDIS_MNEMONIC_JB: case ZYDIS_MNEMONIC_JNB:
    case ZYDIS_MNEMONIC_JZ: case ZYDIS_MNEMONIC_JNZ: case ZYDIS_MNEMONIC_JBE: case ZYDIS_MNEMONIC_JNBE:
    case ZYDIS_MNEMONIC_JS: case ZYDIS_MNEMONIC_JNS: case ZYDIS_MNEMONIC_JP: case ZYDIS_MNEMONIC_JNP:
    case ZYDIS_MNEMONIC_JL: case ZYDIS_MNEMONIC_JNL: case ZYDIS_MNEMONIC_JLE: case ZYDIS_MNEMONIC_JNLE:
    case ZYDIS_MNEMONIC_JRCXZ: case ZYDIS_MNEMONIC_JECXZ:
        return true;
    default:
        return false;
    }
}

std::string FunctionName(std::uint64_t address) {
    return std::format("F_{:x}", address);
}

std::string LabelName(std::uint64_t address) {
    return std::format("L_{:x}", address);
}

class FunctionEmitter {
public:
    FunctionEmitter(const ElfImage& image, const std::vector<std::uint64_t>& starts, const ImageSymbol& function, TranslationReport& report,
                    const JumpImports& jumps, std::ostream& output, const TranslationTarget& target = {}, const TranslationProgress* progress = nullptr)
        : image_(image), starts_(starts), function_(function), report_(report), jumps_(jumps), out_(output), target_(target), progress_(progress) {}

    std::size_t Labels() const {
        return indirectJump_ ? instructionCount_ : labels_.size();
    }

    void Emit(const char* linkage = "static ", bool localDeclarations = false) {
        localDeclarations_ = localDeclarations;
        Decode();
        Analyze();
        out_ << linkage << "void " << FunctionName(function_.address) << "(rx::GuestContext* ctx) {\n";
        for (int index = 0; index < 16; ++index) {
            if (usedGpr_ & (1u << index)) out_ << std::format("    std::uint64_t r{0} = ctx->gpr[{0}];\n", index);
            if (usedVector_ & (1u << index)) out_ << std::format("    rx::V128 v{0} = rx::ContextVector(ctx, {0});\n", index);
            if (usedUpper_ & (1u << index)) out_ << std::format("    rx::V128 h{0} = rx::ContextUpper(ctx, {0});\n", index);
        }
        out_ << "    rx::Flags flags;\n";
        out_ << "    flags.cf = (ctx->rflags & 0x1) != 0; flags.pf = (ctx->rflags & 0x4) != 0; flags.af = (ctx->rflags & 0x10) != 0; flags.zf = (ctx->rflags & 0x40) != 0; "
                "flags.sf = (ctx->rflags & 0x80) != 0; flags.of = (ctx->rflags & 0x800) != 0;\n";
        out_ << "    static_cast<void>(flags);\n";
        const bool indirect = indirectJump_;
        if (indirect) out_ << "    std::uint64_t rx_jump_target = 0;\n    std::uint64_t rx_jump_source = 0;\n";
        const auto bytes = image_.Bytes(function_.address, function_.size);
        ZydisDecoder decoder;
        ZydisDecoderInit(&decoder, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64);
        std::uint64_t offset = 0;
        std::size_t labelIndex = 0;
        std::optional<Decoded> last;
        for (std::size_t index = 0; index < instructionCount_; ++index) {
            Decoded decoded;
            decoded.address = function_.address + offset;
            if (ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, bytes.data() + offset, bytes.size() - static_cast<std::size_t>(offset),
                                                   &decoded.instruction, decoded.operands)))
                throw std::runtime_error(std::format("function {:#x} decoded inconsistently during emission", function_.address));
            if (indirect || (labelIndex < labels_.size() && labels_[labelIndex] == decoded.address)) {
                out_ << LabelName(decoded.address) << ":;\n";
                if (!indirect) ++labelIndex;
            }
            EmitInstruction(decoded);
            offset += decoded.instruction.length;
            last = decoded;
            if (progress_ && *progress_ && (index + 1) % 16384 == 0)
                (*progress_)(std::format("emitted function {:#x}: {} instructions", function_.address, index + 1));
        }
        if ((undecodable_ == 0 && offset != bytes.size()) || (undecodable_ != 0 && function_.address + offset != undecodable_))
            throw std::runtime_error(std::format("function {:#x} decoded inconsistently at the end of emission", function_.address));
        if (!indirect && labelIndex != labels_.size())
            throw std::runtime_error(std::format("function {:#x} branch target did not match a decoded instruction boundary", function_.address));
        const std::uint64_t end = last ? last->Next() : function_.address;
        if (undecodable_ != 0) {
            ++report_.unsupported["(undecodable bytes)"];
            ++report_.unsupportedInstructions;
            Line(std::format("{}rx::Unimplemented(ctx, rx_module_base + {}, \"undecodable bytes\");", SyncOut(), Literal(undecodable_)));
        } else if (!last || !IsTerminator(*last)) {
            EmitTransfer(end, end);
        }
        if (indirect) {
            out_ << "rx_indirect:;\n";
            Line("switch (rx_jump_target - rx_module_base) {");
            std::uint64_t dispatchOffset = 0;
            while (dispatchOffset < bytes.size()) {
                Decoded dispatch;
                dispatch.address = function_.address + dispatchOffset;
                if (ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, bytes.data() + dispatchOffset,
                                                       bytes.size() - static_cast<std::size_t>(dispatchOffset),
                                                       &dispatch.instruction, dispatch.operands))) break;
                Line(std::format("case {}: goto {};", Literal(dispatch.address), LabelName(dispatch.address)));
                dispatchOffset += dispatch.instruction.length;
            }
            Line(std::format("default: {}rx::Dispatch(ctx, rx_jump_source, rx_jump_target); return;", SyncOut()));
            Line("}");
        }
        out_ << "}\n\n";
    }

private:
    void Decode() {
        ZydisDecoder decoder;
        ZydisDecoderInit(&decoder, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64);
        if (function_.size > UINT64_MAX - function_.address) throw std::runtime_error("function address range overflows");
        const auto bytes = image_.Bytes(function_.address, function_.size);
        if (function_.size > std::numeric_limits<std::size_t>::max() || bytes.size() != static_cast<std::size_t>(function_.size))
            throw std::runtime_error(std::format("function {:#x} is not fully backed by file data in its ELF load segment", function_.address));
        std::uint64_t offset = 0;
        instructionCount_ = 0;
        while (offset < bytes.size()) {
            Decoded decoded;
            decoded.address = function_.address + offset;
            if (ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, bytes.data() + offset, bytes.size() - offset, &decoded.instruction, decoded.operands))) {
                undecodable_ = decoded.address;
                break;
            }
            offset += decoded.instruction.length;
            ++instructionCount_;
            if (progress_ && *progress_ && instructionCount_ % 16384 == 0)
                (*progress_)(std::format("decoded function {:#x}: {} instructions", function_.address, instructionCount_));
        }
        report_.instructions += instructionCount_;
    }

    void Note(ZydisRegister reg, bool written, bool vex) {
        if (const int index = GprIndex(reg); index >= 0) {
            usedGpr_ |= 1u << index;
            if (written) writtenGpr_ |= 1u << index;
        }
        if (const int index = VectorIndex(reg); index >= 0) {
            usedVector_ |= 1u << index;
            if (written) writtenVector_ |= 1u << index;
            if (vex) {
                usedUpper_ |= 1u << index;
                if (written) writtenUpper_ |= 1u << index;
            }
        }
    }

    void Analyze() {
        usedGpr_ = writtenGpr_ = 1u << 4;
        labels_.clear();
        indirectJump_ = false;
        const auto bytes = image_.Bytes(function_.address, function_.size);
        ZydisDecoder decoder;
        ZydisDecoderInit(&decoder, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64);
        std::uint64_t offset = 0;
        for (std::size_t instructionIndex = 0; instructionIndex < instructionCount_; ++instructionIndex) {
            Decoded decoded;
            decoded.address = function_.address + offset;
            if (ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, bytes.data() + offset, bytes.size() - static_cast<std::size_t>(offset),
                                                   &decoded.instruction, decoded.operands)))
                throw std::runtime_error(std::format("function {:#x} decoded inconsistently during analysis", function_.address));
            offset += decoded.instruction.length;
            const bool vex = decoded.instruction.encoding == ZYDIS_INSTRUCTION_ENCODING_VEX;
            for (unsigned index = 0; index < decoded.instruction.operand_count; ++index) {
                const auto& operand = decoded.Op(index);
                if (operand.type == ZYDIS_OPERAND_TYPE_REGISTER) {
                    Note(operand.reg.value, (operand.actions & ZYDIS_OPERAND_ACTION_MASK_WRITE) != 0, vex);
                } else if (operand.type == ZYDIS_OPERAND_TYPE_MEMORY) {
                    Note(operand.mem.base, false, false);
                    Note(operand.mem.index, false, false);
                }
            }
            const auto mnemonic = decoded.instruction.mnemonic;
            if (StringWidth(decoded) != 0) {
                for (const int index : {0, 1, 6, 7}) usedGpr_ |= 1u << index;
                for (const int index : {0, 1, 6, 7}) writtenGpr_ |= 1u << index;
            }
            if (mnemonic == ZYDIS_MNEMONIC_VZEROUPPER || mnemonic == ZYDIS_MNEMONIC_VZEROALL) {
                usedUpper_ = writtenUpper_ = 0xFFFF;
                if (mnemonic == ZYDIS_MNEMONIC_VZEROALL) usedVector_ = writtenVector_ = 0xFFFF;
            }
            if ((IsConditionalJump(mnemonic) || mnemonic == ZYDIS_MNEMONIC_JMP) && decoded.Op(0).type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
                std::uint64_t target = 0;
                ZydisCalcAbsoluteAddress(&decoded.instruction, &decoded.Op(0), decoded.address, &target);
                const auto end = function_.address + function_.size;
                if (target >= function_.address && target < end) labels_.push_back(target);
            }
            if (mnemonic == ZYDIS_MNEMONIC_JMP && decoded.Op(0).type != ZYDIS_OPERAND_TYPE_IMMEDIATE) indirectJump_ = true;
            if (IsGather(mnemonic) && decoded.Visible() == 3 && IsVector(decoded.Op(0)) && IsVector(decoded.Op(2))) {
                const ZydisRegister gatherIndex = IsMemory(decoded.Op(1)) ? decoded.Op(1).mem.index : decoded.Op(1).reg.value;
                const int index = VectorIndex(gatherIndex);
                usedVector_ |= 1u << VectorIndex(decoded.Op(2).reg.value);
                writtenVector_ |= (1u << VectorIndex(decoded.Op(0).reg.value)) | (1u << VectorIndex(decoded.Op(2).reg.value));
                if (index >= 0 && ZydisRegisterGetWidth(ZYDIS_MACHINE_MODE_LONG_64, gatherIndex) == 256) usedUpper_ |= 1u << index;
            }
            if (mnemonic == ZYDIS_MNEMONIC_MWAITX) usedGpr_ |= (1u << 1) | (1u << 3);
            if (mnemonic == ZYDIS_MNEMONIC_MWAIT) usedGpr_ |= 1u << 1;
            if (progress_ && *progress_ && (instructionIndex + 1) % 16384 == 0)
                (*progress_)(std::format("analyzed function {:#x}: {} instructions", function_.address, instructionIndex + 1));
        }
        std::sort(labels_.begin(), labels_.end());
        labels_.erase(std::unique(labels_.begin(), labels_.end()), labels_.end());
        std::size_t labelIndex = 0;
        auto labelOutput = labels_.begin();
        offset = 0;
        while (offset < bytes.size() && labelIndex < labels_.size()) {
            Decoded decoded;
            decoded.address = function_.address + offset;
            if (ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, bytes.data() + offset, bytes.size() - static_cast<std::size_t>(offset),
                                                   &decoded.instruction, decoded.operands))) break;
            while (labelIndex < labels_.size() && labels_[labelIndex] < decoded.address) ++labelIndex;
            if (labelIndex < labels_.size() && labels_[labelIndex] == decoded.address) {
                *labelOutput++ = labels_[labelIndex];
                ++labelIndex;
            }
            offset += decoded.instruction.length;
        }
        labels_.erase(labelOutput, labels_.end());
        if (undecodable_) usedGpr_ = writtenGpr_ = 0xFFFF;
    }

    static bool IsTerminator(const Decoded& decoded) {
        const auto mnemonic = decoded.instruction.mnemonic;
        return mnemonic == ZYDIS_MNEMONIC_RET || mnemonic == ZYDIS_MNEMONIC_JMP || mnemonic == ZYDIS_MNEMONIC_UD2 ||
            mnemonic == ZYDIS_MNEMONIC_HLT || mnemonic == ZYDIS_MNEMONIC_INT3;
    }

    std::string SyncOut() const {
        std::string text;
        for (int index = 0; index < 16; ++index) {
            if (writtenGpr_ & (1u << index)) text += std::format("ctx->gpr[{0}] = r{0}; ", index);
            if (writtenVector_ & (1u << index)) text += std::format("rx::SetContextVector(ctx, {0}, v{0}); ", index);
            if (writtenUpper_ & (1u << index)) text += std::format("rx::SetContextUpper(ctx, {0}, h{0}); ", index);
        }
        text += "ctx->rflags = (ctx->rflags & ~0x8D5ull) | (flags.cf ? 0x1ull : 0) | (flags.pf ? 0x4ull : 0) | (flags.af ? 0x10ull : 0) | (flags.zf ? 0x40ull : 0) | (flags.sf ? 0x80ull : 0) | (flags.of ? 0x800ull : 0); ";
        return text;
    }

    std::string SyncIn() const {
        std::string text;
        for (int index = 0; index < 16; ++index) {
            if ((usedGpr_ & CallerSavedGpr & (1u << index)) != 0) text += std::format("r{0} = ctx->gpr[{0}]; ", index);
            if ((usedVector_ & ReturnVectors & (1u << index)) != 0) text += std::format("v{0} = rx::ContextVector(ctx, {0}); ", index);
            if ((usedUpper_ & ReturnVectors & (1u << index)) != 0) text += std::format("h{0} = rx::ContextUpper(ctx, {0}); ", index);
        }
        return text;
    }

    static constexpr std::uint32_t CallerSavedGpr = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 4) | (1u << 6) | (1u << 7) | (1u << 8) | (1u << 9) |
        (1u << 10) | (1u << 11);
    static constexpr std::uint32_t ReturnVectors = (1u << 0) | (1u << 1);

    std::string Address(const Decoded& decoded) const {
        return "rx_module_base + " + Literal(decoded.address);
    }

    void Line(const std::string& text) {
        out_ << "    " << text << "\n";
    }

    void Unsupported(const Decoded& decoded, std::string_view reason = {}) {
        char text[96];
        ZydisFormatter formatter;
        ZydisFormatterInit(&formatter, ZYDIS_FORMATTER_STYLE_INTEL);
        ZydisFormatterFormatInstruction(&formatter, &decoded.instruction, decoded.operands, decoded.instruction.operand_count_visible,
            text, sizeof(text), decoded.address, nullptr);
        std::string key = ZydisMnemonicGetString(decoded.instruction.mnemonic);
        if (!reason.empty()) key += std::string(" (") + std::string(reason) + ")";
        ++report_.unsupported[key];
        ++report_.unsupportedInstructions;
        std::string escaped;
        for (const char character : std::string_view(text)) {
            if (character == '"' || character == '\\') escaped += '\\';
            escaped += character;
        }
        Line(std::format("{}rx::Unimplemented(ctx, {}, \"{}\");", SyncOut(), Address(decoded), escaped));
    }

    std::string ReadGpr(ZydisRegister reg) const {
        const int index = GprIndex(reg);
        const unsigned bits = ZydisRegisterGetWidth(ZYDIS_MACHINE_MODE_LONG_64, reg);
        if (IsHighByte(reg)) return std::format("static_cast<std::uint8_t>(r{} >> 8)", index);
        if (bits == 64) return std::format("r{}", index);
        return std::format("static_cast<{}>(r{})", Unsigned(bits), index);
    }

    std::string WriteGpr(ZydisRegister reg, const std::string& value) const {
        const int index = GprIndex(reg);
        const unsigned bits = ZydisRegisterGetWidth(ZYDIS_MACHINE_MODE_LONG_64, reg);
        if (IsHighByte(reg)) {
            return std::format("r{0} = (r{0} & ~0xFF00ull) | (static_cast<std::uint64_t>(static_cast<std::uint8_t>({1})) << 8);", index, value);
        }
        switch (bits) {
        case 64: return std::format("r{} = static_cast<std::uint64_t>({});", index, value);
        case 32: return std::format("r{} = static_cast<std::uint32_t>({});", index, value);
        case 16: return std::format("r{0} = (r{0} & ~0xFFFFull) | static_cast<std::uint16_t>({1});", index, value);
        case 8: return std::format("r{0} = (r{0} & ~0xFFull) | static_cast<std::uint8_t>({1});", index, value);
        default: throw std::logic_error("unexpected register width");
        }
    }

    std::string EffectiveAddress(const Decoded& decoded, const ZydisDecodedOperand& operand) const {
        const auto& memory = operand.mem;
        std::string address;
        if (memory.base == ZYDIS_REGISTER_RIP) {
            address = "rx_module_base + " + Literal(decoded.Next());
        } else if (memory.base != ZYDIS_REGISTER_NONE) {
            address = std::format("static_cast<std::uint64_t>({})", ReadGpr(memory.base));
        }
        if (memory.index != ZYDIS_REGISTER_NONE) {
            const std::string index = std::format("static_cast<std::uint64_t>({})", ReadGpr(memory.index));
            const std::string scaled = memory.scale > 1 ? std::format("{} * {}", index, memory.scale) : index;
            address = address.empty() ? scaled : address + " + " + scaled;
        }
        if (memory.disp.has_displacement && memory.disp.value != 0) {
            const std::string displacement = Literal(static_cast<std::uint64_t>(memory.disp.value));
            address = address.empty() ? displacement : address + " + " + displacement;
        }
        if (address.empty()) address = "0ull";
        if (decoded.instruction.address_width == 32) address = std::format("static_cast<std::uint32_t>({})", address);
        if (memory.segment == ZYDIS_REGISTER_FS) address = std::format("ctx->fsBase + ({})", address);
        if (memory.segment == ZYDIS_REGISTER_GS) address = std::format("ctx->gsBase + ({})", address);
        return address;
    }

    std::string Immediate(const ZydisDecodedOperand& operand, unsigned bits) const {
        const std::uint64_t value = operand.imm.is_signed ? static_cast<std::uint64_t>(operand.imm.value.s) : operand.imm.value.u;
        return std::format("static_cast<{}>({})", Unsigned(bits), Literal(value & Mask(bits)));
    }

    bool LoadsApplicationAreaEnd(const Decoded& decoded) const {
        const auto& source = decoded.Op(1);
        return target_.applicationAreaEnd != ConsoleApplicationAreaEnd && decoded.instruction.operand_width == 64 && IsGpr(decoded.Op(0)) &&
            source.type == ZYDIS_OPERAND_TYPE_IMMEDIATE && source.imm.value.u == ConsoleApplicationAreaEnd;
    }

    const ConstantChange* PlannedChange(const Decoded& decoded) const {
        const auto found = target_.constants.find(decoded.address);
        if (found == target_.constants.end()) return nullptr;
        const auto& source = decoded.Op(1);
        if (decoded.instruction.operand_width != 64 || !IsGpr(decoded.Op(0)) || source.type != ZYDIS_OPERAND_TYPE_IMMEDIATE ||
            source.imm.value.u != found->second.expected)
            throw std::runtime_error(std::format("memory plan: the instruction at {:#x} does not load {:#x}", decoded.address, found->second.expected));
        return &found->second;
    }

    static bool IsStack(const ZydisDecodedOperand& operand) {
        return operand.mem.base == ZYDIS_REGISTER_RSP && operand.mem.segment != ZYDIS_REGISTER_FS && operand.mem.segment != ZYDIS_REGISTER_GS;
    }

    std::string Read(const ZydisDecodedOperand& operand, unsigned bits) const {
        switch (operand.type) {
        case ZYDIS_OPERAND_TYPE_REGISTER:
            return std::format("static_cast<{}>({})", Unsigned(bits), ReadGpr(operand.reg.value));
        case ZYDIS_OPERAND_TYPE_MEMORY:
            return std::format("rx::{}<{}>(ea)", IsStack(operand) ? "Load" : "LoadShared", Unsigned(bits));
        case ZYDIS_OPERAND_TYPE_IMMEDIATE:
            return Immediate(operand, bits);
        default:
            throw std::logic_error("unreadable operand");
        }
    }

    std::string Write(const ZydisDecodedOperand& operand, unsigned bits, const std::string& value) const {
        switch (operand.type) {
        case ZYDIS_OPERAND_TYPE_REGISTER:
            return WriteGpr(operand.reg.value, value);
        case ZYDIS_OPERAND_TYPE_MEMORY:
            return std::format("rx::{}<{}>(ea, static_cast<{}>({}));", IsStack(operand) ? "Store" : "StoreShared", Unsigned(bits), Unsigned(bits), value);
        default:
            throw std::logic_error("unwritable operand");
        }
    }

    bool SupportedOperands(const Decoded& decoded) const {
        for (unsigned index = 0; index < decoded.Visible(); ++index) {
            const auto& operand = decoded.Op(index);
            if (operand.type == ZYDIS_OPERAND_TYPE_REGISTER && !IsGpr(operand) && !IsVector(operand) && !IsSt(operand)) return false;
            if (operand.type == ZYDIS_OPERAND_TYPE_MEMORY && operand.mem.index != ZYDIS_REGISTER_NONE && GprIndex(operand.mem.index) < 0 &&
                (!IsGather(decoded.instruction.mnemonic) || VectorIndex(operand.mem.index) < 0)) return false;
            if (operand.type == ZYDIS_OPERAND_TYPE_MEMORY && operand.mem.segment != ZYDIS_REGISTER_DS && operand.mem.segment != ZYDIS_REGISTER_SS &&
                operand.mem.segment != ZYDIS_REGISTER_ES && operand.mem.segment != ZYDIS_REGISTER_CS && operand.mem.segment != ZYDIS_REGISTER_FS &&
                operand.mem.segment != ZYDIS_REGISTER_GS && operand.mem.segment != ZYDIS_REGISTER_NONE) {
                return false;
            }
        }
        return true;
    }

    std::optional<std::uint64_t> PltSlot(std::uint64_t target) const {
        if (!image_.IsExecutable(target)) return std::nullopt;
        const auto bytes = image_.Bytes(target, 32);
        ZydisDecoder decoder;
        ZydisDecoderInit(&decoder, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64);
        Decoded decoded;
        std::uint64_t offset = 0;
        for (int step = 0; step < 2; ++step) {
            if (ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, bytes.data() + offset, bytes.size() - offset, &decoded.instruction, decoded.operands))) return std::nullopt;
            decoded.address = target + offset;
            if (decoded.instruction.mnemonic == ZYDIS_MNEMONIC_ENDBR64 && step == 0) {
                offset += decoded.instruction.length;
                continue;
            }
            const auto& operand = decoded.Op(0);
            if (decoded.instruction.mnemonic != ZYDIS_MNEMONIC_JMP || operand.type != ZYDIS_OPERAND_TYPE_MEMORY || operand.mem.base != ZYDIS_REGISTER_RIP ||
                operand.mem.index != ZYDIS_REGISTER_NONE) {
                return std::nullopt;
            }
            return decoded.Next() + static_cast<std::uint64_t>(operand.mem.disp.value);
        }
        return std::nullopt;
    }

    std::optional<JumpImport> JumpImportAt(std::uint64_t slot) const {
        const auto found = jumps_.find(slot);
        if (found == jumps_.end()) return std::nullopt;
        return found->second;
    }

    std::optional<JumpImport> JumpImportOf(std::uint64_t target) const {
        if (const auto slot = PltSlot(target)) return JumpImportAt(*slot);
        return std::nullopt;
    }

    std::string ReloadAll() const {
        std::string text;
        for (int index = 0; index < 16; ++index) {
            if (usedGpr_ & (1u << index)) text += std::format("r{0} = ctx->gpr[{0}]; ", index);
            if (usedVector_ & (1u << index)) text += std::format("v{0} = rx::ContextVector(ctx, {0}); ", index);
            if (usedUpper_ & (1u << index)) text += std::format("h{0} = rx::ContextUpper(ctx, {0}); ", index);
        }
        return text;
    }

    void EmitJumpImport(JumpImport kind, const std::string& returnAddress) {
        if (kind == JumpImport::LongJump) {
            Line(std::format("{}rx::GuestLongJump(ctx, ctx->gpr[rx::Rdi], static_cast<std::int32_t>(ctx->gpr[rx::Rsi]));", SyncOut()));
            return;
        }
        Line("{");
        Line(std::format("{}const std::uint64_t rx_jump_buffer = ctx->gpr[rx::Rdi];", SyncOut()));
        Line(std::format("rx::GuestSetJump(ctx, rx_jump_buffer, {});", returnAddress));
        Line(std::format("if (rx_host_setjmp(rx::JumpAnchorFor(ctx, rx_jump_buffer)) != 0) {{ {}}} else {{ ctx->gpr[rx::Rax] = 0; {}}}", ReloadAll(), SyncIn()));
        Line("}");
    }

    std::string TargetOf(std::uint64_t target) const {
        if (const auto slot = PltSlot(target)) return std::format("rx::Load<std::uint64_t>(rx_module_base + {})", Literal(*slot));
        return "rx_module_base + " + Literal(target);
    }

    bool localDeclarations_ = false;

    void DeclareTarget(std::uint64_t target) {
        if (localDeclarations_) Line(std::format("[[gnu::visibility(\"hidden\")]] void {}(rx::GuestContext*);", FunctionName(target)));
    }

    void EmitTransfer(std::uint64_t source, std::uint64_t target) {
        if (std::binary_search(labels_.begin(), labels_.end(), target)) {
            Line("goto " + LabelName(target) + ";");
        } else if (std::binary_search(starts_.begin(), starts_.end(), target)) {
            DeclareTarget(target);
            Line(std::format("{}{}(ctx); return;", SyncOut(), FunctionName(target)));
        } else if (JumpImportOf(target) == JumpImport::LongJump) {
            EmitJumpImport(JumpImport::LongJump, {});
        } else if (PltSlot(target)) {
            Line(std::format("{}rx::Dispatch(ctx, rx_module_base + {}, {}); return;", SyncOut(), Literal(source), TargetOf(target)));
        } else {
            Line(std::format("{}rx::Dispatch(ctx, rx_module_base + {}, rx_module_base + {}); return;", SyncOut(), Literal(source), Literal(target)));
        }
    }

    void EmitCall(const Decoded& decoded) {
        const auto& operand = decoded.Op(0);
        const std::string returnAddress = "rx_module_base + " + Literal(decoded.Next());
        if (operand.type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
            std::uint64_t target = 0;
            ZydisCalcAbsoluteAddress(&decoded.instruction, &operand, decoded.address, &target);
            if (const auto jump = JumpImportOf(target)) {
                EmitJumpImport(*jump, returnAddress);
                return;
            }
            Line(std::format("r4 -= 8; rx::Store<std::uint64_t>(r4, {});", returnAddress));
            if (std::binary_search(starts_.begin(), starts_.end(), target)) {
                DeclareTarget(target);
                Line(std::format("{}{}(ctx); {}", SyncOut(), FunctionName(target), SyncIn()));
            } else {
                Line(std::format("{}rx::Dispatch(ctx, {}, {}); {}", SyncOut(), Address(decoded), TargetOf(target), SyncIn()));
            }
            return;
        }
        if (operand.type == ZYDIS_OPERAND_TYPE_MEMORY && operand.mem.base == ZYDIS_REGISTER_RIP && operand.mem.index == ZYDIS_REGISTER_NONE) {
            if (const auto jump = JumpImportAt(decoded.Next() + static_cast<std::uint64_t>(operand.mem.disp.value))) {
                EmitJumpImport(*jump, returnAddress);
                return;
            }
        }
        Line(std::format("const std::uint64_t target = {};", Read(operand, 64)));
        Line(std::format("r4 -= 8; rx::Store<std::uint64_t>(r4, {});", returnAddress));
        Line(std::format("{}rx::Dispatch(ctx, {}, target); {}", SyncOut(), Address(decoded), SyncIn()));
    }

    void EmitJump(const Decoded& decoded) {
        const auto& operand = decoded.Op(0);
        if (operand.type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
            std::uint64_t target = 0;
            ZydisCalcAbsoluteAddress(&decoded.instruction, &operand, decoded.address, &target);
            EmitTransfer(decoded.address, target);
            return;
        }
        if (operand.type == ZYDIS_OPERAND_TYPE_MEMORY && operand.mem.base == ZYDIS_REGISTER_RIP && operand.mem.index == ZYDIS_REGISTER_NONE &&
            JumpImportAt(decoded.Next() + static_cast<std::uint64_t>(operand.mem.disp.value)) == JumpImport::LongJump) {
            EmitJumpImport(JumpImport::LongJump, {});
            return;
        }
        Line(std::format("rx_jump_target = {};", Read(operand, 64)));
        Line(std::format("rx_jump_source = {};", Address(decoded)));
        Line("goto rx_indirect;");
    }

    void EmitVectorMove(const Decoded& decoded) {
        const auto& destination = decoded.Op(0);
        const auto& source = decoded.Op(1);
        if (IsVector(destination) && IsVector(source)) {
            Line(std::format("v{} = v{};", VectorIndex(destination.reg.value), VectorIndex(source.reg.value)));
        } else if (IsVector(destination) && IsMemory(source)) {
            Line(std::format("v{} = rx::LoadVector(ea);", VectorIndex(destination.reg.value)));
        } else if (IsMemory(destination) && IsVector(source)) {
            Line(std::format("rx::StoreVector(ea, v{});", VectorIndex(source.reg.value)));
        } else {
            Unsupported(decoded, "operands");
        }
    }

    void EmitScalarMove(const Decoded& decoded) {
        const auto& destination = decoded.Op(0);
        const auto& source = decoded.Op(1);
        const unsigned bits = decoded.instruction.mnemonic == ZYDIS_MNEMONIC_MOVD ? 32 : 64;
        if (IsVector(destination) && IsVector(source)) {
            Line(std::format("v{} = rx::V128{{v{}.lo, 0}};", VectorIndex(destination.reg.value), VectorIndex(source.reg.value)));
        } else if (IsVector(destination)) {
            Line(std::format("v{} = rx::V128{{static_cast<std::uint64_t>({}), 0}};", VectorIndex(destination.reg.value), Read(source, bits)));
        } else if (IsVector(source)) {
            Line(Write(destination, bits, std::format("static_cast<{}>(v{}.lo)", Unsigned(bits), VectorIndex(source.reg.value))));
        } else {
            Unsupported(decoded, "operands");
        }
    }

    void EmitVectorLogic(const Decoded& decoded, std::string_view operation, bool invertDestination) {
        const auto& destination = decoded.Op(0);
        const auto& source = decoded.Op(1);
        if (!IsVector(destination) || !(IsVector(source) || IsMemory(source))) {
            Unsupported(decoded, "operands");
            return;
        }
        const int target = VectorIndex(destination.reg.value);
        const std::string value = IsVector(source) ? std::format("v{}", VectorIndex(source.reg.value)) : "rx::LoadVector(ea)";
        Line(std::format("{{ const rx::V128 source = {}; v{} = rx::V128{{{}v{}.lo {} source.lo, {}v{}.hi {} source.hi}}; }}", value, target,
            invertDestination ? "~" : "", target, operation, invertDestination ? "~" : "", target, operation));
    }

    void EmitBinary(const Decoded& decoded, std::string_view helper, bool store) {
        const auto& destination = decoded.Op(0);
        const unsigned bits = destination.size;
        const std::string type = Unsigned(bits);
        const std::string value = std::format("rx::{}<{}>(flags, {}, {})", helper, type, Read(destination, bits), Read(decoded.Op(1), bits));
        if (store) Line(Write(destination, bits, value));
        else Line(value + ";");
    }

    void EmitLogic(const Decoded& decoded, std::string_view operation, bool store) {
        const auto& destination = decoded.Op(0);
        const unsigned bits = destination.size;
        const std::string type = Unsigned(bits);
        if (decoded.instruction.mnemonic == ZYDIS_MNEMONIC_XOR && IsGpr(destination) && IsGpr(decoded.Op(1)) &&
            destination.reg.value == decoded.Op(1).reg.value) {
            Line(Write(destination, bits, std::format("rx::Logic<{}>(flags, 0)", type)));
            return;
        }
        const std::string value = std::format("rx::Logic<{0}>(flags, static_cast<{0}>({1} {2} {3}))", type, Read(destination, bits), operation,
            Read(decoded.Op(1), bits));
        if (store) Line(Write(destination, bits, value));
        else Line(value + ";");
    }

    void EmitUnary(const Decoded& decoded, std::string_view helper) {
        const auto& destination = decoded.Op(0);
        const unsigned bits = destination.size;
        Line(Write(destination, bits, std::format("rx::{}<{}>(flags, {})", helper, Unsigned(bits), Read(destination, bits))));
    }

    void EmitShift(const Decoded& decoded, std::string_view helper) {
        const auto& destination = decoded.Op(0);
        const unsigned bits = destination.size;
        std::string count = "static_cast<std::uint8_t>(1)";
        if (decoded.Visible() > 1) count = Read(decoded.Op(1), 8);
        Line(Write(destination, bits, std::format("rx::{}<{}>(flags, {}, {})", helper, Unsigned(bits), Read(destination, bits), count)));
    }

    void EmitMultiply(const Decoded& decoded, bool isSigned) {
        const unsigned bits = decoded.Op(0).size;
        const std::string type = Unsigned(bits);
        const std::string helper = isSigned ? "Imul" : "Mul";
        if (bits == 8) {
            Line(std::format("{{ const auto product = rx::{}<std::uint8_t>(flags, static_cast<std::uint8_t>(r0), {}); "
                             "r0 = (r0 & ~0xFFFFull) | (static_cast<std::uint64_t>(product.high) << 8) | product.low; }}",
                helper, Read(decoded.Op(0), 8)));
            return;
        }
        Line(std::format("{{ const auto product = rx::{}<{}>(flags, static_cast<{}>(r0), {}); {} {} }}", helper, type, type, Read(decoded.Op(0), bits),
            WriteGpr(RegisterOf(0, bits), "product.low"), WriteGpr(RegisterOf(2, bits), "product.high")));
    }

    void EmitDivide(const Decoded& decoded, bool isSigned) {
        const unsigned bits = decoded.Op(0).size;
        const std::string type = Unsigned(bits);
        const std::string helper = isSigned ? "Idiv" : "Div";
        if (bits == 8) {
            Line(std::format("{{ const auto result = rx::{}<std::uint8_t>(ctx, {}, static_cast<std::uint8_t>(r0 >> 8), static_cast<std::uint8_t>(r0), {}); "
                             "r0 = (r0 & ~0xFFFFull) | (static_cast<std::uint64_t>(result.high) << 8) | result.low; }}",
                helper, Address(decoded), Read(decoded.Op(0), 8)));
            return;
        }
        Line(std::format("{{ const auto result = rx::{}<{}>(ctx, {}, static_cast<{}>(r2), static_cast<{}>(r0), {}); {} {} }}", helper, type, Address(decoded),
            type, type, Read(decoded.Op(0), bits), WriteGpr(RegisterOf(0, bits), "result.low"), WriteGpr(RegisterOf(2, bits), "result.high")));
    }

    static unsigned StringWidth(const Decoded& decoded) {
        if (decoded.instruction.encoding != ZYDIS_INSTRUCTION_ENCODING_LEGACY) return 0;
        for (unsigned index = 0; index < decoded.Visible(); ++index) {
            if (IsVector(decoded.Op(index))) return 0;
        }
        switch (decoded.instruction.mnemonic) {
        case ZYDIS_MNEMONIC_MOVSB: case ZYDIS_MNEMONIC_STOSB: case ZYDIS_MNEMONIC_LODSB: case ZYDIS_MNEMONIC_CMPSB: case ZYDIS_MNEMONIC_SCASB: return 8;
        case ZYDIS_MNEMONIC_MOVSW: case ZYDIS_MNEMONIC_STOSW: case ZYDIS_MNEMONIC_LODSW: case ZYDIS_MNEMONIC_CMPSW: case ZYDIS_MNEMONIC_SCASW: return 16;
        case ZYDIS_MNEMONIC_MOVSD: case ZYDIS_MNEMONIC_STOSD: case ZYDIS_MNEMONIC_LODSD: case ZYDIS_MNEMONIC_CMPSD: case ZYDIS_MNEMONIC_SCASD: return 32;
        case ZYDIS_MNEMONIC_MOVSQ: case ZYDIS_MNEMONIC_STOSQ: case ZYDIS_MNEMONIC_LODSQ: case ZYDIS_MNEMONIC_CMPSQ: case ZYDIS_MNEMONIC_SCASQ: return 64;
        default: return 0;
        }
    }

    bool EmitString(const Decoded& decoded) {
        const unsigned w = StringWidth(decoded);
        if (w == 0) return false;
        const std::string type = Unsigned(w);
        const auto attributes = decoded.instruction.attributes;
        const bool repeat = (attributes & (ZYDIS_ATTRIB_HAS_REP | ZYDIS_ATTRIB_HAS_REPE | ZYDIS_ATTRIB_HAS_REPNE)) != 0;
        const bool whileEqual = (attributes & ZYDIS_ATTRIB_HAS_REPNE) == 0;
        const std::string accumulator = std::format("static_cast<{}>(r0)", type);
        const std::string count = repeat ? "r1" : "single";
        const std::string prefix = repeat ? "" : "std::uint64_t single = 1; ";
        switch (decoded.instruction.mnemonic) {
        case ZYDIS_MNEMONIC_MOVSB: case ZYDIS_MNEMONIC_MOVSW: case ZYDIS_MNEMONIC_MOVSD: case ZYDIS_MNEMONIC_MOVSQ:
            Line(std::format("{{ {}rx::RepeatMove<{}>(r7, r6, {}); }}", prefix, type, count));
            return true;
        case ZYDIS_MNEMONIC_STOSB: case ZYDIS_MNEMONIC_STOSW: case ZYDIS_MNEMONIC_STOSD: case ZYDIS_MNEMONIC_STOSQ:
            Line(std::format("{{ {}rx::RepeatStore<{}>(r7, {}, {}); }}", prefix, type, count, accumulator));
            return true;
        case ZYDIS_MNEMONIC_CMPSB: case ZYDIS_MNEMONIC_CMPSW: case ZYDIS_MNEMONIC_CMPSD: case ZYDIS_MNEMONIC_CMPSQ:
            Line(std::format("{{ {}rx::RepeatCompare<{}>(flags, r7, r6, {}, {}); }}", prefix, type, count, whileEqual ? "true" : "false"));
            return true;
        case ZYDIS_MNEMONIC_SCASB: case ZYDIS_MNEMONIC_SCASW: case ZYDIS_MNEMONIC_SCASD: case ZYDIS_MNEMONIC_SCASQ:
            Line(std::format("{{ {}rx::RepeatScan<{}>(flags, r7, {}, {}, {}); }}", prefix, type, count, accumulator, whileEqual ? "true" : "false"));
            return true;
        case ZYDIS_MNEMONIC_LODSB: case ZYDIS_MNEMONIC_LODSW: case ZYDIS_MNEMONIC_LODSD: case ZYDIS_MNEMONIC_LODSQ:
            if (repeat) return false;
            Line(std::format("{{ const {0} value = rx::Load<{0}>(r6); r6 += {1}; {2} }}", type, w / 8, WriteGpr(w == 8 ? ZYDIS_REGISTER_AL : RegisterOf(0, w), "value")));
            return true;
        default:
            return false;
        }
    }

    static bool IsAtomic(const Decoded& decoded) {
        if ((decoded.instruction.attributes & ZYDIS_ATTRIB_HAS_LOCK) != 0) return true;
        switch (decoded.instruction.mnemonic) {
        case ZYDIS_MNEMONIC_XADD:
        case ZYDIS_MNEMONIC_CMPXCHG:
        case ZYDIS_MNEMONIC_CMPXCHG8B:
        case ZYDIS_MNEMONIC_CMPXCHG16B:
            return true;
        default:
            return false;
        }
    }

    static bool IsBitString(const Decoded& decoded) {
        switch (decoded.instruction.mnemonic) {
        case ZYDIS_MNEMONIC_BT:
        case ZYDIS_MNEMONIC_BTS:
        case ZYDIS_MNEMONIC_BTR:
        case ZYDIS_MNEMONIC_BTC:
            return IsMemory(decoded.Op(0)) && decoded.Op(1).type == ZYDIS_OPERAND_TYPE_REGISTER;
        default:
            return false;
        }
    }

    void EmitBitString(const Decoded& decoded) {
        const auto mnemonic = decoded.instruction.mnemonic;
        const unsigned w = decoded.Op(0).size;
        const std::string type = Unsigned(w);
        const bool locked = (decoded.instruction.attributes & ZYDIS_ATTRIB_HAS_LOCK) != 0;
        const std::string_view access = IsStack(decoded.Op(0)) ? "" : "Shared";
        Line(std::format("{{ const std::int64_t bit = static_cast<std::int{0}_t>({1}); const std::uint64_t at = ea + static_cast<std::uint64_t>((bit >> {2}) * {3}); "
                         "const {4} mask = static_cast<{4}>({4}{{1}} << (bit & {5}));",
            w, Read(decoded.Op(1), w), std::countr_zero(w), w / 8, type, w - 1));
        if (mnemonic == ZYDIS_MNEMONIC_BT) {
            Line(std::format("flags.cf = (rx::Load{}<{}>(at) & mask) != 0; }}", access, type));
        } else if (locked) {
            Line(std::format("const {0} old = rx::AtomicFetch<{0}, rx::AtomicOp::{1}>(at, {2}); flags.cf = (old & mask) != 0; }}", type,
                mnemonic == ZYDIS_MNEMONIC_BTS ? "Or" : mnemonic == ZYDIS_MNEMONIC_BTR ? "And" : "Xor",
                mnemonic == ZYDIS_MNEMONIC_BTR ? std::format("static_cast<{}>(~mask)", type) : "mask"));
        } else {
            Line(std::format("const {0} old = rx::Load{2}<{0}>(at); rx::Store{2}<{0}>(at, static_cast<{0}>({1})); flags.cf = (old & mask) != 0; }}", type,
                mnemonic == ZYDIS_MNEMONIC_BTS ? "old | mask" : mnemonic == ZYDIS_MNEMONIC_BTR ? "old & ~mask" : "old ^ mask", access));
        }
    }

    bool EmitAtomic(const Decoded& decoded) {
        const auto mnemonic = decoded.instruction.mnemonic;
        const auto& op0 = decoded.Op(0);
        const auto& op1 = decoded.Op(1);
        const unsigned w = op0.size;
        const std::string type = w <= 64 ? Unsigned(w) : std::string{};
        const bool memory = IsMemory(op0);
        const auto fetch = [&](std::string_view op, const std::string& value, const std::string& flagsLine) {
            Line(std::format("{{ const {0} value = {1}; const {0} old = rx::AtomicFetch<{0}, rx::AtomicOp::{2}>(ea, value); {3} }}", type, value, op, flagsLine));
        };
        const auto update = [&](const std::string& body, bool carry) {
            Line(std::format("{{ {0}rx::AtomicUpdate<{1}>(ea, [&]({1} value) {{ {2}return static_cast<{1}>({3}); }}); }}", carry ? "const bool carry = flags.cf; " : "", type,
                carry ? "flags.cf = carry; " : "", body));
        };
        switch (mnemonic) {
        case ZYDIS_MNEMONIC_ADD:
            if (!memory) return false;
            fetch("Add", Read(op1, w), std::format("rx::Add<{}>(flags, old, value);", type));
            return true;
        case ZYDIS_MNEMONIC_SUB:
            if (!memory) return false;
            fetch("Sub", Read(op1, w), std::format("rx::Sub<{}>(flags, old, value);", type));
            return true;
        case ZYDIS_MNEMONIC_AND:
        case ZYDIS_MNEMONIC_OR:
        case ZYDIS_MNEMONIC_XOR: {
            if (!memory) return false;
            const std::string op = mnemonic == ZYDIS_MNEMONIC_AND ? "And" : mnemonic == ZYDIS_MNEMONIC_OR ? "Or" : "Xor";
            const std::string symbol = mnemonic == ZYDIS_MNEMONIC_AND ? "&" : mnemonic == ZYDIS_MNEMONIC_OR ? "|" : "^";
            fetch(op, Read(op1, w), std::format("rx::Logic<{0}>(flags, static_cast<{0}>(old {1} value));", type, symbol));
            return true;
        }
        case ZYDIS_MNEMONIC_INC:
            if (!memory) return false;
            fetch("Add", "1", std::format("rx::Inc<{}>(flags, old);", type));
            return true;
        case ZYDIS_MNEMONIC_DEC:
            if (!memory) return false;
            fetch("Sub", "1", std::format("rx::Dec<{}>(flags, old);", type));
            return true;
        case ZYDIS_MNEMONIC_NEG:
            if (!memory) return false;
            update(std::format("rx::Neg<{}>(flags, value)", type), false);
            return true;
        case ZYDIS_MNEMONIC_NOT:
            if (!memory) return false;
            update("~value", false);
            return true;
        case ZYDIS_MNEMONIC_ADC:
        case ZYDIS_MNEMONIC_SBB: {
            if (!memory) return false;
            Line(std::format("{{ const {0} operand = {1};", type, Read(op1, w)));
            update(std::format("rx::{}<{}>(flags, value, operand)", mnemonic == ZYDIS_MNEMONIC_ADC ? "Adc" : "Sbb", type), true);
            Line("}");
            return true;
        }
        case ZYDIS_MNEMONIC_BTS:
        case ZYDIS_MNEMONIC_BTR:
        case ZYDIS_MNEMONIC_BTC: {
            if (!memory) return false;
            const std::string op = mnemonic == ZYDIS_MNEMONIC_BTS ? "Or" : mnemonic == ZYDIS_MNEMONIC_BTR ? "And" : "Xor";
            if (op1.type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
                const std::string mask = std::format("static_cast<{0}>({0}{{1}} << {1})", type, op1.imm.value.u & (w - 1));
                const std::string value = mnemonic == ZYDIS_MNEMONIC_BTR ? std::format("static_cast<{}>(~{})", type, mask) : mask;
                fetch(op, value, std::format("flags.cf = (old & {}) != 0;", mask));
                return true;
            }
            if (op1.type != ZYDIS_OPERAND_TYPE_REGISTER) return false;
            const std::string offset = std::format("static_cast<std::int64_t>(static_cast<{}>({}))", Signed(w), Read(op1, w));
            const std::string mask = std::format("static_cast<{0}>({0}{{1}} << ((rx_bit % {1} + {1}) % {1}))", type, w);
            const std::string value = mnemonic == ZYDIS_MNEMONIC_BTR ? std::format("static_cast<{}>(~{})", type, mask) : mask;
            Line(std::format("{{ const std::int64_t rx_bit = {};", offset));
            Line(std::format("const {0} old = rx::AtomicFetch<{0}, rx::AtomicOp::{1}>(ea + static_cast<std::uint64_t>(rx_bit / {2}) * {3}, {4}); flags.cf = (old & {5}) != 0; }}",
                type, op, w, w / 8, value, mask));
            return true;
        }
        case ZYDIS_MNEMONIC_XCHG:
            EmitBody(decoded);
            return true;
        case ZYDIS_MNEMONIC_XADD:
            if (memory) {
                fetch("Add", Read(op1, w), std::format("rx::Add<{}>(flags, old, value); {}", type, Write(op1, w, "old")));
            } else {
                Line(std::format("{{ const {0} destination = {1}; const {0} sum = rx::Add<{0}>(flags, destination, {2}); {3} {4} }}", type, Read(op0, w), Read(op1, w),
                    Write(op1, w, "destination"), Write(op0, w, "sum")));
            }
            return true;
        case ZYDIS_MNEMONIC_CMPXCHG: {
            const ZydisRegister accumulator = w == 8 ? ZYDIS_REGISTER_AL : RegisterOf(0, w);
            const std::string expected = ReadGpr(accumulator);
            if (memory) {
                Line(std::format("{{ const {0} expected = {1}; const {0} observed = rx::AtomicCompareExchange<{0}>(ea, expected, {2}); rx::Sub<{0}>(flags, expected, observed); "
                                 "if (!flags.zf) {{ {3} }} }}",
                    type, expected, Read(op1, w), WriteGpr(accumulator, "observed")));
            } else {
                Line(std::format("{{ const {0} expected = {1}; const {0} current = {2}; rx::Sub<{0}>(flags, expected, current); if (flags.zf) {{ {3} }} else {{ {4} {5} }} }}",
                    type, expected, Read(op0, w), Write(op0, w, Read(op1, w)), WriteGpr(accumulator, "current"), Write(op0, w, "current")));
            }
            return true;
        }
        case ZYDIS_MNEMONIC_CMPXCHG8B:
            Line("{ const std::uint64_t expected = (r2 << 32) | static_cast<std::uint32_t>(r0); const std::uint64_t desired = (r1 << 32) | static_cast<std::uint32_t>(r3); "
                 "const std::uint64_t observed = rx::AtomicCompareExchange<std::uint64_t>(ea, expected, desired); flags.zf = observed == expected; "
                 "if (!flags.zf) { r0 = static_cast<std::uint32_t>(observed); r2 = observed >> 32; } }");
            return true;
        case ZYDIS_MNEMONIC_CMPXCHG16B:
            Line("{ const unsigned __int128 expected = (static_cast<unsigned __int128>(r2) << 64) | r0; const unsigned __int128 desired = (static_cast<unsigned __int128>(r1) << 64) | r3; "
                 "const unsigned __int128 observed = rx::AtomicCompareExchange16(ea, expected, desired); flags.zf = observed == expected; "
                 "if (!flags.zf) { r0 = static_cast<std::uint64_t>(observed); r2 = static_cast<std::uint64_t>(observed >> 64); } }");
            return true;
        default:
            return false;
        }
    }

    static ZydisRegister RegisterOf(int index, unsigned bits) {
        switch (bits) {
        case 16: return ZydisRegisterEncode(ZYDIS_REGCLASS_GPR16, static_cast<ZyanU8>(index));
        case 32: return ZydisRegisterEncode(ZYDIS_REGCLASS_GPR32, static_cast<ZyanU8>(index));
        case 64: return ZydisRegisterEncode(ZYDIS_REGCLASS_GPR64, static_cast<ZyanU8>(index));
        default: throw std::logic_error("unexpected register width");
        }
    }

    void EmitInstruction(const Decoded& decoded) {
        const auto& instruction = decoded.instruction;
        if (!SupportedOperands(decoded)) {
            Unsupported(decoded, "operands");
            return;
        }
        const bool vex = instruction.encoding == ZYDIS_INSTRUCTION_ENCODING_VEX;
        if (!vex && instruction.encoding != ZYDIS_INSTRUCTION_ENCODING_LEGACY) {
            Unsupported(decoded, "encoding");
            return;
        }
        out_ << "    {\n";
        for (unsigned index = 0; index < decoded.Visible(); ++index) {
            if (IsMemory(decoded.Op(index)) && !IsGather(instruction.mnemonic)) {
                Line(std::format("const std::uint64_t ea = {};", EffectiveAddress(decoded, decoded.Op(index))));
                Line("static_cast<void>(ea);");
                break;
            }
        }
        if (vex) {
            if (!EmitAvx(decoded)) Unsupported(decoded);
        } else if (StringWidth(decoded) != 0) {
            if (!EmitString(decoded)) Unsupported(decoded, "string");
        } else if (IsBitString(decoded)) {
            EmitBitString(decoded);
        } else if (IsAtomic(decoded)) {
            if (!EmitAtomic(decoded)) Unsupported(decoded, "lock");
        } else {
            EmitBody(decoded);
        }
        out_ << "    }\n";
    }

    std::string MemoryLoad(const ZydisDecodedOperand& operand, unsigned bits, unsigned offset = 0) const {
        const std::string address = offset == 0 ? "ea" : std::format("ea + {}", offset);
        return std::format("rx::{}<{}>({})", IsStack(operand) ? "Load" : "LoadShared", Unsigned(bits), address);
    }

    std::string MemoryStore(const ZydisDecodedOperand& operand, unsigned bits, const std::string& value, unsigned offset = 0) const {
        const std::string address = offset == 0 ? "ea" : std::format("ea + {}", offset);
        return std::format("rx::{}<{}>({}, static_cast<{}>({}));", IsStack(operand) ? "Store" : "StoreShared", Unsigned(bits), address, Unsigned(bits), value);
    }

    static unsigned StIndex(const ZydisDecodedOperand& operand) {
        return static_cast<unsigned>(operand.reg.value) - static_cast<unsigned>(ZYDIS_REGISTER_ST0);
    }

    std::string MemoryValue(const ZydisDecodedOperand& operand, bool integer) const {
        const unsigned size = operand.size;
        if (integer) {
            std::string name = Unsigned(size);
            name.replace(name.find("uint"), 4, "int");
            return std::format("rx::X87FromInt(static_cast<std::int64_t>(static_cast<{}>({})))", name, MemoryLoad(operand, size));
        }
        if (size == 32) return std::format("rx::X87FromF32(ctx, {})", MemoryLoad(operand, 32));
        if (size == 64) return std::format("rx::X87FromF64(ctx, {})", MemoryLoad(operand, 64));
        return std::format("rx::X87Value{{{}, {}}}", MemoryLoad(operand, 16, 8), MemoryLoad(operand, 64));
    }

    static bool X87Arithmetic(ZydisMnemonic mnemonic, const char*& operation, bool& reverse, bool& pop, bool& integer) {
        struct Form { ZydisMnemonic mnemonic; const char* operation; bool reverse; bool pop; bool integer; };
        static constexpr Form forms[] = {
            {ZYDIS_MNEMONIC_FADD, "Add", false, false, false}, {ZYDIS_MNEMONIC_FADDP, "Add", false, true, false}, {ZYDIS_MNEMONIC_FMUL, "Mul", false, false, false},
            {ZYDIS_MNEMONIC_FMULP, "Mul", false, true, false}, {ZYDIS_MNEMONIC_FSUB, "Sub", false, false, false}, {ZYDIS_MNEMONIC_FSUBP, "Sub", false, true, false},
            {ZYDIS_MNEMONIC_FSUBR, "Sub", true, false, false}, {ZYDIS_MNEMONIC_FSUBRP, "Sub", true, true, false}, {ZYDIS_MNEMONIC_FDIV, "Div", false, false, false},
            {ZYDIS_MNEMONIC_FDIVP, "Div", false, true, false}, {ZYDIS_MNEMONIC_FDIVR, "Div", true, false, false}, {ZYDIS_MNEMONIC_FDIVRP, "Div", true, true, false},
            {ZYDIS_MNEMONIC_FIADD, "Add", false, false, true}, {ZYDIS_MNEMONIC_FIMUL, "Mul", false, false, true}, {ZYDIS_MNEMONIC_FISUB, "Sub", false, false, true},
            {ZYDIS_MNEMONIC_FISUBR, "Sub", true, false, true}, {ZYDIS_MNEMONIC_FIDIV, "Div", false, false, true}, {ZYDIS_MNEMONIC_FIDIVR, "Div", true, false, true},
        };
        for (const auto& form : forms) {
            if (form.mnemonic == mnemonic) {
                operation = form.operation;
                reverse = form.reverse;
                pop = form.pop;
                integer = form.integer;
                return true;
            }
        }
        return false;
    }

    void EmitX87(const Decoded& decoded) {
        const auto mnemonic = decoded.instruction.mnemonic;
        const auto& op0 = decoded.Op(0);
        const bool memory = decoded.Visible() > 0 && IsMemory(op0);
        const auto operand = [&](unsigned which) { return std::format("rx::X87Operand(ctx, {})", StIndex(decoded.Op(which))); };
        const std::string top = "rx::X87Operand(ctx, 0)";
        const char* operation = nullptr;
        bool reverse = false;
        bool pop = false;
        bool integer = false;
        if (X87Arithmetic(mnemonic, operation, reverse, pop, integer)) {
            const std::string first = reverse ? (memory ? MemoryValue(op0, integer) : operand(1)) : memory ? top : operand(0);
            const std::string second = reverse ? (memory ? top : operand(0)) : (memory ? MemoryValue(op0, integer) : operand(1));
            Line(std::format("rx::X87Compute(ctx, rx::X87Operation::{}, {}, {}, {}, {});", operation, first, second, memory ? "0" : std::to_string(StIndex(op0)), pop ? "true" : "false"));
            return;
        }
        switch (mnemonic) {
        case ZYDIS_MNEMONIC_FLD:
            Line(std::format("rx::X87Push(ctx, {});", memory ? MemoryValue(op0, false) : operand(0)));
            return;
        case ZYDIS_MNEMONIC_FLD1:
            Line("rx::X87Push(ctx, {0x3FFF, 0x8000000000000000ull});");
            return;
        case ZYDIS_MNEMONIC_FLDZ:
            Line("rx::X87Push(ctx, {0, 0});");
            return;
        case ZYDIS_MNEMONIC_FST:
            if (memory) {
                EmitX87Store(op0, false);
                return;
            }
            Line(std::format("rx::X87Store(ctx, {}, {});", StIndex(op0), top));
            return;
        case ZYDIS_MNEMONIC_FSTP:
            if (memory) {
                EmitX87Store(op0, true);
                return;
            }
            if (StIndex(op0) == 0) {
                Line("rx::X87ClearCondition1(ctx); rx::X87Pop(ctx);");
                return;
            }
            Line(std::format("rx::X87Store(ctx, {}, {}); rx::X87Pop(ctx);", StIndex(op0), top));
            return;
        case ZYDIS_MNEMONIC_FXCH:
            Line(std::format("rx::X87Exchange(ctx, {});", StIndex(op0)));
            return;
        case ZYDIS_MNEMONIC_FCHS:
            Line("rx::X87Sign<false>(ctx);");
            return;
        case ZYDIS_MNEMONIC_FABS:
            Line("rx::X87Sign<true>(ctx);");
            return;
        case ZYDIS_MNEMONIC_FILD:
            Line(std::format("rx::X87Push(ctx, {});", MemoryValue(op0, true)));
            return;
        case ZYDIS_MNEMONIC_FIST:
        case ZYDIS_MNEMONIC_FISTP:
        case ZYDIS_MNEMONIC_FISTTP:
            Line(MemoryStore(op0, op0.size, std::format("rx::X87ToInteger(ctx, {}, {})", op0.size, mnemonic == ZYDIS_MNEMONIC_FISTTP ? "true" : "false")));
            if (mnemonic != ZYDIS_MNEMONIC_FIST) Line("rx::X87Pop(ctx);");
            return;
        case ZYDIS_MNEMONIC_FCMOVB:
        case ZYDIS_MNEMONIC_FCMOVE:
        case ZYDIS_MNEMONIC_FCMOVBE:
        case ZYDIS_MNEMONIC_FCMOVU:
        case ZYDIS_MNEMONIC_FCMOVNB:
        case ZYDIS_MNEMONIC_FCMOVNE:
        case ZYDIS_MNEMONIC_FCMOVNBE:
        case ZYDIS_MNEMONIC_FCMOVNU: {
            const bool carry = mnemonic == ZYDIS_MNEMONIC_FCMOVB || mnemonic == ZYDIS_MNEMONIC_FCMOVBE || mnemonic == ZYDIS_MNEMONIC_FCMOVNB;
            const bool parity = mnemonic == ZYDIS_MNEMONIC_FCMOVU;
            const bool negate = mnemonic == ZYDIS_MNEMONIC_FCMOVNB || mnemonic == ZYDIS_MNEMONIC_FCMOVNE || mnemonic == ZYDIS_MNEMONIC_FCMOVNBE || mnemonic == ZYDIS_MNEMONIC_FCMOVNU;
            const bool either = mnemonic == ZYDIS_MNEMONIC_FCMOVBE || mnemonic == ZYDIS_MNEMONIC_FCMOVNBE;
            std::string condition;
            if (either) condition = std::format("flags.cf {} flags.zf", negate ? "&& !" : "||");
            else condition = std::format("{}flags.{}", negate ? "!" : "", parity ? "pf" : carry ? "cf" : "zf");
            Line(std::format("if ({}) {{ rx::X87Copy(ctx, 0, rx::X87Operand(ctx, {})); }}", condition, StIndex(decoded.Op(1))));
            return;
        }
        case ZYDIS_MNEMONIC_FUCOMI:
        case ZYDIS_MNEMONIC_FUCOMIP:
            Line(std::format("{{ const rx::X87Condition compared = rx::X87CompareEflags(ctx, {}, {}); flags.zf = compared.zf; flags.pf = compared.pf; flags.cf = compared.cf; "
                             "flags.of = false; flags.sf = false; flags.af = false; }}", operand(0), operand(1)));
            if (mnemonic == ZYDIS_MNEMONIC_FUCOMIP) Line("rx::X87Pop(ctx);");
            return;
        case ZYDIS_MNEMONIC_FCOM:
        case ZYDIS_MNEMONIC_FCOMP:
        case ZYDIS_MNEMONIC_FCOMPP:
        case ZYDIS_MNEMONIC_FUCOM:
        case ZYDIS_MNEMONIC_FUCOMP: {
            const bool ordered = mnemonic != ZYDIS_MNEMONIC_FUCOM && mnemonic != ZYDIS_MNEMONIC_FUCOMP;
            const unsigned pops = mnemonic == ZYDIS_MNEMONIC_FCOMPP ? 2 : mnemonic == ZYDIS_MNEMONIC_FCOMP || mnemonic == ZYDIS_MNEMONIC_FUCOMP ? 1 : 0;
            const std::string source = memory ? MemoryValue(op0, false) : decoded.Visible() > 0 ? operand(0) : "rx::X87Operand(ctx, 1)";
            Line(std::format("rx::X87CompareStatus(ctx, {}, {}, {});", ordered ? "true" : "false", top, source));
            for (unsigned count = 0; count < pops; ++count) Line("rx::X87Pop(ctx);");
            return;
        }
        case ZYDIS_MNEMONIC_FNINIT:
            Line("rx::X87Reset(ctx);");
            return;
        case ZYDIS_MNEMONIC_FNCLEX:
            Line("rx::X87ClearExceptions(ctx);");
            return;
        case ZYDIS_MNEMONIC_FNOP:
        case ZYDIS_MNEMONIC_FWAIT:
            return;
        default:
            Unsupported(decoded);
            return;
        }
    }

    void EmitX87Store(const ZydisDecodedOperand& operand, bool pop) {
        if (operand.size == 80) {
            Line(std::format("{{ const rx::X87Value top = rx::X87Operand(ctx, 0); {} {} rx::X87ClearCondition1(ctx); }}", MemoryStore(operand, 64, "top.significand"),
                MemoryStore(operand, 16, "top.signExp", 8)));
        } else {
            Line(MemoryStore(operand, operand.size, std::format("rx::X87ToFloat<{}>(ctx, rx::X87Operand(ctx, 0))", operand.size)));
        }
        if (pop) Line("rx::X87Pop(ctx);");
    }

    void EmitBody(const Decoded& decoded) {
        const auto mnemonic = decoded.instruction.mnemonic;
        const auto& op0 = decoded.Op(0);
        const unsigned width = op0.size;
        if (const std::string condition = Condition(mnemonic); !condition.empty()) {
            if (IsConditionalJump(mnemonic)) {
                std::uint64_t target = 0;
                ZydisCalcAbsoluteAddress(&decoded.instruction, &op0, decoded.address, &target);
                Line("if (" + condition + ") {");
                EmitTransfer(decoded.address, target);
                Line("}");
            } else if (mnemonic >= ZYDIS_MNEMONIC_SETB && mnemonic <= ZYDIS_MNEMONIC_SETZ) {
                Line(Write(op0, 8, std::format("static_cast<std::uint8_t>({} ? 1 : 0)", condition)));
            } else {
                Line(Write(op0, width, std::format("{} ? {} : {}", condition, Read(decoded.Op(1), width), Read(op0, width))));
            }
            return;
        }
        if (IsX87(mnemonic)) {
            EmitX87(decoded);
            return;
        }
        switch (mnemonic) {
        case ZYDIS_MNEMONIC_CPUID:
            Line("{ const auto values = rx::GuestCpuid(static_cast<std::uint32_t>(r0), static_cast<std::uint32_t>(r1)); r0 = values[0]; r3 = values[1]; r1 = values[2]; "
                 "r2 = values[3]; }");
            return;
        case ZYDIS_MNEMONIC_RDTSC:
            Line("{ const std::uint64_t ticks = rx::GuestReadTsc(); r0 = static_cast<std::uint32_t>(ticks); r2 = ticks >> 32; }");
            return;
        case ZYDIS_MNEMONIC_RDTSCP:
            Line("{ const std::uint64_t ticks = rx::GuestReadTsc(); r0 = static_cast<std::uint32_t>(ticks); r2 = ticks >> 32; r1 = 0; }");
            return;
        case ZYDIS_MNEMONIC_XGETBV:
            Line("{ const std::uint64_t value = rx::GuestXgetbv(static_cast<std::uint32_t>(r1)); r0 = static_cast<std::uint32_t>(value); r2 = value >> 32; }");
            return;
        case ZYDIS_MNEMONIC_STMXCSR:
            Line("rx::Store<std::uint32_t>(ea, ctx->mxcsr);");
            return;
        case ZYDIS_MNEMONIC_LDMXCSR:
            Line("ctx->mxcsr = rx::Load<std::uint32_t>(ea);");
            return;
        case ZYDIS_MNEMONIC_FNSTCW:
            Line("rx::Store<std::uint16_t>(ea, ctx->x87Control);");
            return;
        case ZYDIS_MNEMONIC_FLDCW:
            Line("ctx->x87Control = rx::Load<std::uint16_t>(ea);");
            return;
        case ZYDIS_MNEMONIC_FNSTSW:
            if (IsMemory(op0)) Line("rx::Store<std::uint16_t>(ea, ctx->x87Status);");
            else Line(Write(op0, 16, "ctx->x87Status"));
            return;
        case ZYDIS_MNEMONIC_CLC: Line("flags.cf = false;"); return;
        case ZYDIS_MNEMONIC_STC: Line("flags.cf = true;"); return;
        case ZYDIS_MNEMONIC_CMC: Line("flags.cf = !flags.cf;"); return;
        case ZYDIS_MNEMONIC_MFENCE:
            Line("rx::Fence();");
            return;
        case ZYDIS_MNEMONIC_LFENCE:
            Line("rx::FenceAcquire();");
            return;
        case ZYDIS_MNEMONIC_SFENCE:
            Line("rx::FenceRelease();");
            return;
        case ZYDIS_MNEMONIC_NOP:
        case ZYDIS_MNEMONIC_ENDBR64:
        case ZYDIS_MNEMONIC_PAUSE:
        case ZYDIS_MNEMONIC_CLD:
        case ZYDIS_MNEMONIC_EMMS:
        case ZYDIS_MNEMONIC_CLFLUSH:
        case ZYDIS_MNEMONIC_CLFLUSHOPT:
        case ZYDIS_MNEMONIC_PREFETCHT0:
        case ZYDIS_MNEMONIC_PREFETCHT1:
        case ZYDIS_MNEMONIC_PREFETCHT2:
        case ZYDIS_MNEMONIC_PREFETCHNTA:
        case ZYDIS_MNEMONIC_PREFETCHW:
        case ZYDIS_MNEMONIC_PREFETCH:
            return;
        case ZYDIS_MNEMONIC_MONITOR:
        case ZYDIS_MNEMONIC_MONITORX:
            return;
        case ZYDIS_MNEMONIC_MWAIT:
            Line("rx::GuestMwait(ctx, static_cast<std::uint32_t>(r1), 0);");
            return;
        case ZYDIS_MNEMONIC_MWAITX:
            Line("rx::GuestMwait(ctx, static_cast<std::uint32_t>(r1), static_cast<std::uint32_t>(r3));");
            return;
        case ZYDIS_MNEMONIC_MOV:
            if (const auto* change = PlannedChange(decoded)) {
                report_.changedConstants.push_back(decoded.address);
                Line(Write(op0, width, std::format("static_cast<{}>({})", Unsigned(width), LiteralAsLongAs(change->replacement, change->expected))));
            } else if (LoadsApplicationAreaEnd(decoded)) {
                report_.movedAreaEnds.push_back(decoded.address);
                Line(Write(op0, width, std::format("static_cast<{}>({})", Unsigned(width), Literal(target_.applicationAreaEnd))));
            } else if (IsGpr(op0) || IsMemory(op0)) Line(Write(op0, width, Read(decoded.Op(1), width)));
            else Unsupported(decoded, "operands");
            return;
        case ZYDIS_MNEMONIC_MOVZX:
            Line(Write(op0, width, Read(decoded.Op(1), decoded.Op(1).size)));
            return;
        case ZYDIS_MNEMONIC_MOVSX:
        case ZYDIS_MNEMONIC_MOVSXD: {
            const unsigned sourceBits = decoded.Op(1).size;
            Line(Write(op0, width, std::format("static_cast<{}>(static_cast<{}>(static_cast<{}>({})))", Unsigned(width), Signed(width),
                Signed(sourceBits), Read(decoded.Op(1), sourceBits))));
            return;
        }
        case ZYDIS_MNEMONIC_LEA:
            Line(WriteGpr(op0.reg.value, EffectiveAddress(decoded, decoded.Op(1))));
            return;
        case ZYDIS_MNEMONIC_ADD: EmitBinary(decoded, "Add", true); return;
        case ZYDIS_MNEMONIC_ADC: EmitBinary(decoded, "Adc", true); return;
        case ZYDIS_MNEMONIC_ADCX:
        case ZYDIS_MNEMONIC_ADOX: {
            const std::string_view flag = mnemonic == ZYDIS_MNEMONIC_ADCX ? "cf" : "of";
            Line(std::format("{{ const {0} left = {1}; const {0} sum = static_cast<{0}>(left + {2}); const {0} total = static_cast<{0}>(sum + (flags.{3} ? 1 : 0)); "
                             "flags.{3} = sum < left || total < sum; {4} }}",
                Unsigned(width), Read(op0, width), Read(decoded.Op(1), width), flag, Write(op0, width, "total")));
            return;
        }
        case ZYDIS_MNEMONIC_CRC32: {
            const unsigned bits = decoded.Op(1).size;
            Line(std::format("{{ std::uint32_t sum = {}; const std::uint64_t data = {}; for (int bit = 0; bit < {}; ++bit) "
                             "sum = (sum >> 1) ^ (((sum ^ (data >> bit)) & 1) != 0 ? 0x82F63B78u : 0u); {} }}",
                Read(op0, 32), Read(decoded.Op(1), bits), bits, Write(op0, width, "sum")));
            return;
        }
        case ZYDIS_MNEMONIC_SUB: EmitBinary(decoded, "Sub", true); return;
        case ZYDIS_MNEMONIC_SBB: EmitBinary(decoded, "Sbb", true); return;
        case ZYDIS_MNEMONIC_CMP: EmitBinary(decoded, "Sub", false); return;
        case ZYDIS_MNEMONIC_AND: EmitLogic(decoded, "&", true); return;
        case ZYDIS_MNEMONIC_OR: EmitLogic(decoded, "|", true); return;
        case ZYDIS_MNEMONIC_XOR: EmitLogic(decoded, "^", true); return;
        case ZYDIS_MNEMONIC_TEST: EmitLogic(decoded, "&", false); return;
        case ZYDIS_MNEMONIC_NOT:
            Line(Write(op0, width, std::format("static_cast<{}>(~{})", Unsigned(width), Read(op0, width))));
            return;
        case ZYDIS_MNEMONIC_NEG: EmitUnary(decoded, "Neg"); return;
        case ZYDIS_MNEMONIC_INC: EmitUnary(decoded, "Inc"); return;
        case ZYDIS_MNEMONIC_DEC: EmitUnary(decoded, "Dec"); return;
        case ZYDIS_MNEMONIC_SHL: EmitShift(decoded, "Shl"); return;
        case ZYDIS_MNEMONIC_SHLD:
        case ZYDIS_MNEMONIC_SHRD:
            Line(Write(op0, width, std::format("rx::{}<{}>(flags, {}, {}, {})", mnemonic == ZYDIS_MNEMONIC_SHLD ? "ShiftLeftDouble" : "ShiftRightDouble", Unsigned(width),
                Read(op0, width), Read(decoded.Op(1), width), Read(decoded.Op(2), 8))));
            return;
        case ZYDIS_MNEMONIC_SHR: EmitShift(decoded, "Shr"); return;
        case ZYDIS_MNEMONIC_SAR: EmitShift(decoded, "Sar"); return;
        case ZYDIS_MNEMONIC_ROL: EmitShift(decoded, "Rol"); return;
        case ZYDIS_MNEMONIC_ROR: EmitShift(decoded, "Ror"); return;
        case ZYDIS_MNEMONIC_IMUL:
            if (decoded.Visible() == 1) {
                EmitMultiply(decoded, true);
            } else {
                const auto& left = decoded.Visible() == 3 ? decoded.Op(1) : op0;
                const auto& right = decoded.Visible() == 3 ? decoded.Op(2) : decoded.Op(1);
                Line(Write(op0, width, std::format("rx::ImulTruncate<{}>(flags, {}, {})", Unsigned(width), Read(left, width), Read(right, width))));
            }
            return;
        case ZYDIS_MNEMONIC_MUL: EmitMultiply(decoded, false); return;
        case ZYDIS_MNEMONIC_DIV: EmitDivide(decoded, false); return;
        case ZYDIS_MNEMONIC_IDIV: EmitDivide(decoded, true); return;
        case ZYDIS_MNEMONIC_PUSH:
            if (decoded.instruction.operand_width != 64) {
                Unsupported(decoded, "width");
                return;
            }
            Line(std::format("{{ const std::uint64_t value = {}; r4 -= 8; rx::Store<std::uint64_t>(r4, value); }}", Read(op0, 64)));
            return;
        case ZYDIS_MNEMONIC_POP:
            if (width != 64) {
                Unsupported(decoded, "width");
                return;
            }
            Line(std::format("{{ const std::uint64_t value = rx::Load<std::uint64_t>(r4); r4 += 8; {} }}", Write(op0, 64, "value")));
            return;
        case ZYDIS_MNEMONIC_LEAVE:
            Line("r4 = r5; r5 = rx::Load<std::uint64_t>(r4); r4 += 8;");
            return;
        case ZYDIS_MNEMONIC_CALL: EmitCall(decoded); return;
        case ZYDIS_MNEMONIC_JMP: EmitJump(decoded); return;
        case ZYDIS_MNEMONIC_RET: {
            const std::uint64_t extra = decoded.Visible() > 0 ? op0.imm.value.u : 0;
            Line(std::format("r4 += {}; {}return;", 8 + extra, SyncOut()));
            return;
        }
        case ZYDIS_MNEMONIC_XCHG: {
            const auto& op1 = decoded.Op(1);
            if (IsMemory(op0) || IsMemory(op1)) {
                const auto& reg = IsMemory(op0) ? op1 : op0;
                Line(std::format("{{ const {0} old = rx::AtomicExchange<{0}>(ea, {1}); {2} }}", Unsigned(width), Read(reg, width), Write(reg, width, "old")));
            } else {
                Line(std::format("{{ const {} left = {}; {} {} }}", Unsigned(width), Read(op0, width), Write(op0, width, Read(op1, width)),
                    Write(op1, width, "left")));
            }
            return;
        }
        case ZYDIS_MNEMONIC_BSWAP:
            Line(Write(op0, width, std::format("__builtin_bswap{}({})", width, Read(op0, width))));
            return;
        case ZYDIS_MNEMONIC_MOVBE:
            Line(Write(op0, width, std::format("__builtin_bswap{}({})", width, Read(decoded.Op(1), width))));
            return;
        case ZYDIS_MNEMONIC_CBW: Line("r0 = (r0 & ~0xFFFFull) | static_cast<std::uint16_t>(static_cast<std::int16_t>(static_cast<std::int8_t>(r0)));"); return;
        case ZYDIS_MNEMONIC_CWDE: Line("r0 = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(r0)));"); return;
        case ZYDIS_MNEMONIC_CDQE: Line("r0 = static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int32_t>(r0)));"); return;
        case ZYDIS_MNEMONIC_CWD: Line("r2 = (r2 & ~0xFFFFull) | ((r0 & 0x8000) ? 0xFFFFull : 0);"); return;
        case ZYDIS_MNEMONIC_CDQ: Line("r2 = (r0 & 0x80000000ull) ? 0xFFFFFFFFull : 0;"); return;
        case ZYDIS_MNEMONIC_CQO: Line("r2 = (r0 >> 63) ? ~0ull : 0;"); return;
        case ZYDIS_MNEMONIC_BT:
            Line(std::format("flags.cf = (({} >> ({} & {})) & 1) != 0;", Read(op0, width), Read(decoded.Op(1), width), width - 1));
            return;
        case ZYDIS_MNEMONIC_BTS:
        case ZYDIS_MNEMONIC_BTR:
        case ZYDIS_MNEMONIC_BTC: {
            const std::string update = mnemonic == ZYDIS_MNEMONIC_BTS ? "value | mask" : mnemonic == ZYDIS_MNEMONIC_BTR ? "value & ~mask" : "value ^ mask";
            Line(std::format("{{ const {0} value = {1}; const {0} mask = static_cast<{0}>({0}{{1}} << ({2} & {3})); flags.cf = (value & mask) != 0; {4} }}",
                Unsigned(width), Read(op0, width), Read(decoded.Op(1), width), width - 1, Write(op0, width, std::format("static_cast<{}>({})", Unsigned(width), update))));
            return;
        }
        case ZYDIS_MNEMONIC_BSF:
        case ZYDIS_MNEMONIC_BSR: {
            const std::string builtin = mnemonic == ZYDIS_MNEMONIC_BSF ? std::format("__builtin_ctzll(source)")
                                                                     : std::format("{} - __builtin_clzll(source)", 63);
            Line(std::format("{{ const std::uint64_t source = {}; flags.zf = source == 0; if (source != 0) {{ {} }} }}", Read(decoded.Op(1), width),
                Write(op0, width, builtin)));
            return;
        }
        case ZYDIS_MNEMONIC_TZCNT:
            Line(std::format("{{ const {0} source = {1}; const {0} result = source == 0 ? {2} : static_cast<{0}>(__builtin_ctzll(source)); "
                             "flags.cf = source == 0; flags.zf = result == 0; {3} }}",
                Unsigned(width), Read(decoded.Op(1), width), width, Write(op0, width, "result")));
            return;
        case ZYDIS_MNEMONIC_LZCNT:
            Line(std::format("{{ const {0} source = {1}; const {0} result = source == 0 ? {2} : static_cast<{0}>(__builtin_clzll(source) - {3}); "
                             "flags.cf = source == 0; flags.zf = result == 0; {4} }}",
                Unsigned(width), Read(decoded.Op(1), width), width, 64 - width, Write(op0, width, "result")));
            return;
        case ZYDIS_MNEMONIC_POPCNT:
            Line(std::format("{{ const {0} source = {1}; flags = rx::Flags{{}}; flags.zf = source == 0; {2} }}", Unsigned(width), Read(decoded.Op(1), width),
                Write(op0, width, "__builtin_popcountll(source)")));
            return;
        case ZYDIS_MNEMONIC_MOVAPS:
        case ZYDIS_MNEMONIC_MOVUPS:
        case ZYDIS_MNEMONIC_MOVAPD:
        case ZYDIS_MNEMONIC_MOVUPD:
        case ZYDIS_MNEMONIC_MOVDQA:
        case ZYDIS_MNEMONIC_MOVDQU:
            EmitVectorMove(decoded);
            return;
        case ZYDIS_MNEMONIC_MOVD:
        case ZYDIS_MNEMONIC_MOVQ:
            EmitScalarMove(decoded);
            return;
        case ZYDIS_MNEMONIC_PXOR: case ZYDIS_MNEMONIC_XORPS: case ZYDIS_MNEMONIC_XORPD: EmitVectorLogic(decoded, "^", false); return;
        case ZYDIS_MNEMONIC_PAND: case ZYDIS_MNEMONIC_ANDPS: case ZYDIS_MNEMONIC_ANDPD: EmitVectorLogic(decoded, "&", false); return;
        case ZYDIS_MNEMONIC_POR: case ZYDIS_MNEMONIC_ORPS: case ZYDIS_MNEMONIC_ORPD: EmitVectorLogic(decoded, "|", false); return;
        case ZYDIS_MNEMONIC_PANDN: case ZYDIS_MNEMONIC_ANDNPS: case ZYDIS_MNEMONIC_ANDNPD: EmitVectorLogic(decoded, "&", true); return;
        case ZYDIS_MNEMONIC_UD2:
        case ZYDIS_MNEMONIC_INT3:
        case ZYDIS_MNEMONIC_HLT:
        case ZYDIS_MNEMONIC_INT:
            ++report_.traps;
            Line(std::format("{}rx::Trap(ctx, {});", SyncOut(), Address(decoded)));
            return;
        default:
            if (!EmitVector(decoded)) Unsupported(decoded);
            return;
        }
    }

    std::string Half(const ZydisDecodedOperand& operand, unsigned half) const {
        if (IsVector(operand)) return std::format("{}{}", half == 0 ? "v" : "h", VectorIndex(operand.reg.value));
        if (IsMemory(operand)) {
            if (operand.size >= 128) return half == 0 ? "rx::LoadVector(ea)" : "rx::LoadVector(ea + 16)";
            return std::format("rx::Low<{0}>(rx::Load<{0}>(ea))", Unsigned(operand.size));
        }
        if (IsGpr(operand)) return std::format("rx::Low<{0}>({1})", Unsigned(operand.size), Read(operand, operand.size));
        throw std::logic_error("unexpected vector source");
    }

    static unsigned ImmediateOf(const ZydisDecodedOperand& operand) {
        return static_cast<unsigned>(operand.imm.value.u & 0xFF);
    }

    struct LaneInputs {
        std::string a;
        std::string b;
        std::string mask;
        std::string count;
        const ZydisDecodedOperand* source = nullptr;
        unsigned imm = 0;
        unsigned half = 0;
    };

    static std::array<std::uint8_t, 256> AesSubstitution(bool inverse) {
        std::array<std::uint8_t, 256> forward{};
        std::uint8_t power = 1;
        std::uint8_t reciprocal = 1;
        do {
            power = static_cast<std::uint8_t>(power ^ (power << 1) ^ ((power & 0x80) != 0 ? 0x1B : 0));
            reciprocal = static_cast<std::uint8_t>(reciprocal ^ (reciprocal << 1));
            reciprocal = static_cast<std::uint8_t>(reciprocal ^ (reciprocal << 2));
            reciprocal = static_cast<std::uint8_t>(reciprocal ^ (reciprocal << 4));
            if ((reciprocal & 0x80) != 0) reciprocal ^= 0x09;
            forward[power] = static_cast<std::uint8_t>(reciprocal ^ std::rotl(reciprocal, 1) ^ std::rotl(reciprocal, 2) ^ std::rotl(reciprocal, 3) ^ std::rotl(reciprocal, 4) ^ 0x63);
        } while (power != 1);
        forward[0] = 0x63;
        if (!inverse) return forward;
        std::array<std::uint8_t, 256> backward{};
        for (unsigned value = 0; value < forward.size(); ++value) backward[forward[value]] = static_cast<std::uint8_t>(value);
        return backward;
    }

    static std::string AesTable(bool inverse) {
        std::string text = "static constexpr std::uint8_t table[256] = {";
        for (const std::uint8_t value : AesSubstitution(inverse)) text += std::format("{},", value);
        return text + "};";
    }

    static std::string AesMix(bool inverse) {
        return std::format("const auto twice = [](unsigned x) {{ return ((x << 1) ^ ((x & 128) != 0 ? 283 : 0)) & 255; }}; for (int c = 0; c < 16; c += 4) {{ "
            "const unsigned w[4] = {{out[c], out[c + 1], out[c + 2], out[c + 3]}}; for (int r = 0; r < 4; ++r) {{ "
            "const unsigned p = w[r], q = w[(r + 1) & 3], s = w[(r + 2) & 3], t = w[(r + 3) & 3]; out[c + r] = static_cast<std::uint8_t>({}); }} }}",
            inverse ? "twice(twice(twice(p ^ q ^ s ^ t) ^ p ^ s) ^ p ^ q) ^ q ^ s ^ t" : "twice(p ^ q) ^ q ^ s ^ t");
    }

    static std::string AesRound(const std::string& state, const std::string& key, bool inverse, bool last) {
        return std::format("[](rx::V128 state, rx::V128 key) {{ {} std::uint8_t in[16], out[16]; std::memcpy(in, &state, 16); for (int c = 0; c < 4; ++c) "
            "for (int r = 0; r < 4; ++r) out[4 * c + r] = table[in[4 * ((c {} r) & 3) + r]]; {} rx::V128 result; std::memcpy(&result, out, 16); "
            "return rx::V128{{result.lo ^ key.lo, result.hi ^ key.hi}}; }}({}, {})",
            AesTable(inverse), inverse ? "-" : "+", last ? std::string{} : AesMix(inverse), state, key);
    }

    static std::string AesInverseMix(const std::string& source) {
        return std::format("[](rx::V128 state) {{ std::uint8_t out[16]; std::memcpy(out, &state, 16); {} std::memcpy(&state, out, 16); return state; }}({})", AesMix(true), source);
    }

    static std::string AesKeyAssist(const std::string& source, unsigned constant) {
        return std::format("[](rx::V128 key) {{ {} const auto word = [](std::uint64_t half) {{ const std::uint64_t x = half >> 32; return std::uint64_t{{table[x & 255]}} | "
            "std::uint64_t{{table[x >> 8 & 255]}} << 8 | std::uint64_t{{table[x >> 16 & 255]}} << 16 | std::uint64_t{{table[x >> 24]}} << 24; }}; "
            "const auto pair = [](std::uint64_t x) {{ return x | (((x >> 8 | x << 24) & 0xFFFFFFFFull) ^ {}) << 32; }}; "
            "return rx::V128{{pair(word(key.lo)), pair(word(key.hi))}}; }}({})", AesTable(false), constant, source);
    }

    static std::string CarrylessMultiply(const std::string& left, const std::string& right, unsigned select) {
        return std::format("[](std::uint64_t left, std::uint64_t right) {{ rx::V128 result{{0, 0}}; for (int bit = 0; bit < 64; ++bit) {{ if ((right >> bit & 1) == 0) continue; "
            "result.lo ^= left << bit; if (bit != 0) result.hi ^= left >> (64 - bit); }} return result; }}(({}).{}, ({}).{})",
            left, (select & 1) != 0 ? "hi" : "lo", right, (select & 16) != 0 ? "hi" : "lo");
    }

    std::string LaneExpression(ZydisMnemonic mnemonic, const LaneInputs& in) const {
        const std::string& a = in.a;
        const std::string& b = in.b;
        const unsigned imm = in.imm;
        const auto binary = [&](std::string_view lane, std::string_view expression) {
            return std::format("rx::Map<{0}>({1}, {2}, []({0} a, {0} b) {{ return {3}; }})", lane, a, b, expression);
        };
        const auto scalar = [&](std::string_view lane, std::string_view expression) {
            return std::format("rx::MapLow<{0}>({1}, {2}, []({0} a, {0} b) {{ return {3}; }})", lane, a, b, expression);
        };
        const auto unary = [&](std::string_view lane, std::string_view expression) {
            return std::format("rx::MapUnary<{0}>({1}, []({0} b) {{ return {2}; }})", lane, b, expression);
        };
        const auto convert = [&](std::string_view from, std::string_view to, int count, std::string_view expression) {
            return std::format("rx::ConvertLanes<{0}, {1}, {2}>({3}, []({0} b) {{ return {4}; }})", from, to, count, b, expression);
        };
        const auto shift = [&](std::string_view helper, std::string_view lane) { return std::format("rx::{}<{}>({}, {})", helper, lane, a, in.count); };
        const auto call = [&](std::string_view helper) { return std::format("rx::{}({}, {})", helper, a, b); };
        const auto typed = [&](std::string_view helper, std::string_view lane) { return std::format("rx::{}<{}>({}, {})", helper, lane, a, b); };
        const auto sourceIsVector = in.source != nullptr && IsVector(*in.source);
        const auto sourceIsMemory = in.source != nullptr && IsMemory(*in.source);
        switch (mnemonic) {
        case ZYDIS_MNEMONIC_MOVAPS: case ZYDIS_MNEMONIC_MOVUPS: case ZYDIS_MNEMONIC_MOVAPD: case ZYDIS_MNEMONIC_MOVUPD:
        case ZYDIS_MNEMONIC_MOVDQA: case ZYDIS_MNEMONIC_MOVDQU: case ZYDIS_MNEMONIC_LDDQU: case ZYDIS_MNEMONIC_MOVNTDQA:
            return b;
        case ZYDIS_MNEMONIC_MOVD:
        case ZYDIS_MNEMONIC_MOVQ:
            if (in.source == nullptr) return {};
            if (sourceIsVector) return std::format("rx::V128{{({}).lo, 0}}", b);
            return std::format("rx::V128{{static_cast<std::uint64_t>({}), 0}}", Read(*in.source, mnemonic == ZYDIS_MNEMONIC_MOVD ? 32 : 64));
        case ZYDIS_MNEMONIC_PXOR: case ZYDIS_MNEMONIC_XORPS: case ZYDIS_MNEMONIC_XORPD: return call("Xor");
        case ZYDIS_MNEMONIC_PAND: case ZYDIS_MNEMONIC_ANDPS: case ZYDIS_MNEMONIC_ANDPD: return call("And");
        case ZYDIS_MNEMONIC_POR: case ZYDIS_MNEMONIC_ORPS: case ZYDIS_MNEMONIC_ORPD: return call("Or");
        case ZYDIS_MNEMONIC_PANDN: case ZYDIS_MNEMONIC_ANDNPS: case ZYDIS_MNEMONIC_ANDNPD: return call("AndNot");
        case ZYDIS_MNEMONIC_ADDSS: return scalar("float", "a + b");
        case ZYDIS_MNEMONIC_SUBSS: return scalar("float", "a - b");
        case ZYDIS_MNEMONIC_MULSS: return scalar("float", "a * b");
        case ZYDIS_MNEMONIC_DIVSS: return scalar("float", "a / b");
        case ZYDIS_MNEMONIC_MINSS: return scalar("float", "rx::MinX86(a, b)");
        case ZYDIS_MNEMONIC_MAXSS: return scalar("float", "rx::MaxX86(a, b)");
        case ZYDIS_MNEMONIC_SQRTSS: return scalar("float", "std::sqrt(b)");
        case ZYDIS_MNEMONIC_RCPSS: return scalar("float", "1.0f / b");
        case ZYDIS_MNEMONIC_RSQRTSS: return scalar("float", "1.0f / std::sqrt(b)");
        case ZYDIS_MNEMONIC_ADDSD: return scalar("double", "a + b");
        case ZYDIS_MNEMONIC_SUBSD: return scalar("double", "a - b");
        case ZYDIS_MNEMONIC_MULSD: return scalar("double", "a * b");
        case ZYDIS_MNEMONIC_DIVSD: return scalar("double", "a / b");
        case ZYDIS_MNEMONIC_MINSD: return scalar("double", "rx::MinX86(a, b)");
        case ZYDIS_MNEMONIC_MAXSD: return scalar("double", "rx::MaxX86(a, b)");
        case ZYDIS_MNEMONIC_SQRTSD: return scalar("double", "std::sqrt(b)");
        case ZYDIS_MNEMONIC_ADDPS: return binary("float", "a + b");
        case ZYDIS_MNEMONIC_SUBPS: return binary("float", "a - b");
        case ZYDIS_MNEMONIC_MULPS: return binary("float", "a * b");
        case ZYDIS_MNEMONIC_DIVPS: return binary("float", "a / b");
        case ZYDIS_MNEMONIC_MINPS: return binary("float", "rx::MinX86(a, b)");
        case ZYDIS_MNEMONIC_MAXPS: return binary("float", "rx::MaxX86(a, b)");
        case ZYDIS_MNEMONIC_SQRTPS: return unary("float", "std::sqrt(b)");
        case ZYDIS_MNEMONIC_RCPPS: return unary("float", "1.0f / b");
        case ZYDIS_MNEMONIC_RSQRTPS: return unary("float", "1.0f / std::sqrt(b)");
        case ZYDIS_MNEMONIC_ADDPD: return binary("double", "a + b");
        case ZYDIS_MNEMONIC_SUBPD: return binary("double", "a - b");
        case ZYDIS_MNEMONIC_MULPD: return binary("double", "a * b");
        case ZYDIS_MNEMONIC_DIVPD: return binary("double", "a / b");
        case ZYDIS_MNEMONIC_MINPD: return binary("double", "rx::MinX86(a, b)");
        case ZYDIS_MNEMONIC_MAXPD: return binary("double", "rx::MaxX86(a, b)");
        case ZYDIS_MNEMONIC_SQRTPD: return unary("double", "std::sqrt(b)");
        case ZYDIS_MNEMONIC_HADDPS: return typed("HorizontalAdd", "float");
        case ZYDIS_MNEMONIC_HADDPD: return typed("HorizontalAdd", "double");
        case ZYDIS_MNEMONIC_HSUBPS: return typed("HorizontalSubtract", "float");
        case ZYDIS_MNEMONIC_HSUBPD: return typed("HorizontalSubtract", "double");
        case ZYDIS_MNEMONIC_ADDSUBPS: return typed("AddSubtract", "float");
        case ZYDIS_MNEMONIC_ADDSUBPD: return typed("AddSubtract", "double");
        case ZYDIS_MNEMONIC_DPPS: return std::format("rx::DotProduct<float>({}, {}, {})", a, b, imm);
        case ZYDIS_MNEMONIC_DPPD: return std::format("rx::DotProduct<double>({}, {}, {})", a, b, imm);
        case ZYDIS_MNEMONIC_CMPSS: return scalar("float", std::format("rx::CompareMask(a, b, {})", imm & 7));
        case ZYDIS_MNEMONIC_CMPSD: return scalar("double", std::format("rx::CompareMask(a, b, {})", imm & 7));
        case ZYDIS_MNEMONIC_CMPPS: return binary("float", std::format("rx::CompareMask(a, b, {})", imm & 7));
        case ZYDIS_MNEMONIC_CMPPD: return binary("double", std::format("rx::CompareMask(a, b, {})", imm & 7));
        case ZYDIS_MNEMONIC_MOVSS:
        case ZYDIS_MNEMONIC_MOVSD: {
            const std::string lane = mnemonic == ZYDIS_MNEMONIC_MOVSS ? "std::uint32_t" : "std::uint64_t";
            if (sourceIsVector) return std::format("rx::WithLane<{0}>({1}, 0, rx::Lane<{0}>({2}, 0))", lane, a, b);
            if (sourceIsMemory) return b;
            return {};
        }
        case ZYDIS_MNEMONIC_CVTSI2SS:
        case ZYDIS_MNEMONIC_CVTSI2SD: {
            const std::string type = mnemonic == ZYDIS_MNEMONIC_CVTSI2SS ? "float" : "double";
            return std::format("rx::WithLane<{0}>({1}, 0, static_cast<{0}>(static_cast<{2}>({3})))", type, a, Signed(in.source->size), Read(*in.source, in.source->size));
        }
        case ZYDIS_MNEMONIC_CVTSS2SD: return std::format("rx::WithLane<double>({}, 0, static_cast<double>(rx::Lane<float>({}, 0)))", a, b);
        case ZYDIS_MNEMONIC_CVTSD2SS: return std::format("rx::WithLane<float>({}, 0, static_cast<float>(rx::Lane<double>({}, 0)))", a, b);
        case ZYDIS_MNEMONIC_CVTDQ2PS: return convert("std::int32_t", "float", 4, "static_cast<float>(b)");
        case ZYDIS_MNEMONIC_CVTTPS2DQ: return convert("float", "std::int32_t", 4, "rx::ConvertTruncate<std::int32_t>(b)");
        case ZYDIS_MNEMONIC_CVTPS2DQ: return convert("float", "std::int32_t", 4, "rx::ConvertRound<std::int32_t>(b)");
        case ZYDIS_MNEMONIC_CVTDQ2PD: return convert("std::int32_t", "double", 2, "static_cast<double>(b)");
        case ZYDIS_MNEMONIC_CVTTPD2DQ: return convert("double", "std::int32_t", 2, "rx::ConvertTruncate<std::int32_t>(b)");
        case ZYDIS_MNEMONIC_CVTPD2DQ: return convert("double", "std::int32_t", 2, "rx::ConvertRound<std::int32_t>(b)");
        case ZYDIS_MNEMONIC_CVTPS2PD: return convert("float", "double", 2, "static_cast<double>(b)");
        case ZYDIS_MNEMONIC_CVTPD2PS: return convert("double", "float", 2, "static_cast<float>(b)");
        case ZYDIS_MNEMONIC_ROUNDSS: return scalar("float", std::format("rx::RoundMode(b, {})", imm));
        case ZYDIS_MNEMONIC_ROUNDSD: return scalar("double", std::format("rx::RoundMode(b, {})", imm));
        case ZYDIS_MNEMONIC_ROUNDPS: return unary("float", std::format("rx::RoundMode(b, {})", imm));
        case ZYDIS_MNEMONIC_ROUNDPD: return unary("double", std::format("rx::RoundMode(b, {})", imm));
        case ZYDIS_MNEMONIC_SHUFPS: return std::format("rx::ShuffleFloat({}, {}, {})", a, b, imm);
        case ZYDIS_MNEMONIC_SHUFPD: return std::format("rx::ShuffleDouble({}, {}, {})", a, b, (imm >> (2 * in.half)) & 3);
        case ZYDIS_MNEMONIC_PSHUFD: return std::format("rx::Shuffle32({}, {})", b, imm);
        case ZYDIS_MNEMONIC_PSHUFLW: return std::format("rx::ShuffleLowWords({}, {})", b, imm);
        case ZYDIS_MNEMONIC_PSHUFHW: return std::format("rx::ShuffleHighWords({}, {})", b, imm);
        case ZYDIS_MNEMONIC_PSHUFB: return call("ShuffleBytes");
        case ZYDIS_MNEMONIC_AESENC: return AesRound(a, b, false, false);
        case ZYDIS_MNEMONIC_AESENCLAST: return AesRound(a, b, false, true);
        case ZYDIS_MNEMONIC_AESDEC: return AesRound(a, b, true, false);
        case ZYDIS_MNEMONIC_AESDECLAST: return AesRound(a, b, true, true);
        case ZYDIS_MNEMONIC_AESIMC: return AesInverseMix(b);
        case ZYDIS_MNEMONIC_AESKEYGENASSIST: return AesKeyAssist(b, imm);
        case ZYDIS_MNEMONIC_PCLMULQDQ: return CarrylessMultiply(a, b, imm);
        case ZYDIS_MNEMONIC_PHMINPOSUW:
            return std::format("[](rx::V128 x) {{ std::uint64_t best = x.lo & 0xFFFF; std::uint64_t at = 0; for (unsigned k = 1; k < 8; ++k) {{ "
                "const std::uint64_t word = ((k < 4 ? x.lo : x.hi) >> (16 * (k & 3))) & 0xFFFF; if (word < best) {{ best = word; at = k; }} }} "
                "return rx::V128{{best | (at << 16), 0}}; }}({})", b);
        case ZYDIS_MNEMONIC_PALIGNR: return std::format("rx::AlignRight({}, {}, {})", a, b, imm);
        case ZYDIS_MNEMONIC_UNPCKLPS: case ZYDIS_MNEMONIC_PUNPCKLDQ: return typed("UnpackLow", "std::uint32_t");
        case ZYDIS_MNEMONIC_UNPCKHPS: case ZYDIS_MNEMONIC_PUNPCKHDQ: return typed("UnpackHigh", "std::uint32_t");
        case ZYDIS_MNEMONIC_UNPCKLPD: case ZYDIS_MNEMONIC_PUNPCKLQDQ: return typed("UnpackLow", "std::uint64_t");
        case ZYDIS_MNEMONIC_UNPCKHPD: case ZYDIS_MNEMONIC_PUNPCKHQDQ: return typed("UnpackHigh", "std::uint64_t");
        case ZYDIS_MNEMONIC_PUNPCKLBW: return typed("UnpackLow", "std::uint8_t");
        case ZYDIS_MNEMONIC_PUNPCKHBW: return typed("UnpackHigh", "std::uint8_t");
        case ZYDIS_MNEMONIC_PUNPCKLWD: return typed("UnpackLow", "std::uint16_t");
        case ZYDIS_MNEMONIC_PUNPCKHWD: return typed("UnpackHigh", "std::uint16_t");
        case ZYDIS_MNEMONIC_MOVLHPS: return std::format("rx::V128{{({}).lo, ({}).lo}}", a, b);
        case ZYDIS_MNEMONIC_MOVHLPS: return std::format("rx::V128{{({}).hi, ({}).hi}}", b, a);
        case ZYDIS_MNEMONIC_MOVHPS: case ZYDIS_MNEMONIC_MOVHPD:
            if (!sourceIsMemory) return {};
            return std::format("rx::V128{{({}).lo, ({}).lo}}", a, b);
        case ZYDIS_MNEMONIC_MOVLPS: case ZYDIS_MNEMONIC_MOVLPD:
            if (!sourceIsMemory) return {};
            return std::format("rx::V128{{({}).lo, ({}).hi}}", b, a);
        case ZYDIS_MNEMONIC_MOVDDUP: return std::format("rx::Broadcast<std::uint64_t>(({}).lo)", b);
        case ZYDIS_MNEMONIC_MOVSLDUP: return std::format("rx::Shuffle32({}, 0xA0)", b);
        case ZYDIS_MNEMONIC_MOVSHDUP: return std::format("rx::Shuffle32({}, 0xF5)", b);
        case ZYDIS_MNEMONIC_PADDB: return binary("std::uint8_t", "a + b");
        case ZYDIS_MNEMONIC_PADDW: return binary("std::uint16_t", "a + b");
        case ZYDIS_MNEMONIC_PADDD: return binary("std::uint32_t", "a + b");
        case ZYDIS_MNEMONIC_PADDQ: return binary("std::uint64_t", "a + b");
        case ZYDIS_MNEMONIC_PSUBB: return binary("std::uint8_t", "a - b");
        case ZYDIS_MNEMONIC_PSUBW: return binary("std::uint16_t", "a - b");
        case ZYDIS_MNEMONIC_PSUBD: return binary("std::uint32_t", "a - b");
        case ZYDIS_MNEMONIC_PSUBQ: return binary("std::uint64_t", "a - b");
        case ZYDIS_MNEMONIC_PADDSB: return binary("std::int8_t", "rx::Saturate<int, std::int8_t>(int{a} + b)");
        case ZYDIS_MNEMONIC_PADDSW: return binary("std::int16_t", "rx::Saturate<int, std::int16_t>(int{a} + b)");
        case ZYDIS_MNEMONIC_PSUBSB: return binary("std::int8_t", "rx::Saturate<int, std::int8_t>(int{a} - b)");
        case ZYDIS_MNEMONIC_PSUBSW: return binary("std::int16_t", "rx::Saturate<int, std::int16_t>(int{a} - b)");
        case ZYDIS_MNEMONIC_PADDUSB: return binary("std::uint8_t", "rx::Saturate<int, std::uint8_t>(int{a} + b)");
        case ZYDIS_MNEMONIC_PADDUSW: return binary("std::uint16_t", "rx::Saturate<int, std::uint16_t>(int{a} + b)");
        case ZYDIS_MNEMONIC_PSUBUSB: return binary("std::uint8_t", "rx::Saturate<int, std::uint8_t>(int{a} - b)");
        case ZYDIS_MNEMONIC_PSUBUSW: return binary("std::uint16_t", "rx::Saturate<int, std::uint16_t>(int{a} - b)");
        case ZYDIS_MNEMONIC_PCMPEQB: return binary("std::uint8_t", "a == b ? 0xFF : 0");
        case ZYDIS_MNEMONIC_PCMPEQW: return binary("std::uint16_t", "a == b ? 0xFFFF : 0");
        case ZYDIS_MNEMONIC_PCMPEQD: return binary("std::uint32_t", "a == b ? ~0u : 0u");
        case ZYDIS_MNEMONIC_PCMPEQQ: return binary("std::uint64_t", "a == b ? ~0ull : 0ull");
        case ZYDIS_MNEMONIC_PCMPGTB: return binary("std::int8_t", "a > b ? -1 : 0");
        case ZYDIS_MNEMONIC_PCMPGTW: return binary("std::int16_t", "a > b ? -1 : 0");
        case ZYDIS_MNEMONIC_PCMPGTD: return binary("std::int32_t", "a > b ? -1 : 0");
        case ZYDIS_MNEMONIC_PCMPGTQ: return binary("std::int64_t", "a > b ? -1 : 0");
        case ZYDIS_MNEMONIC_PMULLW: return binary("std::uint16_t", "a * b");
        case ZYDIS_MNEMONIC_PMULLD: return binary("std::uint32_t", "a * b");
        case ZYDIS_MNEMONIC_PMULHW: return binary("std::int16_t", "(int{a} * b) >> 16");
        case ZYDIS_MNEMONIC_PMULHUW: return binary("std::uint16_t", "(unsigned{a} * b) >> 16");
        case ZYDIS_MNEMONIC_PMULHRSW: return call("MultiplyHighRoundScale");
        case ZYDIS_MNEMONIC_PMULUDQ: return call("MultiplyUnsignedEven");
        case ZYDIS_MNEMONIC_PMULDQ: return call("MultiplySignedEven");
        case ZYDIS_MNEMONIC_PMADDWD: return call("MultiplyAddWords");
        case ZYDIS_MNEMONIC_PMADDUBSW: return call("MultiplyAddBytes");
        case ZYDIS_MNEMONIC_PSADBW: return typed("SumAbsoluteDifferences", "std::uint8_t");
        case ZYDIS_MNEMONIC_PAVGB: return binary("std::uint8_t", "(unsigned{a} + b + 1) >> 1");
        case ZYDIS_MNEMONIC_PAVGW: return binary("std::uint16_t", "(unsigned{a} + b + 1) >> 1");
        case ZYDIS_MNEMONIC_PMINUB: return binary("std::uint8_t", "a < b ? a : b");
        case ZYDIS_MNEMONIC_PMAXUB: return binary("std::uint8_t", "a > b ? a : b");
        case ZYDIS_MNEMONIC_PMINSB: return binary("std::int8_t", "a < b ? a : b");
        case ZYDIS_MNEMONIC_PMAXSB: return binary("std::int8_t", "a > b ? a : b");
        case ZYDIS_MNEMONIC_PMINUW: return binary("std::uint16_t", "a < b ? a : b");
        case ZYDIS_MNEMONIC_PMAXUW: return binary("std::uint16_t", "a > b ? a : b");
        case ZYDIS_MNEMONIC_PMINSW: return binary("std::int16_t", "a < b ? a : b");
        case ZYDIS_MNEMONIC_PMAXSW: return binary("std::int16_t", "a > b ? a : b");
        case ZYDIS_MNEMONIC_PMINUD: return binary("std::uint32_t", "a < b ? a : b");
        case ZYDIS_MNEMONIC_PMAXUD: return binary("std::uint32_t", "a > b ? a : b");
        case ZYDIS_MNEMONIC_PMINSD: return binary("std::int32_t", "a < b ? a : b");
        case ZYDIS_MNEMONIC_PMAXSD: return binary("std::int32_t", "a > b ? a : b");
        case ZYDIS_MNEMONIC_PABSB: return unary("std::int8_t", "b < 0 ? -b : b");
        case ZYDIS_MNEMONIC_PABSW: return unary("std::int16_t", "b < 0 ? -b : b");
        case ZYDIS_MNEMONIC_PABSD: return unary("std::int32_t", "b < 0 ? static_cast<std::int32_t>(0u - static_cast<std::uint32_t>(b)) : b");
        case ZYDIS_MNEMONIC_PSIGNB: return typed("Sign", "std::int8_t");
        case ZYDIS_MNEMONIC_PSIGNW: return typed("Sign", "std::int16_t");
        case ZYDIS_MNEMONIC_PSIGND: return typed("Sign", "std::int32_t");
        case ZYDIS_MNEMONIC_PHADDW: return typed("HorizontalAdd", "std::uint16_t");
        case ZYDIS_MNEMONIC_PHADDD: return typed("HorizontalAdd", "std::uint32_t");
        case ZYDIS_MNEMONIC_PHSUBW: return typed("HorizontalSubtract", "std::uint16_t");
        case ZYDIS_MNEMONIC_PHSUBD: return typed("HorizontalSubtract", "std::uint32_t");
        case ZYDIS_MNEMONIC_PHADDSW: return call("HorizontalSaturate<false>");
        case ZYDIS_MNEMONIC_PHSUBSW: return call("HorizontalSaturate<true>");
        case ZYDIS_MNEMONIC_PSLLW: return shift("ShiftLeft", "std::uint16_t");
        case ZYDIS_MNEMONIC_PSLLD: return shift("ShiftLeft", "std::uint32_t");
        case ZYDIS_MNEMONIC_PSLLQ: return shift("ShiftLeft", "std::uint64_t");
        case ZYDIS_MNEMONIC_PSRLW: return shift("ShiftRight", "std::uint16_t");
        case ZYDIS_MNEMONIC_PSRLD: return shift("ShiftRight", "std::uint32_t");
        case ZYDIS_MNEMONIC_PSRLQ: return shift("ShiftRight", "std::uint64_t");
        case ZYDIS_MNEMONIC_PSRAW: return shift("ShiftRightArithmetic", "std::uint16_t");
        case ZYDIS_MNEMONIC_PSRAD: return shift("ShiftRightArithmetic", "std::uint32_t");
        case ZYDIS_MNEMONIC_PSLLDQ: return std::format("rx::ByteShiftLeft({}, {})", a, imm);
        case ZYDIS_MNEMONIC_PSRLDQ: return std::format("rx::ByteShiftRight({}, {})", a, imm);
        case ZYDIS_MNEMONIC_PACKSSWB: return std::format("rx::Pack<std::int16_t, std::int8_t>({}, {})", a, b);
        case ZYDIS_MNEMONIC_PACKSSDW: return std::format("rx::Pack<std::int32_t, std::int16_t>({}, {})", a, b);
        case ZYDIS_MNEMONIC_PACKUSWB: return std::format("rx::Pack<std::int16_t, std::uint8_t>({}, {})", a, b);
        case ZYDIS_MNEMONIC_PACKUSDW: return std::format("rx::Pack<std::int32_t, std::uint16_t>({}, {})", a, b);
        case ZYDIS_MNEMONIC_PMOVZXBW: return std::format("rx::Extend<std::uint8_t, std::uint16_t>({})", b);
        case ZYDIS_MNEMONIC_PMOVZXBD: return std::format("rx::Extend<std::uint8_t, std::uint32_t>({})", b);
        case ZYDIS_MNEMONIC_PMOVZXBQ: return std::format("rx::Extend<std::uint8_t, std::uint64_t>({})", b);
        case ZYDIS_MNEMONIC_PMOVZXWD: return std::format("rx::Extend<std::uint16_t, std::uint32_t>({})", b);
        case ZYDIS_MNEMONIC_PMOVZXWQ: return std::format("rx::Extend<std::uint16_t, std::uint64_t>({})", b);
        case ZYDIS_MNEMONIC_PMOVZXDQ: return std::format("rx::Extend<std::uint32_t, std::uint64_t>({})", b);
        case ZYDIS_MNEMONIC_PMOVSXBW: return std::format("rx::Extend<std::int8_t, std::int16_t>({})", b);
        case ZYDIS_MNEMONIC_PMOVSXBD: return std::format("rx::Extend<std::int8_t, std::int32_t>({})", b);
        case ZYDIS_MNEMONIC_PMOVSXBQ: return std::format("rx::Extend<std::int8_t, std::int64_t>({})", b);
        case ZYDIS_MNEMONIC_PMOVSXWD: return std::format("rx::Extend<std::int16_t, std::int32_t>({})", b);
        case ZYDIS_MNEMONIC_PMOVSXWQ: return std::format("rx::Extend<std::int16_t, std::int64_t>({})", b);
        case ZYDIS_MNEMONIC_PMOVSXDQ: return std::format("rx::Extend<std::int32_t, std::int64_t>({})", b);
        case ZYDIS_MNEMONIC_BLENDPS: return std::format("rx::Blend<std::uint32_t>({}, {}, {})", a, b, (imm >> (4 * in.half)) & 0xF);
        case ZYDIS_MNEMONIC_BLENDPD: return std::format("rx::Blend<std::uint64_t>({}, {}, {})", a, b, (imm >> (2 * in.half)) & 3);
        case ZYDIS_MNEMONIC_PBLENDW: return std::format("rx::Blend<std::uint16_t>({}, {}, {})", a, b, imm);
        case ZYDIS_MNEMONIC_BLENDVPS: return std::format("rx::BlendVariable<float>({}, {}, {})", a, b, in.mask);
        case ZYDIS_MNEMONIC_BLENDVPD: return std::format("rx::BlendVariable<double>({}, {}, {})", a, b, in.mask);
        case ZYDIS_MNEMONIC_PBLENDVB: return std::format("rx::BlendBytes({}, {}, {})", a, b, in.mask);
        case ZYDIS_MNEMONIC_INSERTPS: return std::format("rx::InsertFloat({}, {}, {}, {})", a, b, imm, sourceIsMemory ? "true" : "false");
        case ZYDIS_MNEMONIC_PINSRB:
        case ZYDIS_MNEMONIC_PINSRW:
        case ZYDIS_MNEMONIC_PINSRD:
        case ZYDIS_MNEMONIC_PINSRQ: {
            const unsigned lane = mnemonic == ZYDIS_MNEMONIC_PINSRB ? 8 : mnemonic == ZYDIS_MNEMONIC_PINSRW ? 16 : mnemonic == ZYDIS_MNEMONIC_PINSRQ ? 64 : 32;
            return std::format("rx::WithLane<{0}>({1}, {2}, {3})", Unsigned(lane), a, imm % (128 / lane), Read(*in.source, lane));
        }
        default:
            return {};
        }
    }

    static bool IsFlagCompare(ZydisMnemonic mnemonic) {
        return mnemonic == ZYDIS_MNEMONIC_UCOMISS || mnemonic == ZYDIS_MNEMONIC_COMISS || mnemonic == ZYDIS_MNEMONIC_UCOMISD ||
            mnemonic == ZYDIS_MNEMONIC_COMISD;
    }

    void EmitFlagCompare(const Decoded& decoded, ZydisMnemonic mnemonic) {
        const std::string type = mnemonic == ZYDIS_MNEMONIC_UCOMISS || mnemonic == ZYDIS_MNEMONIC_COMISS ? "float" : "double";
        Line(std::format("rx::CompareFlags<{0}>(flags, rx::Lane<{0}>({1}, 0), rx::Lane<{0}>({2}, 0));", type, Half(decoded.Op(0), 0), Half(decoded.Op(1), 0)));
    }

    bool EmitVectorToScalar(const Decoded& decoded, ZydisMnemonic mnemonic) {
        const auto& op0 = decoded.Op(0);
        const auto& op1 = decoded.Op(1);
        switch (mnemonic) {
        case ZYDIS_MNEMONIC_MOVSS:
        case ZYDIS_MNEMONIC_MOVSD:
            if (!IsMemory(op0) || !IsVector(op1)) return false;
            Line(std::format("rx::Store<{0}>(ea, rx::Lane<{0}>({1}, 0));", mnemonic == ZYDIS_MNEMONIC_MOVSS ? "std::uint32_t" : "std::uint64_t", Half(op1, 0)));
            return true;
        case ZYDIS_MNEMONIC_MOVD:
        case ZYDIS_MNEMONIC_MOVQ: {
            if (!IsVector(op1)) return false;
            const unsigned bits = mnemonic == ZYDIS_MNEMONIC_MOVD ? 32 : 64;
            Line(Write(op0, bits, std::format("static_cast<{}>(({}).lo)", Unsigned(bits), Half(op1, 0))));
            return true;
        }
        case ZYDIS_MNEMONIC_MOVAPS: case ZYDIS_MNEMONIC_MOVUPS: case ZYDIS_MNEMONIC_MOVAPD: case ZYDIS_MNEMONIC_MOVUPD:
        case ZYDIS_MNEMONIC_MOVDQA: case ZYDIS_MNEMONIC_MOVDQU:
        case ZYDIS_MNEMONIC_MOVNTPS: case ZYDIS_MNEMONIC_MOVNTPD: case ZYDIS_MNEMONIC_MOVNTDQ:
            if (!IsMemory(op0) || !IsVector(op1)) return false;
            Line(std::format("rx::StoreVector(ea, {});", Half(op1, 0)));
            if (op1.size == 256) Line(std::format("rx::StoreVector(ea + 16, {});", Half(op1, 1)));
            return true;
        case ZYDIS_MNEMONIC_MOVHPS:
        case ZYDIS_MNEMONIC_MOVHPD:
            if (!IsMemory(op0) || !IsVector(op1)) return false;
            Line(std::format("rx::Store<std::uint64_t>(ea, ({}).hi);", Half(op1, 0)));
            return true;
        case ZYDIS_MNEMONIC_MOVLPS:
        case ZYDIS_MNEMONIC_MOVLPD:
            if (!IsMemory(op0) || !IsVector(op1)) return false;
            Line(std::format("rx::Store<std::uint64_t>(ea, ({}).lo);", Half(op1, 0)));
            return true;
        case ZYDIS_MNEMONIC_MOVNTSS:
        case ZYDIS_MNEMONIC_MOVNTSD:
            Line(std::format("rx::Store<{0}>(ea, rx::Lane<{0}>({1}, 0));", Unsigned(op0.size), Half(op1, 0)));
            return true;
        case ZYDIS_MNEMONIC_MOVNTI:
            Line(Write(op0, op0.size, Read(op1, op0.size)));
            return true;
        case ZYDIS_MNEMONIC_CVTTSS2SI:
        case ZYDIS_MNEMONIC_CVTTSD2SI:
        case ZYDIS_MNEMONIC_CVTSS2SI:
        case ZYDIS_MNEMONIC_CVTSD2SI: {
            const bool truncate = mnemonic == ZYDIS_MNEMONIC_CVTTSS2SI || mnemonic == ZYDIS_MNEMONIC_CVTTSD2SI;
            const bool single = mnemonic == ZYDIS_MNEMONIC_CVTTSS2SI || mnemonic == ZYDIS_MNEMONIC_CVTSS2SI;
            Line(Write(op0, op0.size, std::format("static_cast<{}>(rx::{}<{}>(rx::Lane<{}>({}, 0)))", Unsigned(op0.size),
                truncate ? "ConvertTruncate" : "ConvertRound", Signed(op0.size), single ? "float" : "double", Half(op1, 0))));
            return true;
        }
        case ZYDIS_MNEMONIC_PMOVMSKB:
            if (op1.size == 256) {
                Line(Write(op0, op0.size, std::format("rx::ByteMoveMask({}) | (rx::ByteMoveMask({}) << 16)", Half(op1, 0), Half(op1, 1))));
            } else {
                Line(Write(op0, op0.size, std::format("rx::ByteMoveMask({})", Half(op1, 0))));
            }
            return true;
        case ZYDIS_MNEMONIC_MOVMSKPS:
        case ZYDIS_MNEMONIC_MOVMSKPD: {
            const std::string type = mnemonic == ZYDIS_MNEMONIC_MOVMSKPS ? "float" : "double";
            if (op1.size == 256) {
                Line(Write(op0, op0.size, std::format("rx::MoveMask<{0}>({1}) | (rx::MoveMask<{0}>({2}) << {3})", type, Half(op1, 0), Half(op1, 1),
                    mnemonic == ZYDIS_MNEMONIC_MOVMSKPS ? 4 : 2)));
            } else {
                Line(Write(op0, op0.size, std::format("rx::MoveMask<{}>({})", type, Half(op1, 0))));
            }
            return true;
        }
        case ZYDIS_MNEMONIC_PEXTRB:
        case ZYDIS_MNEMONIC_PEXTRW:
        case ZYDIS_MNEMONIC_PEXTRD:
        case ZYDIS_MNEMONIC_PEXTRQ:
        case ZYDIS_MNEMONIC_EXTRACTPS: {
            const unsigned lane = mnemonic == ZYDIS_MNEMONIC_PEXTRB ? 8 : mnemonic == ZYDIS_MNEMONIC_PEXTRW ? 16 : mnemonic == ZYDIS_MNEMONIC_PEXTRQ ? 64 : 32;
            const std::string value = std::format("rx::Lane<{}>({}, {})", Unsigned(lane), Half(op1, 0), ImmediateOf(decoded.Op(2)) % (128 / lane));
            Line(Write(op0, IsMemory(op0) ? lane : op0.size, value));
            return true;
        }
        default:
            return false;
        }
    }

    static std::string FieldMask(const std::string& length) {
        return std::format("({0} == 0 ? ~std::uint64_t{{0}} : (std::uint64_t{{1}} << {0}) - 1)", length);
    }

    bool EmitBitField(const Decoded& decoded, ZydisMnemonic mnemonic, int d) {
        const bool insert = mnemonic == ZYDIS_MNEMONIC_INSERTQ;
        const auto& op1 = decoded.Op(1);
        std::string length;
        std::string index;
        std::string source = "rx::V128{0, 0}";
        if (op1.type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
            if (insert || decoded.Visible() != 3) return false;
            length = std::to_string(ImmediateOf(op1) & 63);
            index = std::to_string(ImmediateOf(decoded.Op(2)) & 63);
        } else {
            if (!IsVector(op1)) return false;
            source = Half(op1, 0);
            if (decoded.Visible() == 4 && insert) {
                length = std::to_string(ImmediateOf(decoded.Op(2)) & 63);
                index = std::to_string(ImmediateOf(decoded.Op(3)) & 63);
            } else if (decoded.Visible() == 2) {
                const std::string fields = insert ? "s.hi" : "s.lo";
                length = std::format("static_cast<unsigned>({} & 63)", fields);
                index = std::format("static_cast<unsigned>(({} >> 8) & 63)", fields);
            } else {
                return false;
            }
        }
        const std::string result = insert
            ? std::format("rx::V128{{(v{0}.lo & ~(m << i)) | ((s.lo & m) << i), v{0}.hi}}", d)
            : std::format("rx::V128{{(v{0}.lo >> i) & m, v{0}.hi}}", d);
        Line(std::format("{{ const rx::V128 s = {0}; const unsigned l = {1}; const unsigned i = {2}; const std::uint64_t m = {3}; v{4} = {5}; }}", source, length, index,
            FieldMask("l"), d, result));
        return true;
    }

    bool EmitVector(const Decoded& decoded) {
        const auto mnemonic = decoded.instruction.mnemonic;
        const auto& op0 = decoded.Op(0);
        if (!IsVector(op0)) return EmitVectorToScalar(decoded, mnemonic);
        const int d = VectorIndex(op0.reg.value);
        if (EmitCrypto(decoded)) return true;
        if (mnemonic == ZYDIS_MNEMONIC_INSERTQ || mnemonic == ZYDIS_MNEMONIC_EXTRQ) return EmitBitField(decoded, mnemonic, d);
        if (IsFlagCompare(mnemonic)) {
            EmitFlagCompare(decoded, mnemonic);
            return true;
        }
        if (mnemonic == ZYDIS_MNEMONIC_PTEST) {
            Line(std::format("rx::TestFlags(flags, v{}, {});", d, Half(decoded.Op(1), 0)));
            return true;
        }
        LaneInputs in;
        in.a = std::format("v{}", d);
        const auto& source = decoded.Op(1);
        if (source.type != ZYDIS_OPERAND_TYPE_IMMEDIATE) {
            in.source = &source;
            in.b = Half(source, 0);
            in.count = std::format("({}).lo", in.b);
        }
        const auto& last = decoded.Op(decoded.Visible() - 1);
        if (last.type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
            in.imm = ImmediateOf(last);
            in.count = std::to_string(in.imm);
        }
        in.mask = "v0";
        const std::string expression = LaneExpression(mnemonic, in);
        if (expression.empty()) return false;
        Line(std::format("v{} = {};", d, expression));
        return true;
    }

    static ZydisMnemonic LegacyMnemonic(ZydisMnemonic mnemonic) {
        static const auto table = [] {
            std::unordered_map<std::string, ZydisMnemonic> names;
            for (int value = 0; value <= ZYDIS_MNEMONIC_MAX_VALUE; ++value) {
                const auto current = static_cast<ZydisMnemonic>(value);
                if (const char* name = ZydisMnemonicGetString(current)) names.emplace(name, current);
            }
            return names;
        }();
        const std::string_view name = ZydisMnemonicGetString(mnemonic);
        if (name.size() < 2 || name[0] != 'v') return ZYDIS_MNEMONIC_INVALID;
        const auto found = table.find(std::string(name.substr(1)));
        return found == table.end() ? ZYDIS_MNEMONIC_INVALID : found->second;
    }

    void WriteVector(int index, const std::string& low, const std::string& high) {
        Line(std::format("{{ const rx::V128 low = {}; const rx::V128 high = {}; v{} = low; h{} = high; }}", low, high.empty() ? "rx::V128{0, 0}" : high, index, index));
    }

    void WriteVector(int index, const std::string& pair) {
        Line(std::format("{{ const rx::V256 pair = {}; v{} = pair.low; h{} = pair.high; }}", pair, index, index));
    }

    bool EmitFusedMultiply(const Decoded& decoded) {
        const std::string_view name = ZydisMnemonicGetString(decoded.instruction.mnemonic);
        if (!name.starts_with("vfm") && !name.starts_with("vfnm")) return false;
        const std::string_view suffix = name.substr(name.size() - 2);
        const std::string_view order = name.substr(name.size() - 5, 3);
        const std::string_view kind = name.substr(1, name.size() - 6);
        if (suffix != "ps" && suffix != "pd" && suffix != "ss" && suffix != "sd") return false;
        const std::string type = suffix[1] == 's' ? "float" : "double";
        const bool packed = suffix[0] == 'p';
        std::string product;
        std::string addend;
        if (order == "132") {
            product = "d, z";
            addend = "y";
        } else if (order == "213") {
            product = "y, d";
            addend = "z";
        } else if (order == "231") {
            product = "y, z";
            addend = "d";
        } else {
            return false;
        }
        std::string body;
        if (kind == "fmadd") body = std::format("std::fma({}, {})", product, addend);
        else if (kind == "fmsub") body = std::format("std::fma({}, -{})", product, addend);
        else if (kind == "fnmadd") body = std::format("std::fma(-{}, {})", product, addend);
        else if (kind == "fnmsub") body = std::format("std::fma(-{}, -{})", product, addend);
        else if (kind == "fmaddsub") body = std::format("(index & 1) != 0 ? std::fma({0}, {1}) : std::fma({0}, -{1})", product, addend);
        else if (kind == "fmsubadd") body = std::format("(index & 1) != 0 ? std::fma({0}, -{1}) : std::fma({0}, {1})", product, addend);
        else return false;
        const auto& destination = decoded.Op(0);
        const int d = VectorIndex(destination.reg.value);
        const auto expression = [&](unsigned half) {
            const std::string lambda = std::format("[]({0} d, {0} y, {0} z, int index) {{ static_cast<void>(index); return static_cast<{0}>({1}); }}", type, body);
            const std::string x = Half(destination, half);
            const std::string y = Half(decoded.Op(1), half);
            const std::string z = Half(decoded.Op(2), half);
            if (packed) return std::format("rx::Map3<{}>({}, {}, {}, {})", type, x, y, z, lambda);
            return std::format("rx::WithLane<{0}>({1}, 0, ({2})(rx::Lane<{0}>({1}, 0), rx::Lane<{0}>({3}, 0), rx::Lane<{0}>({4}, 0), 0))", type, x, lambda, y, z);
        };
        WriteVector(d, expression(0), destination.size == 256 ? expression(1) : std::string{});
        return true;
    }

    bool EmitCrypto(const Decoded& decoded) {
        const auto mnemonic = decoded.instruction.mnemonic;
        const auto& op0 = decoded.Op(0);
        if (!IsVector(op0)) return false;
        std::string_view helper;
        unsigned shape = 0;
        switch (mnemonic) {
        case ZYDIS_MNEMONIC_SHA1RNDS4: helper = "Sha1Rnds4"; shape = 3; break;
        case ZYDIS_MNEMONIC_SHA1NEXTE: helper = "Sha1NextE"; shape = 1; break;
        case ZYDIS_MNEMONIC_SHA1MSG1: helper = "Sha1Msg1"; shape = 1; break;
        case ZYDIS_MNEMONIC_SHA1MSG2: helper = "Sha1Msg2"; shape = 1; break;
        case ZYDIS_MNEMONIC_AESENC: case ZYDIS_MNEMONIC_VAESENC: helper = "AesEncryptRound"; shape = 1; break;
        case ZYDIS_MNEMONIC_AESENCLAST: case ZYDIS_MNEMONIC_VAESENCLAST: helper = "AesEncryptLast"; shape = 1; break;
        case ZYDIS_MNEMONIC_AESDEC: case ZYDIS_MNEMONIC_VAESDEC: helper = "AesDecryptRound"; shape = 1; break;
        case ZYDIS_MNEMONIC_AESDECLAST: case ZYDIS_MNEMONIC_VAESDECLAST: helper = "AesDecryptLast"; shape = 1; break;
        case ZYDIS_MNEMONIC_AESIMC: case ZYDIS_MNEMONIC_VAESIMC: helper = "AesInverseMixColumns"; shape = 2; break;
        case ZYDIS_MNEMONIC_AESKEYGENASSIST: case ZYDIS_MNEMONIC_VAESKEYGENASSIST: helper = "AesKeyGenerate"; shape = 2; break;
        default: return false;
        }
        const bool vex = decoded.instruction.encoding == ZYDIS_INSTRUCTION_ENCODING_VEX;
        const auto& last = decoded.Op(decoded.Visible() - 1);
        const bool immediate = last.type == ZYDIS_OPERAND_TYPE_IMMEDIATE;
        if (immediate != (shape == 3 || helper == "AesKeyGenerate")) return false;
        std::vector<unsigned> operands;
        for (unsigned index = 0; index < decoded.Visible(); ++index) {
            if (decoded.Op(index).type != ZYDIS_OPERAND_TYPE_IMMEDIATE) operands.push_back(index);
        }
        if (operands.size() != (shape == 1 && vex ? 3u : 2u)) return false;
        const bool unary = shape == 2;
        const unsigned state = vex && operands.size() == 3 ? operands[1] : operands[0];
        const unsigned other = operands.back();
        const int d = VectorIndex(op0.reg.value);
        const bool wide = op0.size == 256;
        if (wide && !helper.starts_with("Aes")) return false;
        const auto line = [&](unsigned part) {
            const std::string suffix = immediate ? std::format(", {}", ImmediateOf(last)) : std::string();
            if (unary) return std::format("rx::{}({}{})", helper, Half(decoded.Op(other), part), suffix);
            return std::format("rx::{}({}, {}{})", helper, Half(decoded.Op(state), part), Half(decoded.Op(other), part), suffix);
        };
        Line(std::format("v{} = {};", d, line(0)));
        if (wide) Line(std::format("h{} = {};", d, line(1)));
        return true;
    }

    bool EmitGather(const Decoded& decoded) {
        const auto mnemonic = decoded.instruction.mnemonic;
        const auto& op0 = decoded.Op(0);
        const auto& op1 = decoded.Op(1);
        const auto& op2 = decoded.Op(2);
        if (decoded.Visible() != 3 || !IsMemory(op1) || !IsVector(op0) || !IsVector(op2)) return false;
        const ZydisRegister gatherIndex = op1.mem.index;
        const int i = VectorIndex(gatherIndex);
        const int d = VectorIndex(op0.reg.value);
        const int m = VectorIndex(op2.reg.value);
        if (i < 0 || d < 0 || m < 0 || op0.size == 0) return false;
        const unsigned indexBits = GatherUsesWideIndex(mnemonic) ? 64 : 32;
        const unsigned dataBits = GatherUsesWideData(mnemonic) ? 64 : 32;
        const unsigned indexWidth = ZydisRegisterGetWidth(ZYDIS_MACHINE_MODE_LONG_64, gatherIndex);
        const unsigned lanes = std::min(op0.size / dataBits, indexWidth / indexBits);
        const unsigned indexPerHalf = 128 / indexBits;
        const unsigned dataPerHalf = 128 / dataBits;
        const bool wide = op0.size == 256;
        std::string base = "0";
        if (op1.mem.base != ZYDIS_REGISTER_NONE && op1.mem.base != ZYDIS_REGISTER_RIP) base = std::format("static_cast<std::uint64_t>({})", ReadGpr(op1.mem.base));
        if (op1.mem.disp.has_displacement && op1.mem.disp.value != 0) base += std::format(" + {}", Literal(static_cast<std::uint64_t>(op1.mem.disp.value)));
        const unsigned scale = op1.mem.scale;
        Line(std::format("{{ const std::uint64_t gather_base = {};", base));
        Line(std::format("rx::V128 gather_data_0 = v{0}, gather_data_1 = {1}, gather_mask_0 = v{2}, gather_mask_1 = {3}, gather_index_0 = v{4}, gather_index_1 = {5};", d,
            wide ? std::format("h{}", d) : "rx::V128{0, 0}", m, wide ? std::format("h{}", m) : "rx::V128{0, 0}", i, indexWidth == 256 ? std::format("h{}", i) : "rx::V128{0, 0}"));
        for (unsigned lane = 0; lane < lanes; ++lane) {
            const unsigned dataHalf = lane / dataPerHalf;
            const unsigned dataIndex = lane % dataPerHalf;
            Line(std::format("if ((rx::Lane<{0}>(gather_mask_{1}, {2}) >> {3}) != 0) {{ rx::SetLane<{0}>(gather_mask_{1}, {2}, 0); rx::SetLane<{0}>(gather_data_{4}, {5}, "
                             "rx::Load<{0}>(gather_base + static_cast<std::uint64_t>(rx::Lane<{6}>(gather_index_{7}, {8})) * {9})); }}",
                Unsigned(dataBits), dataHalf, dataIndex, dataBits - 1, dataHalf, dataIndex, Unsigned(indexBits), lane / indexPerHalf, lane % indexPerHalf, scale));
        }
        for (unsigned lane = lanes; !wide && lane < dataPerHalf; ++lane) {
            Line(std::format("rx::SetLane<{0}>(gather_data_0, {1}, 0); rx::SetLane<{0}>(gather_mask_0, {1}, 0);", Unsigned(dataBits), lane));
        }
        std::string tail = std::format("v{0} = gather_data_0; h{0} = {1};", d, wide ? "gather_data_1" : "rx::V128{0, 0}");
        if (d != m) tail += std::format(" v{0} = gather_mask_0; h{0} = {1};", m, wide ? "gather_mask_1" : "rx::V128{0, 0}");
        Line(tail);
        Line("}");
        return true;
    }

    bool EmitAvxVector(const Decoded& decoded) {
        const auto mnemonic = decoded.instruction.mnemonic;
        const auto& op0 = decoded.Op(0);
        const int d = VectorIndex(op0.reg.value);
        const bool wide = op0.size == 256;
        if (EmitCrypto(decoded)) return true;
        std::vector<unsigned> registers;
        unsigned imm = 0;
        for (unsigned index = 0; index < decoded.Visible(); ++index) {
            if (decoded.Op(index).type == ZYDIS_OPERAND_TYPE_IMMEDIATE) imm = ImmediateOf(decoded.Op(index));
            else registers.push_back(index);
        }
        const auto half = [&](unsigned operand, unsigned part) { return Half(decoded.Op(registers.at(operand)), part); };
        if (IsGather(mnemonic)) return EmitGather(decoded);
        switch (mnemonic) {
        case ZYDIS_MNEMONIC_VPTEST:
            if (wide) Line(std::format("rx::TestFlags(flags, {}, {}, {}, {});", half(0, 0), half(1, 0), half(0, 1), half(1, 1)));
            else Line(std::format("rx::TestFlags(flags, {}, {});", half(0, 0), half(1, 0)));
            return true;
        case ZYDIS_MNEMONIC_VTESTPS:
        case ZYDIS_MNEMONIC_VTESTPD: {
            const std::string type = mnemonic == ZYDIS_MNEMONIC_VTESTPS ? "float" : "double";
            const auto sign = [&](unsigned operand, unsigned part) { return std::format("rx::SignBits<{}>({})", type, half(operand, part)); };
            if (wide) Line(std::format("rx::TestFlags(flags, {}, {}, {}, {});", sign(0, 0), sign(1, 0), sign(0, 1), sign(1, 1)));
            else Line(std::format("rx::TestFlags(flags, {}, {});", sign(0, 0), sign(1, 0)));
            return true;
        }
        case ZYDIS_MNEMONIC_VBROADCASTSS:
        case ZYDIS_MNEMONIC_VPBROADCASTB:
        case ZYDIS_MNEMONIC_VPBROADCASTW:
        case ZYDIS_MNEMONIC_VPBROADCASTD:
        case ZYDIS_MNEMONIC_VBROADCASTSD:
        case ZYDIS_MNEMONIC_VPBROADCASTQ: {
            const unsigned lane = mnemonic == ZYDIS_MNEMONIC_VPBROADCASTB ? 8 : mnemonic == ZYDIS_MNEMONIC_VPBROADCASTW ? 16
                : (mnemonic == ZYDIS_MNEMONIC_VBROADCASTSD || mnemonic == ZYDIS_MNEMONIC_VPBROADCASTQ) ? 64 : 32;
            const auto& source = decoded.Op(registers.at(1));
            const std::string value = IsMemory(source) ? std::format("rx::Load<{}>(ea)", Unsigned(lane)) : std::format("rx::Lane<{}>({}, 0)", Unsigned(lane), half(1, 0));
            Line(std::format("{{ const rx::V128 value = rx::Broadcast<{}>({}); v{} = value; h{} = {}; }}", Unsigned(lane), value, d, d, wide ? "value" : "rx::V128{0, 0}"));
            return true;
        }
        case ZYDIS_MNEMONIC_VBROADCASTF128:
        case ZYDIS_MNEMONIC_VBROADCASTI128:
            Line(std::format("{{ const rx::V128 value = rx::LoadVector(ea); v{} = value; h{} = value; }}", d, d));
            return true;
        case ZYDIS_MNEMONIC_VINSERTF128:
        case ZYDIS_MNEMONIC_VINSERTI128:
            if ((imm & 1) != 0) WriteVector(d, half(1, 0), half(2, 0));
            else WriteVector(d, half(2, 0), half(1, 1));
            return true;
        case ZYDIS_MNEMONIC_VEXTRACTF128:
        case ZYDIS_MNEMONIC_VEXTRACTI128:
            WriteVector(d, half(1, (imm & 1) != 0 ? 1 : 0), {});
            return true;
        case ZYDIS_MNEMONIC_VPERM2F128:
        case ZYDIS_MNEMONIC_VPERM2I128:
            WriteVector(d, std::format("rx::Permute2x128({}, {}, {}, {}, {})", half(1, 0), half(1, 1), half(2, 0), half(2, 1), imm));
            return true;
        case ZYDIS_MNEMONIC_VPERMQ:
        case ZYDIS_MNEMONIC_VPERMPD:
            WriteVector(d, std::format("rx::Permute4x64({}, {}, {})", half(1, 0), half(1, 1), imm));
            return true;
        case ZYDIS_MNEMONIC_VPERMD:
        case ZYDIS_MNEMONIC_VPERMPS:
            WriteVector(d, std::format("rx::Permute8x32({}, {}, {}, {})", half(2, 0), half(2, 1), half(1, 0), half(1, 1)));
            return true;
        case ZYDIS_MNEMONIC_VPERMILPS:
        case ZYDIS_MNEMONIC_VPERMILPD: {
            const bool single = mnemonic == ZYDIS_MNEMONIC_VPERMILPS;
            const bool immediate = registers.size() == 2;
            const auto part = [&](unsigned which) {
                if (immediate && single) return std::format("rx::Shuffle32({}, {})", half(1, which), imm);
                if (immediate) return std::format("rx::ShuffleDouble({0}, {0}, {1})", half(1, which), (imm >> (2 * which)) & 3);
                return std::format("rx::PermuteVariable{}({}, {})", single ? 32 : 64, half(1, which), half(2, which));
            };
            WriteVector(d, part(0), wide ? part(1) : std::string{});
            return true;
        }
        case ZYDIS_MNEMONIC_VPBLENDD: {
            const auto part = [&](unsigned which) { return std::format("rx::Blend<std::uint32_t>({}, {}, {})", half(1, which), half(2, which), (imm >> (4 * which)) & 0xF); };
            WriteVector(d, part(0), wide ? part(1) : std::string{});
            return true;
        }
        case ZYDIS_MNEMONIC_VPSLLVD: case ZYDIS_MNEMONIC_VPSLLVQ:
        case ZYDIS_MNEMONIC_VPSRLVD: case ZYDIS_MNEMONIC_VPSRLVQ:
        case ZYDIS_MNEMONIC_VPSRAVD: {
            const bool quad = mnemonic == ZYDIS_MNEMONIC_VPSLLVQ || mnemonic == ZYDIS_MNEMONIC_VPSRLVQ;
            const unsigned bits = quad ? 64 : 32;
            std::string body;
            if (mnemonic == ZYDIS_MNEMONIC_VPSLLVD || mnemonic == ZYDIS_MNEMONIC_VPSLLVQ) body = std::format("b >= {} ? 0 : a << b", bits);
            else if (mnemonic == ZYDIS_MNEMONIC_VPSRAVD) body = "static_cast<std::uint32_t>(static_cast<std::int32_t>(a) >> (b >= 32 ? 31 : b))";
            else body = std::format("b >= {} ? 0 : a >> b", bits);
            const auto part = [&](unsigned which) {
                return std::format("rx::Map<{0}>({1}, {2}, []({0} a, {0} b) {{ return static_cast<{0}>({3}); }})", Unsigned(bits), half(1, which), half(2, which), body);
            };
            WriteVector(d, part(0), wide ? part(1) : std::string{});
            return true;
        }
        case ZYDIS_MNEMONIC_VMASKMOVPS: case ZYDIS_MNEMONIC_VMASKMOVPD:
        case ZYDIS_MNEMONIC_VPMASKMOVD: case ZYDIS_MNEMONIC_VPMASKMOVQ: {
            const bool quad = mnemonic == ZYDIS_MNEMONIC_VMASKMOVPD || mnemonic == ZYDIS_MNEMONIC_VPMASKMOVQ;
            const std::string type = quad ? "std::uint64_t" : "std::uint32_t";
            const auto part = [&](unsigned which) { return std::format("rx::MaskedLoad<{}>(ea + {}, {})", type, 16 * which, half(1, which)); };
            WriteVector(d, part(0), wide ? part(1) : std::string{});
            return true;
        }
        case ZYDIS_MNEMONIC_VCVTPH2PS:
            WriteVector(d, std::format("rx::HalvesToFloats({}, 0)", half(1, 0)), wide ? std::format("rx::HalvesToFloats({}, 4)", half(1, 0)) : std::string{});
            return true;
        case ZYDIS_MNEMONIC_VCVTPS2PH: {
            const auto& source = decoded.Op(registers.at(1));
            const std::string high = source.size == 256 ? std::format("rx::FloatsToHalves({}, {})", Half(source, 1), imm) : "0";
            WriteVector(d, std::format("rx::V128{{rx::FloatsToHalves({}, {}), {}}}", Half(source, 0), imm, high), {});
            return true;
        }
        case ZYDIS_MNEMONIC_VZEROUPPER:
        case ZYDIS_MNEMONIC_VZEROALL:
            return false;
        default:
            break;
        }
        if (EmitFusedMultiply(decoded)) return true;
        const ZydisMnemonic legacy = LegacyMnemonic(mnemonic);
        if (legacy == ZYDIS_MNEMONIC_INVALID || registers.size() < 2 || registers.size() > 4) return false;
        if (IsFlagCompare(legacy)) {
            EmitFlagCompare(decoded, legacy);
            return true;
        }
        const unsigned first = registers[1];
        const unsigned second = registers.size() >= 3 ? registers[2] : registers[1];
        const auto& source = decoded.Op(second);
        const bool hasImmediate = decoded.Op(decoded.Visible() - 1).type == ZYDIS_OPERAND_TYPE_IMMEDIATE;
        const std::string count = hasImmediate ? std::to_string(imm) : std::format("({}).lo", Half(source, 0));
        const auto inputs = [&](unsigned part) {
            LaneInputs in;
            in.a = Half(decoded.Op(first), part);
            in.b = Half(source, part);
            in.source = &source;
            in.imm = imm;
            in.half = part;
            in.count = count;
            if (registers.size() == 4) in.mask = Half(decoded.Op(registers[3]), part);
            return in;
        };
        unsigned widening = 0;
        switch (legacy) {
        case ZYDIS_MNEMONIC_PMOVZXBW: case ZYDIS_MNEMONIC_PMOVSXBW: case ZYDIS_MNEMONIC_PMOVZXWD: case ZYDIS_MNEMONIC_PMOVSXWD:
        case ZYDIS_MNEMONIC_PMOVZXDQ: case ZYDIS_MNEMONIC_PMOVSXDQ: case ZYDIS_MNEMONIC_CVTPS2PD: case ZYDIS_MNEMONIC_CVTDQ2PD:
            widening = 8;
            break;
        case ZYDIS_MNEMONIC_PMOVZXBD: case ZYDIS_MNEMONIC_PMOVSXBD: case ZYDIS_MNEMONIC_PMOVZXWQ: case ZYDIS_MNEMONIC_PMOVSXWQ:
            widening = 4;
            break;
        case ZYDIS_MNEMONIC_PMOVZXBQ: case ZYDIS_MNEMONIC_PMOVSXBQ:
            widening = 2;
            break;
        default:
            break;
        }
        const bool narrowing = (legacy == ZYDIS_MNEMONIC_CVTPD2PS || legacy == ZYDIS_MNEMONIC_CVTPD2DQ || legacy == ZYDIS_MNEMONIC_CVTTPD2DQ) && source.size == 256;
        const std::string low = LaneExpression(legacy, inputs(0));
        if (low.empty()) return false;
        if (narrowing) {
            WriteVector(d, std::format("rx::V128{{({}).lo, ({}).lo}}", low, LaneExpression(legacy, inputs(1))), {});
            return true;
        }
        if (!wide) {
            WriteVector(d, low, {});
            return true;
        }
        LaneInputs upper = inputs(1);
        if (widening != 0) {
            upper = inputs(0);
            upper.b = std::format("rx::ByteShiftRight({}, {})", Half(source, 0), widening);
        }
        WriteVector(d, low, LaneExpression(legacy, upper));
        return true;
    }

    bool EmitAvxToScalar(const Decoded& decoded) {
        const auto mnemonic = decoded.instruction.mnemonic;
        const auto& op0 = decoded.Op(0);
        switch (mnemonic) {
        case ZYDIS_MNEMONIC_VEXTRACTF128:
        case ZYDIS_MNEMONIC_VEXTRACTI128:
            Line(std::format("rx::StoreVector(ea, {});", Half(decoded.Op(1), (ImmediateOf(decoded.Op(2)) & 1) != 0 ? 1 : 0)));
            return true;
        case ZYDIS_MNEMONIC_VMASKMOVPS: case ZYDIS_MNEMONIC_VMASKMOVPD:
        case ZYDIS_MNEMONIC_VPMASKMOVD: case ZYDIS_MNEMONIC_VPMASKMOVQ: {
            const bool quad = mnemonic == ZYDIS_MNEMONIC_VMASKMOVPD || mnemonic == ZYDIS_MNEMONIC_VPMASKMOVQ;
            const std::string type = quad ? "std::uint64_t" : "std::uint32_t";
            Line(std::format("rx::MaskedStore<{}>(ea, {}, {});", type, Half(decoded.Op(1), 0), Half(decoded.Op(2), 0)));
            if (decoded.Op(2).size == 256) Line(std::format("rx::MaskedStore<{}>(ea + 16, {}, {});", type, Half(decoded.Op(1), 1), Half(decoded.Op(2), 1)));
            return true;
        }
        case ZYDIS_MNEMONIC_VCVTPS2PH: {
            const auto& source = decoded.Op(1);
            const unsigned control = ImmediateOf(decoded.Op(2));
            Line(std::format("rx::Store<std::uint64_t>(ea, rx::FloatsToHalves({}, {}));", Half(source, 0), control));
            if (source.size == 256) Line(std::format("rx::Store<std::uint64_t>(ea + 8, rx::FloatsToHalves({}, {}));", Half(source, 1), control));
            return true;
        }
        default:
            break;
        }
        static_cast<void>(op0);
        const ZydisMnemonic legacy = LegacyMnemonic(mnemonic);
        if (legacy == ZYDIS_MNEMONIC_INVALID) return false;
        return EmitVectorToScalar(decoded, legacy);
    }

    bool EmitBmi(const Decoded& decoded) {
        const auto mnemonic = decoded.instruction.mnemonic;
        const auto& op0 = decoded.Op(0);
        const unsigned w = op0.size;
        const std::string type = Unsigned(w);
        const auto result = [&](std::string_view value, std::string_view flagLines) {
            Line(std::format("{{ const {0} result = static_cast<{0}>({1}); {2} {3} }}", type, value, flagLines, Write(op0, w, "result")));
        };
        const std::string sign = std::format("flags.sf = (result >> {}) != 0; flags.zf = result == 0;", w - 1);
        switch (mnemonic) {
        case ZYDIS_MNEMONIC_ANDN:
            result(std::format("~{} & {}", Read(decoded.Op(1), w), Read(decoded.Op(2), w)), sign + " flags.cf = flags.of = false;");
            return true;
        case ZYDIS_MNEMONIC_BEXTR:
            result(std::format("rx::BitExtract<{}>({}, static_cast<std::uint8_t>({}), static_cast<std::uint8_t>({} >> 8))", type, Read(decoded.Op(1), w),
                Read(decoded.Op(2), w), Read(decoded.Op(2), w)), "flags.zf = result == 0; flags.cf = flags.of = false;");
            return true;
        case ZYDIS_MNEMONIC_BLSI:
            Line(std::format("{{ const {0} source = {1}; const {0} result = static_cast<{0}>(source & (0 - source)); {2} flags.cf = source != 0; flags.of = false; {3} }}",
                type, Read(decoded.Op(1), w), sign, Write(op0, w, "result")));
            return true;
        case ZYDIS_MNEMONIC_BLSMSK:
            Line(std::format("{{ const {0} source = {1}; const {0} result = static_cast<{0}>(source ^ (source - 1)); {2} flags.cf = source == 0; flags.of = false; {3} }}",
                type, Read(decoded.Op(1), w), sign, Write(op0, w, "result")));
            return true;
        case ZYDIS_MNEMONIC_BLSR:
            Line(std::format("{{ const {0} source = {1}; const {0} result = static_cast<{0}>(source & (source - 1)); {2} flags.cf = source == 0; flags.of = false; {3} }}",
                type, Read(decoded.Op(1), w), sign, Write(op0, w, "result")));
            return true;
        case ZYDIS_MNEMONIC_BZHI:
            Line(std::format("{{ const unsigned index = static_cast<std::uint8_t>({1}); const {0} result = rx::ZeroHighBits<{0}>({2}, index); {3} flags.cf = index > {4}; "
                             "flags.of = false; {5} }}",
                type, Read(decoded.Op(2), w), Read(decoded.Op(1), w), sign, w - 1, Write(op0, w, "result")));
            return true;
        case ZYDIS_MNEMONIC_MULX:
            Line(std::format("{{ rx::Flags unused; const auto product = rx::Mul<{0}>(unused, static_cast<{0}>(r2), {1}); {2} {3} }}", type, Read(decoded.Op(2), w),
                Write(decoded.Op(1), w, "product.low"), Write(op0, w, "product.high")));
            return true;
        case ZYDIS_MNEMONIC_PDEP:
            Line(Write(op0, w, std::format("rx::Deposit<{}>({}, {})", type, Read(decoded.Op(1), w), Read(decoded.Op(2), w))));
            return true;
        case ZYDIS_MNEMONIC_PEXT:
            Line(Write(op0, w, std::format("rx::Extract<{}>({}, {})", type, Read(decoded.Op(1), w), Read(decoded.Op(2), w))));
            return true;
        case ZYDIS_MNEMONIC_RORX:
            Line(Write(op0, w, std::format("rx::RotateRight<{}>({}, {})", type, Read(decoded.Op(1), w), ImmediateOf(decoded.Op(2)))));
            return true;
        case ZYDIS_MNEMONIC_SHLX:
            Line(Write(op0, w, std::format("static_cast<{0}>({1} << ({2} & {3}))", type, Read(decoded.Op(1), w), Read(decoded.Op(2), w), w - 1)));
            return true;
        case ZYDIS_MNEMONIC_SHRX:
            Line(Write(op0, w, std::format("static_cast<{0}>({1} >> ({2} & {3}))", type, Read(decoded.Op(1), w), Read(decoded.Op(2), w), w - 1)));
            return true;
        case ZYDIS_MNEMONIC_SARX:
            Line(Write(op0, w, std::format("static_cast<{0}>(static_cast<{1}>({2}) >> ({3} & {4}))", type, Signed(w), Read(decoded.Op(1), w), Read(decoded.Op(2), w), w - 1)));
            return true;
        default:
            return false;
        }
    }

    bool EmitAvx(const Decoded& decoded) {
        const auto mnemonic = decoded.instruction.mnemonic;
        if (mnemonic == ZYDIS_MNEMONIC_VZEROUPPER || mnemonic == ZYDIS_MNEMONIC_VZEROALL) {
            std::string text;
            for (int index = 0; index < 16; ++index) {
                text += std::format("h{} = rx::V128{{0, 0}}; ", index);
                if (mnemonic == ZYDIS_MNEMONIC_VZEROALL) text += std::format("v{} = rx::V128{{0, 0}}; ", index);
            }
            Line(text);
            return true;
        }
        if (mnemonic == ZYDIS_MNEMONIC_VSTMXCSR) {
            Line("rx::Store<std::uint32_t>(ea, ctx->mxcsr);");
            return true;
        }
        if (mnemonic == ZYDIS_MNEMONIC_VLDMXCSR) {
            Line("ctx->mxcsr = rx::Load<std::uint32_t>(ea);");
            return true;
        }
        const auto& op0 = decoded.Op(0);
        if (IsGpr(op0) && (mnemonic == ZYDIS_MNEMONIC_ADCX || mnemonic == ZYDIS_MNEMONIC_ADOX)) {
            EmitBody(decoded);
            return true;
        }
        if (IsGpr(op0) && EmitBmi(decoded)) return true;
        if (IsVector(op0)) return EmitAvxVector(decoded);
        return EmitAvxToScalar(decoded);
    }

    const ElfImage& image_;
    const std::vector<std::uint64_t>& starts_;
    const ImageSymbol& function_;
    TranslationReport& report_;
    const JumpImports& jumps_;
    std::size_t instructionCount_ = 0;
    std::vector<std::uint64_t> labels_;
    std::uint32_t usedGpr_ = 0;
    std::uint32_t writtenGpr_ = 0;
    std::uint32_t usedVector_ = 0;
    std::uint32_t writtenVector_ = 0;
    std::uint32_t usedUpper_ = 0;
    std::uint32_t writtenUpper_ = 0;
    bool indirectJump_ = false;
    std::uint64_t undecodable_ = 0;
    std::ostream& out_;
    TranslationTarget target_;
    const TranslationProgress* progress_ = nullptr;
};

}

namespace {

struct LookupNames {
    std::string table = "rx_functions";
    std::string linkage = "extern \"C\" ";
    std::string lookup = "rx_lookup";
    std::string registered = "rx_module_registered";
};

void WriteLookupSource(std::ostream& source, const std::vector<ImageSymbol>& functions, const std::string& qualifier, const LookupNames& names = {}) {
    const std::string count = "sizeof(" + names.table + ") / sizeof(" + names.table + "[0])";
    source << "static const rx::FunctionEntry " << names.table << "[] = {\n";
    for (const auto& function : functions) source << "    {" << Literal(function.address) << ", " << qualifier << FunctionName(function.address) << "},\n";
    source << "};\n\n";
    source << names.linkage << "rx::GuestFunction " << names.lookup << "(std::uint64_t address) {\n";
    source << "    const std::uint64_t offset = address - rx_module_base;\n";
    source << "    std::size_t low = 0;\n";
    source << "    std::size_t high = " << count << ";\n";
    source << "    while (low < high) {\n";
    source << "        const std::size_t middle = (low + high) / 2;\n";
    source << "        if (" << names.table << "[middle].address < offset) low = middle + 1;\n";
    source << "        else high = middle;\n";
    source << "    }\n";
    source << "    if (low < " << count << " && " << names.table << "[low].address == offset) return " << names.table << "[low].function;\n";
    source << "    return nullptr;\n";
    source << "}\n\n";
    source << "static const bool " << names.registered << " = (rx::RegisterGuestModule(&" << names.lookup << ", &rx_module_base), true);\n";
}

const LookupNames EntryLookup{"rx_entries", "static ", "rx_entry_lookup", "rx_entries_registered"};

std::string PartName(std::size_t index) {
    char name[32];
    std::snprintf(name, sizeof(name), "Part%04zu.cpp", index);
    return name;
}

std::string EntryFileName(std::size_t index) {
    return std::format("Entries{:04}.cpp", index);
}

bool IsNumberedSource(const std::string& name, std::string_view prefix) {
    return name.starts_with(prefix) && name.ends_with(".cpp") && name.size() > prefix.size() + 4 &&
        std::all_of(name.begin() + static_cast<std::ptrdiff_t>(prefix.size()), name.end() - 4,
                    [](char character) { return character >= '0' && character <= '9'; });
}

const ImageSymbol* FunctionCovering(const std::vector<ImageSymbol>& functions, std::uint64_t address) {
    auto next = std::upper_bound(functions.begin(), functions.end(), address,
                                 [](std::uint64_t value, const ImageSymbol& symbol) { return value < symbol.address; });
    if (next == functions.begin()) return nullptr;
    --next;
    return address - next->address < std::max<std::uint64_t>(next->size, 1) ? &*next : nullptr;
}

class EntryScanner {
public:
    explicit EntryScanner(const ElfImage& image) : image_(image) {
        ZydisDecoderInit(&decoder_, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64);
    }

    bool LooksLikeCode(std::uint64_t address) const {
        const auto bytes = image_.Bytes(address, ZYDIS_MAX_INSTRUCTION_LENGTH);
        if (bytes.size() >= 2 && bytes[0] == 0 && bytes[1] == 0) return false;
        ZydisDecodedInstruction instruction;
        ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT];
        return ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder_, bytes.data(), bytes.size(), &instruction, operands)) &&
            instruction.mnemonic != ZYDIS_MNEMONIC_INT3;
    }

    bool IsImportStub(std::uint64_t address) const {
        const auto bytes = image_.Bytes(address, 2 * ZYDIS_MAX_INSTRUCTION_LENGTH);
        ZydisDecodedInstruction instruction;
        ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT];
        std::size_t offset = 0;
        for (int step = 0; step < 2; ++step) {
            if (ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder_, bytes.data() + offset, bytes.size() - offset, &instruction, operands))) return false;
            if (instruction.mnemonic != ZYDIS_MNEMONIC_ENDBR64) break;
            offset += instruction.length;
        }
        return instruction.mnemonic == ZYDIS_MNEMONIC_JMP && operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY &&
            operands[0].mem.base == ZYDIS_REGISTER_RIP && operands[0].mem.index == ZYDIS_REGISTER_NONE;
    }

    std::uint64_t Extent(std::uint64_t address, std::uint64_t limit) const {
        const auto bytes = image_.Bytes(address, limit - address);
        ZydisDecodedInstruction instruction;
        ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT];
        std::uint64_t furthest = address;
        for (std::uint64_t offset = 0; offset < bytes.size();) {
            if (ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder_, bytes.data() + offset, bytes.size() - offset, &instruction, operands)))
                return std::max<std::uint64_t>(offset, 1);
            const std::uint64_t current = address + offset;
            offset += instruction.length;
            const bool jump = instruction.meta.category == ZYDIS_CATEGORY_UNCOND_BR;
            if ((jump || instruction.meta.category == ZYDIS_CATEGORY_COND_BR) && operands[0].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
                std::uint64_t target = 0;
                if (ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&instruction, &operands[0], current, &target)) && target < limit)
                    furthest = std::max(furthest, target);
            } else if (jump && !(operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY && operands[0].mem.base == ZYDIS_REGISTER_RIP)) {
                return bytes.size();
            }
            const bool ends = jump || instruction.mnemonic == ZYDIS_MNEMONIC_RET || instruction.mnemonic == ZYDIS_MNEMONIC_UD2 ||
                instruction.mnemonic == ZYDIS_MNEMONIC_HLT || instruction.mnemonic == ZYDIS_MNEMONIC_INT3;
            if (ends && address + offset > furthest) return offset;
        }
        return bytes.size();
    }

    template <typename Transfer, typename Pointer>
    void Scan(const ImageSymbol& function, Transfer&& transfer, Pointer&& pointer) const {
        const auto bytes = image_.Bytes(function.address, function.size);
        ZydisDecodedInstruction instruction;
        ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT];
        for (std::uint64_t offset = 0; offset < bytes.size();) {
            if (ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder_, bytes.data() + offset, bytes.size() - offset, &instruction, operands))) return;
            const std::uint64_t address = function.address + offset;
            offset += instruction.length;
            std::uint64_t target = 0;
            const bool call = instruction.meta.category == ZYDIS_CATEGORY_CALL;
            if ((call || instruction.meta.category == ZYDIS_CATEGORY_UNCOND_BR || instruction.meta.category == ZYDIS_CATEGORY_COND_BR) &&
                operands[0].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
                if (ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&instruction, &operands[0], address, &target)) &&
                    (call || target < function.address || target - function.address >= function.size))
                    transfer(target);
            } else if (instruction.mnemonic == ZYDIS_MNEMONIC_LEA && operands[1].mem.base == ZYDIS_REGISTER_RIP) {
                if (ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&instruction, &operands[1], address, &target))) pointer(target);
            }
        }
    }

private:
    const ElfImage& image_;
    ZydisDecoder decoder_;
};

std::vector<std::uint64_t> FunctionStarts(const std::vector<ImageSymbol>& functions) {
    std::vector<std::uint64_t> starts;
    starts.reserve(functions.size());
    for (const auto& function : functions) starts.push_back(function.address);
    std::sort(starts.begin(), starts.end());
    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
    return starts;
}

}

constexpr std::uint64_t OversizedFunctionBytes = 1ull << 20;
constexpr std::uint64_t MaximumPieceBytes = 1ull << 16;
constexpr std::size_t DiscoveryRounds = 16;
constexpr std::size_t SeedPassLimit = 4;

namespace {

constexpr std::size_t StatisticsTableBytes = 1u << 15;
char statisticsTables[2][StatisticsTableBytes];
volatile std::sig_atomic_t statisticsLengths[2] = {0, 0};
volatile std::sig_atomic_t statisticsCurrent = 0;

enum class FunctionSource { Table, Call, Pointer, Prologue, Entry, Piece, Tail, Gap };

const char* SourceName(FunctionSource source) {
    switch (source) {
    case FunctionSource::Table: return "unwind-table";
    case FunctionSource::Call: return "call-target";
    case FunctionSource::Pointer: return "data-pointer";
    case FunctionSource::Prologue: return "prologue";
    case FunctionSource::Entry: return "code-address";
    case FunctionSource::Tail: return "tail";
    case FunctionSource::Gap: return "gap";
    default: return "piece";
    }
}

bool SeedPointers() {
    return std::getenv("RX_SEED_POINTERS") != nullptr;
}

bool SeedPrologues() {
    return std::getenv("RX_SEED_PROLOGUES") != nullptr;
}

bool SeedEntries() {
    return std::getenv("RX_SEED_ENTRIES") != nullptr;
}

bool HasRelativeRelocations(const ElfImage& image) {
    const auto [table, bytes] = image.Relocations();
    const auto entries = image.Bytes(table, bytes);
    for (std::size_t offset = 0; offset + 24 <= entries.size(); offset += 24) {
        std::uint64_t info = 0;
        std::memcpy(&info, entries.data() + offset + 8, 8);
        if (info == 8) return true;
    }
    return false;
}

bool HasPrologue(const ElfImage& image, const std::vector<std::vector<std::uint8_t>>& patterns, std::uint64_t address) {
    for (const auto& pattern : patterns) {
        const auto bytes = image.Bytes(address, pattern.size());
        if (bytes.size() == pattern.size() && std::equal(pattern.begin(), pattern.end(), bytes.begin())) return true;
    }
    return false;
}

bool IsPadding(std::uint8_t byte) {
    return byte == 0xCC || byte == 0x90 || byte == 0x00;
}

std::vector<std::vector<std::uint8_t>> ProloguePatterns() {
    std::vector<std::vector<std::uint8_t>> patterns{{0x55, 0x48, 0x89, 0xE5}, {0x48, 0x89, 0x5C, 0x24}, {0x40, 0x53}, {0x40, 0x55}, {0x40, 0x56},
                                                     {0x40, 0x57}, {0xF3, 0x0F, 0x1E, 0xFA}, {0x48, 0x83, 0xEC}, {0x41, 0x57}};
    const char* custom = std::getenv("RX_PROLOGUES");
    if (custom == nullptr) return patterns;
    patterns.clear();
    std::vector<std::uint8_t> current;
    unsigned nibbles = 0;
    for (const char* cursor = custom;; ++cursor) {
        const char character = *cursor;
        const int digit = character >= '0' && character <= '9' ? character - '0' : character >= 'a' && character <= 'f' ? character - 'a' + 10
                          : character >= 'A' && character <= 'F' ? character - 'A' + 10                                                               : -1;
        if (digit < 0) {
            if (nibbles != 0) {
                patterns.push_back(current);
                current.clear();
                nibbles = 0;
            }
            if (character == '\0') break;
            continue;
        }
        if (nibbles % 2 == 0) current.push_back(static_cast<std::uint8_t>(digit));
        else current.back() = static_cast<std::uint8_t>((current.back() << 4) | digit);
        ++nibbles;
    }
    return patterns;
}

bool StatisticsEnabled() {
    static const bool enabled = std::getenv("RX_STATS") != nullptr;
    return enabled;
}

std::uint64_t StatisticsClock() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

void StatisticsWrite(const char* data, std::size_t size) {
#if defined(_WIN32)
    static_cast<void>(_write(2, data, static_cast<unsigned>(size)));
#else
    static_cast<void>(::write(2, data, size));
#endif
}

extern "C" void StatisticsSignal(int) {
    const int index = statisticsCurrent;
    const auto length = statisticsLengths[index];
    if (length > 0) StatisticsWrite(statisticsTables[index], static_cast<std::size_t>(length));
    std::_Exit(130);
}

void StatisticsArm() {
    static const bool armed = [] {
        if (StatisticsEnabled()) {
            std::signal(SIGINT, StatisticsSignal);
            std::signal(SIGTERM, StatisticsSignal);
        }
        return true;
    }();
    static_cast<void>(armed);
}

void StatisticsLine(const std::string& line) {
    if (!StatisticsEnabled()) return;
    std::fputs(line.c_str(), stderr);
    std::fflush(stderr);
}

void StatisticsTable(const std::string& text) {
    if (!StatisticsEnabled()) return;
    const int next = 1 - statisticsCurrent;
    const std::size_t length = std::min(text.size(), StatisticsTableBytes);
    std::memcpy(statisticsTables[next], text.data(), length);
    statisticsLengths[next] = static_cast<std::sig_atomic_t>(length);
    statisticsCurrent = next;
}

std::map<std::uint64_t, FunctionSource>& StatisticsSources() {
    static std::map<std::uint64_t, FunctionSource> sources;
    return sources;
}

struct FunctionShape {
    std::uint64_t bytes = 0;
    std::uint64_t largest = 0;
    std::uint64_t largestAddress = 0;
    std::size_t overOneMebibyte = 0;
    std::size_t overMaximumPiece = 0;
};

std::size_t DecodedCount(const std::vector<std::uint8_t>& lengths) {
    return static_cast<std::size_t>(std::count_if(lengths.begin(), lengths.end(), [](std::uint8_t length) { return length != 0; }));
}

FunctionShape Shape(const std::vector<ImageSymbol>& functions) {
    FunctionShape shape;
    for (const auto& function : functions) {
        shape.bytes += function.size;
        if (function.size > shape.largest) {
            shape.largest = function.size;
            shape.largestAddress = function.address;
        }
        if (function.size > OversizedFunctionBytes) ++shape.overOneMebibyte;
        if (function.size > MaximumPieceBytes) ++shape.overMaximumPiece;
    }
    return shape;
}

std::string StatisticsTop(const std::vector<ImageSymbol>& functions, std::size_t limit) {
    std::vector<const ImageSymbol*> ordered;
    ordered.reserve(functions.size());
    for (const auto& function : functions) ordered.push_back(&function);
    std::sort(ordered.begin(), ordered.end(), [](const ImageSymbol* left, const ImageSymbol* right) {
        if (left->size != right->size) return left->size > right->size;
        return left->address < right->address;
    });
    const auto& sources = StatisticsSources();
    std::string text;
    for (std::size_t index = 0; index < ordered.size() && index < limit; ++index) {
        const auto source = sources.find(ordered[index]->address);
        text += std::format("  {:>3} 0x{:x} bytes={} source={} name={}\n", index + 1, ordered[index]->address, ordered[index]->size,
                            source == sources.end() ? "piece" : SourceName(source->second), ordered[index]->name);
    }
    return text;
}

std::string StatisticsSnapshot(const std::vector<ImageSymbol>& functions, const char* stage, std::size_t round, std::uint64_t elapsed) {
    const auto shape = Shape(functions);
    std::string text = std::format("--- rx-stats {} round={} functions={} bytes={} largest=0x{:x}@0x{:x} over1MiB={} over64KiB={} elapsed_ms={} ---\n", stage, round,
                                  functions.size(), shape.bytes, shape.largest, shape.largestAddress, shape.overOneMebibyte, shape.overMaximumPiece, elapsed);
    text += "  rank address bytes source name\n";
    text += StatisticsTop(functions, 20);
    return text;
}

}

bool DirectTarget(const ZydisDecodedInstruction& instruction, const ZydisDecodedOperand& operand, std::uint64_t address, std::uint64_t& target) {
    const auto category = instruction.meta.category;
    if (operand.type != ZYDIS_OPERAND_TYPE_IMMEDIATE) return false;
    if (category != ZYDIS_CATEGORY_CALL && category != ZYDIS_CATEGORY_UNCOND_BR && category != ZYDIS_CATEGORY_COND_BR) return false;
    return ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&instruction, &operand, address, &target));
}

bool IsStub(ZydisDecoder& decoder, std::span<const std::uint8_t> head) {
    ZydisDecodedInstruction instruction;
    ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT];
    if (head.empty() || ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, head.data(), static_cast<ZyanUSize>(head.size()), &instruction, operands))) return false;
    return instruction.mnemonic == ZYDIS_MNEMONIC_JMP && operands[0].type == ZYDIS_OPERAND_TYPE_MEMORY && operands[0].mem.base == ZYDIS_REGISTER_RIP;
}

bool IsImportThunk(const ElfImage& image, ZydisDecoder& decoder, std::uint64_t address) {
    const auto head = image.Bytes(address, 32);
    if (IsStub(decoder, head)) return true;
    return head.size() > 4 && head[0] == 0xF3 && head[1] == 0x0F && head[2] == 0x1E && head[3] == 0xFA && IsStub(decoder, head.subspan(4));
}

bool IsBoundary(const ZydisDecodedInstruction& instruction) {
    if (instruction.meta.category == ZYDIS_CATEGORY_RET) return true;
    return instruction.mnemonic == ZYDIS_MNEMONIC_UD2 || instruction.mnemonic == ZYDIS_MNEMONIC_HLT || instruction.mnemonic == ZYDIS_MNEMONIC_INT3;
}

struct EntryCheck {
    bool valid = false;
    const char* reason = "trivial";
    std::size_t instructions = 0;
    std::vector<std::uint64_t> adjacent;
};

bool InstructionBoundary(const ElfImage& image, ZydisDecoder& decoder, std::uint64_t begin, std::uint64_t target) {
    const auto bytes = image.Bytes(begin, target - begin + ZYDIS_MAX_INSTRUCTION_LENGTH);
    ZydisDecodedInstruction instruction;
    ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT];
    std::uint64_t address = begin;
    while (address < target) {
        if (bytes.empty() || ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, bytes.data() + (address - begin), static_cast<ZyanUSize>(bytes.size() - (address - begin)), &instruction, operands))) return false;
        address += instruction.length;
    }
    return address == target;
}

EntryCheck ValidateEntry(const ElfImage& image, ZydisDecoder& decoder, std::uint64_t entry, std::uint64_t end, const std::set<std::uint64_t>& starts, std::uint64_t adjacent, bool trap,
                         bool tight) {
    EntryCheck check;
    std::vector<std::array<std::uint64_t, 3>> work{{entry, 0, entry}};
    std::set<std::uint64_t> visited;
    std::uint64_t farthest = entry;
    bool meaningful = false;
    while (!work.empty()) {
        const auto [address, afterCall, lastEnd] = work.back();
        work.pop_back();
        if (address >= end) {
            if (tight) {
                check.reason = "boundary";
                return check;
            }
            const auto padding = image.Bytes(lastEnd, end - lastEnd);
            if (address == end && padding.size() == end - lastEnd && std::all_of(padding.begin(), padding.end(), IsPadding)) continue;
            check.reason = "boundary";
            return check;
        }
        if (address < entry) {
            check.reason = "backward";
            return check;
        }
        if (!visited.insert(address).second) continue;
        const auto bytes = image.Bytes(address, end - address);
        ZydisDecodedInstruction instruction;
        ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT]{};
        if (bytes.empty() || ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, bytes.data(), static_cast<ZyanUSize>(bytes.size()), &instruction, operands))) {
            if (afterCall) continue;
            check.reason = "undecodable";
            return check;
        }
        if (visited.size() == 1 && instruction.mnemonic == ZYDIS_MNEMONIC_INT3) {
            check.reason = "padding";
            return check;
        }
        ++check.instructions;
        const std::uint64_t next = address + instruction.length;
        farthest = std::max(farthest, next);
        if (farthest - entry > MaximumPieceBytes) {
            check.reason = "limit";
            break;
        }
        std::uint64_t target = 0;
        const bool direct = DirectTarget(instruction, operands[0], address, target);
        const auto category = instruction.meta.category;
        if (category == ZYDIS_CATEGORY_COND_BR) {
            if (direct) {
                if (target < entry) {
                    check.reason = "backward";
                    return check;
                }
                if (target < end) work.push_back({target, 0, target});
                else if (target < adjacent && InstructionBoundary(image, decoder, end, target)) {
                    meaningful = true;
                    check.adjacent.push_back(target);
                }
            }
            work.push_back({next, 0, next});
        } else if (category == ZYDIS_CATEGORY_UNCOND_BR) {
            meaningful = true;
            if (direct) {
                if (target < entry) {
                    check.reason = "backward";
                    return check;
                }
                if (target < end) work.push_back({target, 0, target});
                else if (target < adjacent && InstructionBoundary(image, decoder, end, target)) check.adjacent.push_back(target);
            }
        } else if (category == ZYDIS_CATEGORY_CALL) {
            const bool known = direct && (starts.contains(target) || IsStub(decoder, image.Bytes(target, ZYDIS_MAX_INSTRUCTION_LENGTH)));
            if (known) meaningful = true;
            work.push_back({next, known ? 1 : 0, next});
        } else if (IsBoundary(instruction)) {
            if (category == ZYDIS_CATEGORY_RET || (trap && instruction.mnemonic == ZYDIS_MNEMONIC_UD2)) meaningful = true;
        } else {
            work.push_back({next, 0, next});
        }
    }
    check.valid = meaningful;
    return check;
}

std::vector<ImageSegment> SeedSegments(const ElfImage& image, const std::vector<ImageSymbol>& functions) {
    std::vector<ImageSegment> segments;
    for (const auto& segment : image.Segments()) {
        if (!segment.executable) continue;
        const auto known = std::lower_bound(functions.begin(), functions.end(), segment.address, [](const ImageSymbol& symbol, std::uint64_t address) { return symbol.address < address; });
        const bool populated = known != functions.end() && known->address < segment.address + segment.size;
        if (populated) segments.push_back(segment);
    }
    return segments;
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> SeedGaps(const ElfImage& image, const std::vector<ImageSegment>& segments, const std::vector<ImageSymbol>& functions) {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> gaps;
    for (const auto& segment : segments) {
        const std::uint64_t end = segment.address + std::min<std::uint64_t>(segment.size, static_cast<std::uint64_t>(image.Bytes(segment.address, segment.size).size()));
        auto next = std::lower_bound(functions.begin(), functions.end(), segment.address, [](const ImageSymbol& symbol, std::uint64_t address) { return symbol.address < address; });
        std::uint64_t cursor = segment.address;
        for (; next != functions.end() && next->address < end; ++next) {
            if (next->address > cursor) gaps.emplace_back(cursor, next->address);
            cursor = std::max(cursor, next->address + next->size);
        }
        if (cursor < end) gaps.emplace_back(cursor, end);
    }
    return gaps;
}

struct EntryCuts {
    std::size_t owners = 0;
    std::size_t clusters = 0;
    std::size_t functions = 0;
    std::size_t absorbed = 0;
};

const ImageSymbol* Covering(const std::vector<ImageSymbol>& functions, std::uint64_t address) {
    const auto next = std::upper_bound(functions.begin(), functions.end(), address, [](std::uint64_t value, const ImageSymbol& symbol) { return value < symbol.address; });
    if (next == functions.begin()) return nullptr;
    const auto& owner = *std::prev(next);
    if (address < owner.address || address - owner.address >= std::max<std::uint64_t>(owner.size, 1)) return nullptr;
    return &owner;
}

std::uint64_t ReachableEnd(const ElfImage& image, ZydisDecoder& decoder, const ImageSymbol& function, bool followCalls);
EntryCuts CutSwallowedEntries(const ElfImage& image, std::vector<ImageSymbol>& functions, ZydisDecoder& decoder, std::map<std::uint64_t, FunctionSource>& sources,
                              std::vector<ImageSymbol>& pending, const std::set<std::uint64_t>& calledInside, const std::set<std::uint64_t>& called);

std::size_t SeedFunctions(const ElfImage& image, std::vector<ImageSymbol>& functions, ZydisDecoder& decoder, std::map<std::uint64_t, FunctionSource>& sources,
                           std::vector<ImageSymbol>& pending, bool stats, std::uint64_t started, const std::set<std::uint64_t>& calledInside,
                           const std::set<std::uint64_t>& called) {
    std::set<std::uint64_t> starts;
    for (const auto& function : functions) starts.insert(function.address);
    std::map<std::string, std::size_t> counts;
    std::map<std::string, std::size_t> patterns;
    if (SeedEntries()) {
        const auto cuts = CutSwallowedEntries(image, functions, decoder, sources, pending, calledInside, called);
        counts["entry_cuts"] = cuts.owners;
        counts["entry_clusters"] = cuts.clusters;
        counts["entry_functions"] = cuts.functions;
        for (const auto& function : functions) starts.insert(function.address);
    }
    const auto segments = SeedSegments(image, functions);
    const auto gaps = SeedGaps(image, segments, functions);
    const auto seedEnd = [&](std::uint64_t address) {
        for (const auto& segment : segments) {
            if (address >= segment.address && address - segment.address < segment.size) {
                return segment.address + std::min<std::uint64_t>(segment.size, static_cast<std::uint64_t>(image.Bytes(segment.address, segment.size).size()));
            }
        }
        return std::uint64_t{0};
    };
    std::map<std::uint64_t, FunctionSource> candidates;
    std::set<std::uint64_t> relocated;
    std::set<std::uint64_t> coveredInside;
    const auto covered = [&](std::uint64_t address) { return Covering(functions, address) != nullptr; };
    const auto consider = [&](std::uint64_t value, const char* kind, bool trusted) {
        if (value == 0 || seedEnd(value) == 0 || image.Bytes(value, 1).empty()) return;
        ++counts[std::string(kind) + "_values"];
        if (trusted) relocated.insert(value);
        if (covered(value)) {
            ++counts[std::string(kind) + "_covered"];
            if (SeedEntries() && image.IsExecutable(value) && value != Covering(functions, value)->address) coveredInside.insert(value);
            return;
        }
        if (!starts.contains(value)) candidates.emplace(value, std::string_view(kind) == "address" ? FunctionSource::Entry : FunctionSource::Pointer);
    };
    if (SeedPointers() && !HasRelativeRelocations(image)) {
        for (const auto& segment : image.Segments()) {
            if (segment.executable) continue;
            const auto bytes = image.Bytes(segment.address, segment.size);
            for (std::size_t offset = 0; offset + 8 <= bytes.size(); offset += 8) {
                std::uint64_t value = 0;
                std::memcpy(&value, bytes.data() + offset, 8);
                consider(value, "pointer", false);
            }
        }
    }
    if (SeedPointers() || SeedEntries()) {
        const auto [table, bytes] = image.Relocations();
        const auto entries = image.Bytes(table, bytes);
        for (std::size_t offset = 0; offset + 24 <= entries.size(); offset += 24) {
            std::uint64_t info = 0;
            std::int64_t addend = 0;
            std::memcpy(&info, entries.data() + offset + 8, 8);
            std::memcpy(&addend, entries.data() + offset + 16, 8);
            if (info != 8) continue;
            ++counts["relocation_relative"];
            if (SeedPointers()) consider(static_cast<std::uint64_t>(addend), "pointer", true);
            else relocated.insert(static_cast<std::uint64_t>(addend));
        }
    }
    for (const auto& [address, source] : candidates) {
        if (source == FunctionSource::Pointer) ++counts["pointer_uncovered"];
    }
    if (SeedEntries()) {
        ZydisDecodedInstruction instruction;
        ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT];
        for (const auto& function : functions) {
            const auto bytes = image.Bytes(function.address, function.size);
            for (std::uint64_t offset = 0; offset < bytes.size();) {
                if (ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, bytes.data() + offset, static_cast<ZyanUSize>(bytes.size() - offset), &instruction, operands))) break;
                const std::uint64_t address = function.address + offset;
                offset += instruction.length;
                if (instruction.operand_count < 2) continue;
                std::uint64_t value = 0;
                if (instruction.mnemonic == ZYDIS_MNEMONIC_LEA && operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY && operands[1].mem.base == ZYDIS_REGISTER_RIP &&
                    operands[1].mem.index == ZYDIS_REGISTER_NONE) {
                    if (ZYAN_FAILED(ZydisCalcAbsoluteAddress(&instruction, &operands[1], address, &value))) continue;
                } else if (instruction.mnemonic == ZYDIS_MNEMONIC_MOV && operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER && operands[0].size == 64 &&
                           operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
                    value = operands[1].imm.is_signed ? static_cast<std::uint64_t>(operands[1].imm.value.s) : operands[1].imm.value.u;
                } else {
                    continue;
                }
                consider(value, "address", true);
            }
        }
        for (const auto& [address, source] : candidates) {
            if (source == FunctionSource::Entry) ++counts["address_uncovered"];
        }
    }
    if (SeedPrologues()) {
        const auto list = ProloguePatterns();
        for (const auto& [begin, end] : gaps) {
            const auto bytes = image.Bytes(begin, end - begin);
            for (const auto& pattern : list) {
                std::string key;
                for (const auto byte : pattern) key += std::format("{:02x}", byte);
                for (auto found = std::search(bytes.begin(), bytes.end(), pattern.begin(), pattern.end()); found != bytes.end();
                     found = std::search(found + 1, bytes.end(), pattern.begin(), pattern.end())) {
                    const auto offset = static_cast<std::size_t>(found - bytes.begin());
                    const auto before = offset == 0 ? image.Bytes(begin - 1, 1) : image.Bytes(begin + offset - 1, 1);
                    if (before.empty() || (!IsPadding(before[0]) && (begin + offset) % 16 != 0)) continue;
                    ++counts["prologue_hits"];
                    ++counts[IsPadding(before[0]) ? "prologue_padded" : "prologue_aligned_only"];
                    ++patterns[key];
                    if (!candidates.emplace(begin + offset, FunctionSource::Prologue).second) ++counts["overlap"];
                }
            }
        }
        if (SeedEntries()) {
            for (const auto& function : functions) {
                const auto source = sources.find(function.address);
                if (source == sources.end() || source->second != FunctionSource::Pointer || function.size < 2) continue;
                const auto bytes = image.Bytes(function.address, function.size);
                for (const auto& pattern : list) {
                    for (auto found = std::search(bytes.begin() + 1, bytes.end(), pattern.begin(), pattern.end()); found != bytes.end();
                         found = std::search(found + 1, bytes.end(), pattern.begin(), pattern.end())) {
                        const auto offset = static_cast<std::size_t>(found - bytes.begin());
                        const auto before = image.Bytes(function.address + offset - 1, 1);
                        if (before.empty() || (!IsPadding(before[0]) && (function.address + offset) % 16 != 0)) continue;
                        if (coveredInside.insert(function.address + offset).second) ++counts["prologue_inside_parts"];
                    }
                }
            }
        }
    }
    const auto prologues = ProloguePatterns();
    std::vector<std::pair<std::uint64_t, FunctionSource>> valid;
    std::map<std::uint64_t, std::set<std::uint64_t>> cuts;
    for (const auto& [address, source] : candidates) {
        if (starts.contains(address)) continue;
        const auto next = std::upper_bound(functions.begin(), functions.end(), address, [](std::uint64_t value, const ImageSymbol& symbol) { return value < symbol.address; });
        std::uint64_t end = seedEnd(address);
        if (next != functions.end()) end = std::min(end, next->address);
        const std::string kind = source == FunctionSource::Pointer ? "pointer" : source == FunctionSource::Prologue ? "prologue" : "address";
        if (IsStub(decoder, image.Bytes(address, ZYDIS_MAX_INSTRUCTION_LENGTH))) {
            ++counts[kind + "_rejected_stub"];
            continue;
        }
        const bool relaxed = SeedEntries() && (source == FunctionSource::Entry || relocated.contains(address));
        const std::uint64_t adjacent = relaxed && next != functions.end() && next->address == end ? next->address + next->size : 0;
        const bool trap = relaxed && HasPrologue(image, prologues, address);
        const auto check = ValidateEntry(image, decoder, address, end, starts, adjacent, trap, false);
        ++counts[kind + (check.valid ? "_passed" : std::string("_rejected_") + check.reason)];
        if (check.valid) {
            valid.emplace_back(address, source);
            if (!check.adjacent.empty()) cuts[next->address].insert(check.adjacent.begin(), check.adjacent.end());
        }
    }
    std::size_t cutCount = 0;
    for (const auto& [owner, entries] : cuts) {
        const auto byAddress = [](const ImageSymbol& symbol, std::uint64_t value) { return symbol.address < value; };
        const auto function = std::lower_bound(functions.begin(), functions.end(), owner, byAddress);
        if (function == functions.end() || function->address != owner) continue;
        const std::uint64_t limit = function->address + function->size;
        std::vector<ImageSymbol> parts;
        for (const auto entry : entries) {
            if (entry <= owner || entry >= limit) continue;
            char name[32];
            std::snprintf(name, sizeof(name), "sub_%llx", static_cast<unsigned long long>(entry));
            parts.push_back({name, entry, 0});
        }
        if (parts.empty()) continue;
        function->size = parts.front().address - owner;
        for (std::size_t index = 0; index < parts.size(); ++index) {
            parts[index].size = (index + 1 < parts.size() ? parts[index + 1].address : limit) - parts[index].address;
            sources[parts[index].address] = FunctionSource::Piece;
            starts.insert(parts[index].address);
            pending.push_back(parts[index]);
            ++cutCount;
        }
        functions.insert(std::next(std::lower_bound(functions.begin(), functions.end(), owner, byAddress)), parts.begin(), parts.end());
    }
    counts["adjacent_cuts"] = cutCount;
    std::vector<ImageSymbol> added;
    for (std::size_t index = 0; index < valid.size(); ++index) {
        const auto [address, source] = valid[index];
        const auto next = std::upper_bound(functions.begin(), functions.end(), address, [](std::uint64_t value, const ImageSymbol& symbol) { return value < symbol.address; });
        std::uint64_t end = seedEnd(address);
        if (next != functions.end()) end = std::min(end, next->address);
        if (index + 1 < valid.size()) end = std::min(end, valid[index + 1].first);
        char name[32];
        std::snprintf(name, sizeof(name), "sub_%llx", static_cast<unsigned long long>(address));
        const ImageSymbol symbol{name, address, end - address};
        functions.insert(next, symbol);
        sources[address] = source;
        starts.insert(address);
        added.push_back(symbol);
    }
    pending.insert(pending.end(), added.begin(), added.end());
    if (SeedEntries() && !coveredInside.empty()) {
        const auto recut = CutSwallowedEntries(image, functions, decoder, sources, pending, coveredInside, called);
        counts["recut_owners"] = recut.owners;
        counts["recut_functions"] = recut.functions;
        counts["recut_absorbed"] = recut.absorbed;
    }
    if (stats) {
        std::string summary;
        for (const auto& [key, count] : counts) summary += std::format(" {}={}", key, count);
        std::string detail;
        for (const auto& [key, count] : patterns) detail += std::format(" {}={}", key, count);
        StatisticsLine(std::format("rx-stats: seeds segments={} gaps={}{} patterns[{}] added={} elapsed_ms={}\n", segments.size(), gaps.size(), summary, detail, added.size(),
                                    StatisticsClock() - started));
    }
    return added.size();
}

std::vector<ImageSymbol> SplitOversized(const ElfImage& image, const ImageSymbol& function, ZydisDecoder& decoder, const std::set<std::uint64_t>& seeds) {
    const auto started = StatisticsClock();
    const std::uint64_t begin = function.address;
    const std::uint64_t end = function.address + function.size;
    std::vector<std::uint8_t> lengths(static_cast<std::size_t>(function.size), 0);
    std::vector<std::pair<std::uint64_t, std::uint64_t>> branches;
    std::set<std::uint64_t> knownRoots{begin};
    std::vector<std::uint64_t> roots{begin};
    std::size_t seedRoots = 0;
    const auto isStub = [&](std::uint64_t address) { return IsStub(decoder, image.Bytes(address, ZYDIS_MAX_INSTRUCTION_LENGTH)); };
    for (auto seed = seeds.lower_bound(begin); seed != seeds.end() && *seed < end; ++seed) {
        const auto head = image.Bytes(*seed, ZYDIS_MAX_INSTRUCTION_LENGTH);
        ZydisDecodedInstruction instruction;
        ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT]{};
        if (knownRoots.contains(*seed) || head.empty() || head[0] == 0xCC || isStub(*seed)) continue;
        if (ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, head.data(), static_cast<ZyanUSize>(head.size()), &instruction, operands))) continue;
        knownRoots.insert(*seed);
        roots.push_back(*seed);
        ++seedRoots;
    }
    const auto decodedAt = [&](std::uint64_t address) { return lengths[static_cast<std::size_t>(address - begin)] != 0; };
    std::size_t walkRoots = 0;
    while (!roots.empty()) {
        const std::uint64_t root = roots.back();
        roots.pop_back();
        ++walkRoots;
        std::vector<std::pair<std::uint64_t, bool>> work{{root, false}};
        while (!work.empty()) {
            const auto [address, linear] = work.back();
            work.pop_back();
            if (address < begin || address >= end || decodedAt(address)) continue;
            if (linear && knownRoots.contains(address)) continue;
            const auto bytes = image.Bytes(address, end - address);
            ZydisDecodedInstruction instruction;
            ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT]{};
            if (bytes.empty() || ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, bytes.data(), static_cast<ZyanUSize>(bytes.size()), &instruction, operands))) continue;
            lengths[static_cast<std::size_t>(address - begin)] = static_cast<std::uint8_t>(instruction.length);
            std::uint64_t target = 0;
            const auto category = instruction.meta.category;
            const bool direct = DirectTarget(instruction, operands[0], address, target);
            const std::uint64_t next = address + instruction.length;
            if (category == ZYDIS_CATEGORY_COND_BR) {
                if (direct) {
                    branches.emplace_back(address, target);
                    work.emplace_back(target, false);
                }
                work.emplace_back(next, linear);
            } else if (category == ZYDIS_CATEGORY_UNCOND_BR) {
                if (direct) {
                    branches.emplace_back(address, target);
                    work.emplace_back(target, false);
                }
                if (!direct || linear) work.emplace_back(next, true);
            } else if (category == ZYDIS_CATEGORY_CALL) {
                work.emplace_back(next, linear);
                if (direct && target > begin && target < end && !knownRoots.contains(target) && !isStub(target)) {
                    knownRoots.insert(target);
                    roots.push_back(target);
                }
            } else if (IsBoundary(instruction)) {
                if (linear && category == ZYDIS_CATEGORY_RET) work.emplace_back(next, linear);
            } else {
                work.emplace_back(next, linear);
            }
        }
    }
    std::sort(branches.begin(), branches.end());
    std::vector<std::pair<std::uint64_t, std::uint64_t>> runs;
    std::uint64_t runBegin = 0;
    std::uint64_t runEnd = 0;
    for (std::uint64_t offset = 0; offset < function.size;) {
        const auto length = lengths[static_cast<std::size_t>(offset)];
        if (length == 0) {
            ++offset;
            continue;
        }
        const std::uint64_t address = begin + offset;
        if (address != runEnd || knownRoots.contains(address)) {
            if (runEnd > runBegin) runs.emplace_back(runBegin, runEnd);
            runBegin = address;
        }
        runEnd = address + length;
        offset += length;
    }
    if (runEnd > runBegin) runs.emplace_back(runBegin, runEnd);
    std::vector<ImageSymbol> pieces;
    std::size_t forced = 0;
    std::size_t targetCuts = 0;
    const auto emit = [&](std::uint64_t pieceBegin, std::uint64_t pieceEnd) {
        char name[32];
        std::snprintf(name, sizeof(name), "sub_%llx", static_cast<unsigned long long>(pieceBegin));
        pieces.push_back({name, pieceBegin, pieceEnd - pieceBegin});
    };
    const auto nextBoundary = [&](std::uint64_t address, std::uint64_t limit) {
        for (std::uint64_t offset = address - begin; offset < limit - begin; ++offset) {
            if (lengths[static_cast<std::size_t>(offset)] != 0) return begin + offset;
        }
        return std::uint64_t{0};
    };
    for (const auto& [pieceBegin, pieceEnd] : runs) {
        std::vector<std::pair<std::uint64_t, std::uint64_t>> runBranches;
        for (auto it = std::lower_bound(branches.begin(), branches.end(), std::pair<std::uint64_t, std::uint64_t>{pieceBegin, 0});
             it != branches.end() && it->first < pieceEnd; ++it) {
            if (it->second > pieceBegin && it->second < pieceEnd) runBranches.emplace_back(it->first, it->second);
        }
        std::set<std::uint64_t> cuts;
        std::size_t iteration = 0;
        for (; iteration < 64; ++iteration) {
            std::vector<std::pair<std::uint64_t, std::uint64_t>> blockers;
            for (const auto& [from, to] : runBranches) {
                if (!cuts.contains(to)) blockers.emplace_back(std::min(from, to), std::max(from, to));
            }
            std::sort(blockers.begin(), blockers.end());
            bool changed = false;
            std::uint64_t start = pieceBegin;
            auto cut = cuts.begin();
            for (;;) {
                const std::uint64_t stop = cut == cuts.end() ? pieceEnd : *cut;
                if (stop - start > MaximumPieceBytes + ZYDIS_MAX_INSTRUCTION_LENGTH) {
                    std::size_t index = 0;
                    std::uint64_t blockEnd = 0;
                    std::uint64_t chosen = 0;
                    const std::uint64_t limit = start + MaximumPieceBytes + 1;
                    for (std::uint64_t candidate = nextBoundary(start + MaximumPieceBytes / 2, limit); candidate != 0; candidate = nextBoundary(candidate + 1, limit)) {
                        while (index < blockers.size() && blockers[index].first < candidate) {
                            blockEnd = std::max(blockEnd, blockers[index].second);
                            ++index;
                        }
                        if (candidate > blockEnd) chosen = candidate;
                    }
                    if (chosen == 0) {
                        for (std::uint64_t offset = start + MaximumPieceBytes - begin; offset > start - begin; --offset) {
                            if (lengths[static_cast<std::size_t>(offset)] != 0) {
                                chosen = begin + offset;
                                break;
                            }
                        }
                        ++forced;
                    }
                    const auto inserted = cuts.insert(chosen).first;
                    changed = true;
                    start = chosen;
                    cut = std::next(inserted);
                    continue;
                }
                if (cut == cuts.end()) break;
                start = *cut;
                ++cut;
            }
            if (changed) continue;
            for (const auto& [from, to] : runBranches) {
                const auto crossing = cuts.upper_bound(std::min(from, to));
                if (crossing != cuts.end() && *crossing <= std::max(from, to) && !cuts.contains(to)) {
                    cuts.insert(to);
                    ++targetCuts;
                    changed = true;
                }
            }
            if (!changed) break;
        }
        if (iteration == 64) {
            for (const auto& [from, to] : runBranches) {
                if (cuts.insert(to).second) ++targetCuts;
            }
        }
        std::uint64_t start = pieceBegin;
        for (const auto cut : cuts) {
            emit(start, cut);
            start = cut;
        }
        emit(start, pieceEnd);
    }
    if (pieces.size() == 1 && pieces.front().size == function.size) return {function};
    if (!pieces.empty() && pieces.front().address == function.address) pieces.front().name = function.name;
    if (StatisticsEnabled()) {
        std::uint64_t covered = 0;
        std::uint64_t largestPiece = 0;
        std::uint64_t largestRun = 0;
        std::size_t uncut = 0;
        for (const auto& [runStart, runStop] : runs) largestRun = std::max(largestRun, runStop - runStart);
        for (const auto& piece : pieces) {
            covered += piece.size;
            largestPiece = std::max(largestPiece, piece.size);
            if (piece.size > MaximumPieceBytes) ++uncut;
        }
        StatisticsLine(std::format("rx-stats: split F=0x{:x} range=[0x{:x},0x{:x}) bytes={} seeds={} seed_roots={} walk_roots={} decoded={} branches={} runs={} max_run_bytes={} pieces={} covered_bytes={} max_piece_bytes={} over64KiB={} forced_cuts={} target_cuts={} elapsed_ms={}\n",
                                    begin, begin, end, function.size, std::distance(seeds.lower_bound(begin), seeds.lower_bound(end)), seedRoots, walkRoots, DecodedCount(lengths), branches.size(),
                                    runs.size(), largestRun, pieces.size(), covered, largestPiece, uncut, forced, targetCuts, StatisticsClock() - started));
        auto offset = std::uint64_t{0};
        for (const auto& piece : pieces) {
            std::size_t count = 0;
            while (offset < piece.address - begin) offset += lengths[static_cast<std::size_t>(offset)] != 0 ? lengths[static_cast<std::size_t>(offset)] : 1;
            for (auto it = offset; it < piece.address - begin + piece.size;) {
                const auto length = lengths[static_cast<std::size_t>(it)];
                ++count;
                it += length != 0 ? length : 1;
            }
            StatisticsLine(std::format("rx-stats: piece F=0x{:x} range=[0x{:x},0x{:x}) bytes={} instr={}\n", piece.address, piece.address, piece.address + piece.size, piece.size, count));
        }
    }
    return pieces;
}

std::uint64_t SeededFunctionEnd(const ElfImage& image, ZydisDecoder& decoder, const ImageSymbol& function) {
    const std::uint64_t begin = function.address;
    const std::uint64_t end = begin + function.size;
    std::uint64_t farthest = begin;
    ZydisDecodedInstruction instruction;
    ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT];
    const auto decode = [&](std::uint64_t address) {
        const auto bytes = image.Bytes(address, end - address);
        return !bytes.empty() && ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder, bytes.data(), static_cast<ZyanUSize>(bytes.size()), &instruction, operands));
    };
    for (std::uint64_t address = begin; address < end && decode(address) && instruction.mnemonic != ZYDIS_MNEMONIC_INT3; address += instruction.length) farthest = address + instruction.length;
    return std::max(farthest, ReachableEnd(image, decoder, function, true));
}

std::uint64_t ReachableEnd(const ElfImage& image, ZydisDecoder& decoder, const ImageSymbol& function, bool followCalls) {
    const std::uint64_t begin = function.address;
    const std::uint64_t end = begin + function.size;
    std::uint64_t farthest = begin;
    ZydisDecodedInstruction instruction;
    ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT];
    const auto decode = [&](std::uint64_t address) {
        const auto bytes = image.Bytes(address, end - address);
        return !bytes.empty() && ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder, bytes.data(), static_cast<ZyanUSize>(bytes.size()), &instruction, operands));
    };
    std::vector<std::uint64_t> work{begin};
    std::set<std::uint64_t> visited;
    while (!work.empty()) {
        const std::uint64_t address = work.back();
        work.pop_back();
        if (address < begin || address >= end || !visited.insert(address).second || !decode(address)) continue;
        farthest = std::max(farthest, address + instruction.length);
        const auto category = instruction.meta.category;
        if (category != ZYDIS_CATEGORY_UNCOND_BR && !IsBoundary(instruction)) work.push_back(address + instruction.length);
        std::uint64_t target = 0;
        if (followCalls || category != ZYDIS_CATEGORY_CALL) {
            if (DirectTarget(instruction, operands[0], address, target) && target >= begin && target < end) work.push_back(target);
        }
    }
    return farthest;
}

EntryCuts CutSwallowedEntries(const ElfImage& image, std::vector<ImageSymbol>& functions, ZydisDecoder& decoder, std::map<std::uint64_t, FunctionSource>& sources,
                              std::vector<ImageSymbol>& pending, const std::set<std::uint64_t>& calledInside, const std::set<std::uint64_t>& called) {
    const auto [table, bytes] = image.Relocations();
    const auto entries = image.Bytes(table, bytes);
    std::vector<std::uint64_t> addends;
    for (std::size_t offset = 0; offset + 24 <= entries.size(); offset += 24) {
        std::uint64_t where = 0;
        std::uint64_t info = 0;
        std::int64_t addend = 0;
        std::memcpy(&where, entries.data() + offset, 8);
        std::memcpy(&info, entries.data() + offset + 8, 8);
        std::memcpy(&addend, entries.data() + offset + 16, 8);
        if (info != 8 || image.IsExecutable(where) || !image.IsExecutable(static_cast<std::uint64_t>(addend))) continue;
        addends.push_back(static_cast<std::uint64_t>(addend));
    }
    for (const auto target : calledInside) {
        if (image.IsExecutable(target)) addends.push_back(target);
    }
    std::sort(addends.begin(), addends.end());
    addends.erase(std::unique(addends.begin(), addends.end()), addends.end());
    std::map<std::uint64_t, std::vector<std::uint64_t>> swallowed;
    for (const auto addend : addends) {
        const auto next = std::upper_bound(functions.begin(), functions.end(), addend, [](std::uint64_t value, const ImageSymbol& symbol) { return value < symbol.address; });
        if (next == functions.begin()) continue;
        const auto owner = std::prev(next);
        if (addend == owner->address || addend >= owner->address + owner->size) continue;
        const auto source = sources.find(owner->address);
        if (source != sources.end() && source->second == FunctionSource::Table) continue;
        if (!InstructionBoundary(image, decoder, owner->address, addend)) continue;
        swallowed[owner->address].push_back(addend);
    }
    EntryCuts cuts;
    std::vector<ImageSymbol> added;
    const auto byAddress = [](const ImageSymbol& symbol, std::uint64_t value) { return symbol.address < value; };
    for (const auto& [address, entries] : swallowed) {
        const auto owner = std::lower_bound(functions.begin(), functions.end(), address, byAddress);
        if (owner == functions.end() || owner->address != address || entries.empty()) continue;
        if (entries.front() < ReachableEnd(image, decoder, *owner, false)) continue;
        bool standalone = true;
        std::vector<ImageSymbol> parts;
        std::size_t absorbed = 0;
        for (std::size_t index = 0; index < entries.size() && standalone; ++index) {
            std::uint64_t end = index + 1 < entries.size() ? entries[index + 1] : address + owner->size;
            std::uint64_t absorbedHere = 0;
            auto check = ValidateEntry(image, decoder, entries[index], end, {}, 0, false, true);
            if (index + 1 == entries.size()) {
                const auto notBelow = [](const ImageSymbol& symbol, std::uint64_t value) { return symbol.address < value; };
                while (!check.valid && check.reason == "boundary" && absorbedHere < 8) {
                    const auto next = std::lower_bound(functions.begin(), functions.end(), end, notBelow);
                    if (next == functions.end() || next->address != end) break;
                    const auto source = sources.find(next->address);
                    if (source == sources.end() || source->second != FunctionSource::Prologue) break;
                    if (called.contains(next->address) || std::binary_search(addends.begin(), addends.end(), next->address)) break;
                    end += next->size;
                    ++absorbedHere;
                    check = ValidateEntry(image, decoder, entries[index], end, {}, 0, false, true);
                }
                absorbed += check.valid ? absorbedHere : 0;
            }
            standalone = check.valid;
            if (standalone) {
                char name[32];
                std::snprintf(name, sizeof(name), "sub_%llx", static_cast<unsigned long long>(entries[index]));
                parts.push_back({name, entries[index], end - entries[index]});
            }
        }
        if (!standalone) continue;
        owner->size = entries.front() - address;
        if (absorbed != 0) {
            const auto above = [](std::uint64_t value, const ImageSymbol& symbol) { return value < symbol.address; };
            const auto first = std::upper_bound(functions.begin(), functions.end(), parts.back().address, above);
            const auto last = std::upper_bound(functions.begin(), functions.end(), parts.back().address + parts.back().size - 1, above);
            for (auto gone = first; gone != last; ++gone) {
                sources.erase(gone->address);
                pending.erase(std::remove_if(pending.begin(), pending.end(), [&](const ImageSymbol& symbol) { return symbol.address == gone->address; }), pending.end());
            }
            functions.erase(first, last);
            cuts.absorbed += absorbed;
        }
        ++cuts.owners;
        cuts.clusters += entries.size() > 1 ? 1 : 0;
        cuts.functions += parts.size();
        added.insert(added.end(), parts.begin(), parts.end());
    }
    for (const auto& part : added) {
        functions.insert(std::lower_bound(functions.begin(), functions.end(), part.address, byAddress), part);
        sources[part.address] = FunctionSource::Pointer;
        pending.push_back(part);
    }
    return cuts;
}


bool IsTailTerminator(const ZydisDecodedInstruction& instruction) {
    const auto mnemonic = instruction.mnemonic;
    return mnemonic == ZYDIS_MNEMONIC_RET || mnemonic == ZYDIS_MNEMONIC_JMP || mnemonic == ZYDIS_MNEMONIC_UD2 || mnemonic == ZYDIS_MNEMONIC_HLT ||
           mnemonic == ZYDIS_MNEMONIC_INT3;
}

bool InteriorTarget(const ElfImage& image, ZydisDecoder& decoder, const ImageSymbol& owner, std::uint64_t target) {
    return target != owner.address && InstructionBoundary(image, decoder, owner.address, target);
}

std::uint64_t ExecutableSegmentEnd(const ElfImage& image, std::uint64_t address) {
    for (const auto& segment : image.Segments()) {
        if (segment.executable && address >= segment.address && address - segment.address < segment.size) return segment.address + segment.size;
    }
    return std::uint64_t{0};
}

bool TailTransfer(const ElfImage& image, ZydisDecoder& decoder, const ImageSymbol& function, std::uint64_t& end) {
    const auto bytes = image.Bytes(function.address, function.size);
    ZydisDecodedInstruction instruction;
    ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT];
    std::uint64_t offset = 0;
    end = function.address;
    while (offset < bytes.size()) {
        if (ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, bytes.data() + offset, static_cast<ZyanUSize>(bytes.size() - offset), &instruction, operands))) return false;
        offset += instruction.length;
        end = function.address + offset;
    }
    return offset != 0 && !IsTailTerminator(instruction);
}

enum class TailKind { None, Function, Padding, Undecodable, SegmentEnd, Conflict, Hole };

bool IsSeedKind(FunctionSource source) {
    return source == FunctionSource::Pointer || source == FunctionSource::Prologue || source == FunctionSource::Entry || source == FunctionSource::Tail || source == FunctionSource::Gap;
}

TailKind ClassifyTail(const ElfImage& image, ZydisDecoder& decoder, const std::vector<ImageSymbol>& functions, const std::map<std::uint64_t, FunctionSource>& sources,
                      const ImageSymbol& function, std::uint64_t& end) {
    if (!TailTransfer(image, decoder, function, end)) return TailKind::None;
    const auto next = std::lower_bound(functions.begin(), functions.end(), end, [](const ImageSymbol& symbol, std::uint64_t value) { return symbol.address < value; });
    if (next != functions.end() && next->address == end && next->size != 0) return TailKind::Function;
    const std::uint64_t limit = ExecutableSegmentEnd(image, end);
    if (limit == 0) return TailKind::SegmentEnd;
    const std::uint64_t stop = next == functions.end() ? limit : std::min(limit, next->address);
    const auto gap = image.Bytes(end, stop - end);
    if (!gap.empty() && gap.size() == stop - end && std::all_of(gap.begin(), gap.end(), IsPadding)) return TailKind::Padding;
    ZydisDecodedInstruction instruction;
    ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT];
    const auto bytes = image.Bytes(end, ZYDIS_MAX_INSTRUCTION_LENGTH);
    if (bytes.empty() || ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, bytes.data(), static_cast<ZyanUSize>(bytes.size()), &instruction, operands))) return TailKind::Undecodable;
    const auto inside = std::upper_bound(functions.begin(), functions.end(), end, [](std::uint64_t value, const ImageSymbol& symbol) { return value < symbol.address; });
    if (inside != functions.end() && inside->address < end + instruction.length) {
        const auto source = sources.find(inside->address);
        if (source == sources.end() || !IsSeedKind(source->second)) return TailKind::Conflict;
    }
    return TailKind::Hole;
}

struct ScannedInstruction {
    ZydisDecodedInstruction instruction;
    ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT];
    std::uint64_t address = 0;
    std::uint64_t Next() const { return address + instruction.length; }
};

std::vector<ScannedInstruction> ScanRange(const ElfImage& image, ZydisDecoder& decoder, std::uint64_t begin, std::uint64_t end) {
    std::vector<ScannedInstruction> instructions;
    const auto bytes = image.Bytes(begin, end - begin);
    for (std::uint64_t offset = 0; offset < bytes.size();) {
        ScannedInstruction decoded;
        decoded.address = begin + offset;
        if (ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, bytes.data() + offset, static_cast<ZyanUSize>(bytes.size() - offset), &decoded.instruction, decoded.operands)) ||
            decoded.instruction.length == 0) break;
        offset += decoded.instruction.length;
        instructions.push_back(decoded);
    }
    return instructions;
}

std::int64_t ImmediateValue(const ZydisDecodedOperand& operand) {
    return operand.imm.is_signed ? static_cast<std::int64_t>(operand.imm.value.s) : static_cast<std::int64_t>(operand.imm.value.u);
}

bool RangeGuard(const ZydisDecodedInstruction& instruction) {
    switch (instruction.mnemonic) {
    case ZYDIS_MNEMONIC_JNBE:
    case ZYDIS_MNEMONIC_JNB:
    case ZYDIS_MNEMONIC_JB:
    case ZYDIS_MNEMONIC_JBE:
    case ZYDIS_MNEMONIC_JNLE:
    case ZYDIS_MNEMONIC_JNL:
    case ZYDIS_MNEMONIC_JL:
    case ZYDIS_MNEMONIC_JLE: return true;
    default: return false;
    }
}

struct JumpTable {
    std::uint64_t base = 0;
    std::size_t bound = 0;
};

std::optional<JumpTable> ResolveJumpTable(const std::vector<ScannedInstruction>& instructions, std::size_t site) {
    ZydisRegister reg = instructions[site].operands[0].reg.value;
    std::int64_t extra = 0;
    for (std::size_t index = site; index-- > (site > 79 ? site - 79 : 0);) {
        const auto& decoded = instructions[index];
        const auto& instruction = decoded.instruction;
        const auto& operands = decoded.operands;
        const auto category = instruction.meta.category;
        const bool transfer = category == ZYDIS_CATEGORY_CALL || instruction.mnemonic == ZYDIS_MNEMONIC_RET || instruction.mnemonic == ZYDIS_MNEMONIC_UD2 ||
                              instruction.mnemonic == ZYDIS_MNEMONIC_HLT || instruction.mnemonic == ZYDIS_MNEMONIC_INT3 ||
                              (instruction.mnemonic == ZYDIS_MNEMONIC_JMP && operands[0].type != ZYDIS_OPERAND_TYPE_IMMEDIATE);
        if (instruction.operand_count == 0 || operands[0].type != ZYDIS_OPERAND_TYPE_REGISTER || operands[0].reg.value != reg) {
            if (transfer) return std::nullopt;
            continue;
        }
        const bool move = instruction.mnemonic == ZYDIS_MNEMONIC_MOV || instruction.mnemonic == ZYDIS_MNEMONIC_MOVSXD || instruction.mnemonic == ZYDIS_MNEMONIC_MOVSX ||
                          instruction.mnemonic == ZYDIS_MNEMONIC_MOVZX;
        if (instruction.mnemonic == ZYDIS_MNEMONIC_LEA && instruction.operand_count >= 2 && operands[1].type == ZYDIS_OPERAND_TYPE_MEMORY &&
            operands[1].mem.base == ZYDIS_REGISTER_RIP && operands[1].mem.index == ZYDIS_REGISTER_NONE) {
            return JumpTable{decoded.Next() + static_cast<std::uint64_t>(operands[1].mem.disp.value) + static_cast<std::uint64_t>(extra), 0};
        }
        if ((instruction.mnemonic == ZYDIS_MNEMONIC_ADD || instruction.mnemonic == ZYDIS_MNEMONIC_SUB) && instruction.operand_count >= 2 && operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
            extra += instruction.mnemonic == ZYDIS_MNEMONIC_ADD ? ImmediateValue(operands[1]) : -ImmediateValue(operands[1]);
            continue;
        }
        if (instruction.mnemonic == ZYDIS_MNEMONIC_ADD && instruction.operand_count >= 2 && operands[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
            reg = operands[1].reg.value;
            continue;
        }
        if (move && instruction.operand_count >= 2) {
            const auto& source = operands[1];
            if (source.type == ZYDIS_OPERAND_TYPE_REGISTER) {
                reg = source.reg.value;
                continue;
            }
            if (source.type == ZYDIS_OPERAND_TYPE_MEMORY && source.mem.base != ZYDIS_REGISTER_RIP) {
                if (source.mem.base == ZYDIS_REGISTER_NONE) return JumpTable{static_cast<std::uint64_t>(source.mem.disp.value) + static_cast<std::uint64_t>(extra), 0};
                reg = source.mem.base;
                extra += source.mem.disp.value;
                continue;
            }
            return std::nullopt;
        }
        if ((operands[0].actions & ZYDIS_OPERAND_ACTION_MASK_WRITE) != 0) return std::nullopt;
        if (transfer) return std::nullopt;
    }
    return std::nullopt;
}

std::size_t JumpTableBound(const std::vector<ScannedInstruction>& instructions, std::size_t site) {
    unsigned conditional = 0;
    bool range = false;
    for (std::size_t index = site; index-- > (site > 15 ? site - 15 : 0);) {
        const auto& decoded = instructions[index];
        const auto& instruction = decoded.instruction;
        if (instruction.mnemonic == ZYDIS_MNEMONIC_CMP && instruction.operand_count >= 2 && decoded.operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER &&
            decoded.operands[1].type == ZYDIS_OPERAND_TYPE_IMMEDIATE) {
            const auto value = ImmediateValue(decoded.operands[1]);
            return range && value >= 0 && value < 65536 ? static_cast<std::size_t>(value) + 1 : 0;
        }
        if (RangeGuard(instruction)) range = true;
        const auto category = instruction.meta.category;
        if (category == ZYDIS_CATEGORY_CALL || category == ZYDIS_CATEGORY_UNCOND_BR || instruction.mnemonic == ZYDIS_MNEMONIC_RET || 
            instruction.mnemonic == ZYDIS_MNEMONIC_UD2 || instruction.mnemonic == ZYDIS_MNEMONIC_HLT || instruction.mnemonic == ZYDIS_MNEMONIC_INT3) return 0;
        if (category == ZYDIS_CATEGORY_COND_BR && ++conditional >= 2) return 0;
    }
    return 0;
}

std::vector<std::uint64_t> JumpTableEntries(const ElfImage& image, const std::vector<ScannedInstruction>& instructions, std::size_t site, const std::vector<std::uint64_t>& labels,
                                            const std::vector<ImageSymbol>& functions) {
    const auto table = ResolveJumpTable(instructions, site);
    if (!table) return {};
    const std::size_t bound = JumpTableBound(instructions, site);
    const auto entry = [&](std::uint64_t address) {
        const auto* owner = Covering(functions, address);
        return owner != nullptr && owner->address == address;
    };
    std::vector<std::uint64_t> entries;
    for (const bool self : {false, true}) {
        for (std::size_t index = 0; index < (bound != 0 && !self ? std::min<std::size_t>(bound, 65536) : 65536); ++index) {
            std::int32_t raw = 0;
            const auto bytes = image.Bytes(table->base + 4 * index, 4);
            if (bytes.size() < 4) break;
            std::memcpy(&raw, bytes.data(), 4);
            const std::uint64_t target = table->base + (self ? 4 * index : 0) + static_cast<std::uint64_t>(static_cast<std::int64_t>(raw));
            if (std::abs(static_cast<std::int64_t>(raw)) > 0x4000000 || ExecutableSegmentEnd(image, target) == 0) break;
            if (bound == 0 && !self && !std::binary_search(labels.begin(), labels.end(), target) && !entry(target)) break;
            entries.push_back(target);
        }
        if (!entries.empty() || bound != 0) break;
    }
    return entries;
}

struct GapCoverage {
    std::size_t functions = 0;
    std::size_t padding = 0;
    std::size_t undecodable = 0;
    std::size_t data = 0;
    std::uint64_t head = 0;
    std::uint64_t bytes = 0;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> added;
    std::vector<std::uint64_t> bad;
};

bool PaddingInstruction(const ZydisDecodedInstruction& instruction) {
    return instruction.mnemonic == ZYDIS_MNEMONIC_INT3 || instruction.mnemonic == ZYDIS_MNEMONIC_NOP;
}

GapCoverage ExamineGaps(const ElfImage& image, ZydisDecoder& decoder, const std::vector<ImageSymbol>& functions) {
    GapCoverage result;
    const auto byAddress = [](const ImageSymbol& symbol, std::uint64_t value) { return symbol.address < value; };
    const auto startsAt = [&](std::uint64_t address) {
        const auto found = std::lower_bound(functions.begin(), functions.end(), address, byAddress);
        return found != functions.end() && found->address == address;
    };
    for (const auto& segment : image.Segments()) {
        if (!segment.executable) continue;
        const std::uint64_t limit = segment.address + segment.size;
        auto function = std::lower_bound(functions.begin(), functions.end(), segment.address, byAddress);
        if (function == functions.end() || function->address >= limit) continue;
        result.head = function->address - segment.address;
        std::uint64_t cursor = function->address;
        const auto examine = [&](std::uint64_t begin, std::uint64_t end) {
            const auto bytes = image.Bytes(begin, end - begin);
            if (bytes.empty() || bytes.size() != end - begin) return;
            std::uint64_t offset = 0;
            const auto separator = [&](std::uint64_t at) { return at < bytes.size() && (bytes[at] == 0xCC || bytes[at] == 0x00); };
            while (offset < bytes.size()) {
                if (separator(offset)) {
                    while (separator(offset)) ++offset;
                    ++result.padding;
                    continue;
                }
                const std::uint64_t start = begin + offset;
                std::vector<ScannedInstruction> decoded;
                for (;;) {
                    ScannedInstruction item;
                    item.address = begin + offset;
                    if (ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, bytes.data() + offset, static_cast<ZyanUSize>(bytes.size() - offset), &item.instruction, item.operands)) ||
                        item.instruction.length == 0) break;
                    offset += item.instruction.length;
                    decoded.push_back(item);
                    if (offset >= bytes.size() || separator(offset)) break;
                }
                if (decoded.empty()) {
                    ++result.undecodable;
                    result.bad.push_back(start);
                    return;
                }
                const std::uint64_t decodedEnd = offset;
                while (!decoded.empty() && PaddingInstruction(decoded.back().instruction)) {
                    offset -= decoded.back().instruction.length;
                    decoded.pop_back();
                }
                if (decoded.empty()) {
                    ++result.padding;
                    offset = decodedEnd;
                    continue;
                }
                const std::uint64_t stop = begin + offset;
                if (!IsTailTerminator(decoded.back().instruction) && !startsAt(stop)) {
                    ++result.data;
                    result.bad.push_back(start);
                    offset = decodedEnd;
                    continue;
                }
                ++result.functions;
                result.bytes += stop - start;
                result.added.emplace_back(start, stop);
            }
        };
        for (; function != functions.end() && function->address < limit; ++function) {
            if (function->address > cursor) examine(cursor, function->address);
            cursor = std::max(cursor, function->address + std::max<std::uint64_t>(function->size, 1));
        }
        if (cursor < limit) examine(cursor, limit);
    }
    return result;
}

struct TailRepair {
    std::size_t removed = 0;
    std::size_t restored = 0;
    std::size_t tails = 0;
    std::size_t targets = 0;
    std::size_t cuts = 0;
    std::size_t steps = 0;
    std::size_t gaps = 0;
    std::size_t padding = 0;
    std::size_t undecodable = 0;
    std::size_t tables = 0;
    std::size_t entries = 0;
};

TailRepair RepairFunctionTails(const ElfImage& image, std::vector<ImageSymbol>& functions, std::map<std::uint64_t, FunctionSource>& sources, ZydisDecoder& decoder, bool stats) {
    TailRepair result;
    const auto byAddress = [](const ImageSymbol& symbol, std::uint64_t value) { return symbol.address < value; };
    const auto byValue = [](std::uint64_t value, const ImageSymbol& symbol) { return value < symbol.address; };
    const auto locate = [&](std::uint64_t address) { return std::lower_bound(functions.begin(), functions.end(), address, byAddress); };
    const auto startsAt = [&](std::uint64_t address) {
        const auto found = locate(address);
        return found != functions.end() && found->address == address;
    };
    const auto reclaim = [&](std::uint64_t start) {
        std::uint64_t address = start;
        const std::uint64_t limit = ExecutableSegmentEnd(image, start);
        ZydisDecodedInstruction instruction;
        ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT];
        while (address < limit) {
            const auto bytes = image.Bytes(address, std::min<std::uint64_t>(ZYDIS_MAX_INSTRUCTION_LENGTH, limit - address));
            if (bytes.empty() || ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, bytes.data(), static_cast<ZyanUSize>(bytes.size()), &instruction, operands))) break;
            const std::uint64_t next = address + instruction.length;
            for (auto inside = std::upper_bound(functions.begin(), functions.end(), address, byValue); inside != functions.end() && inside->address < next;) {
                const auto source = sources.find(inside->address);
                if (source == sources.end() || !IsSeedKind(source->second)) return address;
                sources.erase(inside->address);
                inside = functions.erase(inside);
                ++result.removed;
            }
            if (startsAt(next)) return next;
            address = next;
        }
        return address;
    };
    const auto extend = [&](std::uint64_t start) {
        const std::uint64_t stop = reclaim(start);
        if (stop <= start) return false;
        char name[32];
        std::snprintf(name, sizeof(name), "sub_%llx", static_cast<unsigned long long>(start));
        ImageSymbol body{name, start, stop - start};
        body.size = std::clamp<std::uint64_t>(SeededFunctionEnd(image, decoder, body) - start, 1, body.size);
        const auto function = locate(start);
        if (function != functions.end() && function->address == start) function->size = body.size;
        else functions.insert(function, body);
        return true;
    };
    std::vector<std::uint64_t> queue;
    std::set<std::uint64_t> mine;
    std::set<std::uint64_t> unseen;
    std::set<std::uint64_t> swept;
    for (const auto& function : functions) {
        queue.push_back(function.address);
        swept.insert(function.address);
    }
    if (SeedPointers() && SeedPrologues() && SeedEntries()) {
        const auto gaps = ExamineGaps(image, decoder, functions);
        result.padding = gaps.padding;
        result.undecodable = gaps.undecodable + gaps.data;
        for (const auto& [start, end] : gaps.added) {
            char name[32];
            std::snprintf(name, sizeof(name), "sub_%llx", static_cast<unsigned long long>(start));
            const auto next = locate(start);
            const ImageSymbol body{name, start, end - start};
            functions.insert(next, body);
            sources[start] = FunctionSource::Gap;
            mine.insert(start);
            unseen.insert(start);
            queue.push_back(start);
            ++result.gaps;
            if (stats) StatisticsLine(std::format("rx-stats: tail-gap address={:#x} bytes={}\n", start, end - start));
        }
    }
    const std::size_t budget = functions.size() + (std::size_t{1} << 20);
    for (; !queue.empty() && result.steps < budget; ++result.steps) {
        const std::uint64_t address = queue.back();
        queue.pop_back();
        auto function = locate(address);
        if (function == functions.end() || function->address != address) continue;
        std::uint64_t size = function->size;
        std::uint64_t end = 0;
        TailKind kind = TailKind::None;
        if (size == 0) {
            if (extend(address)) {
                ++result.restored;
                mine.insert(address);
                unseen.insert(address);
                queue.push_back(address);
            }
            continue;
        }
        if (unseen.erase(address) != 0 || swept.erase(address) != 0) {
            std::map<std::uint64_t, std::set<std::uint64_t>> cut;
            std::vector<std::uint64_t> targets;
            std::size_t indirect = 0;
            const auto bytes = image.Bytes(address, size);
            ZydisDecodedInstruction instruction;
            ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT];
            for (std::uint64_t offset = 0; offset < bytes.size();) {
                if (ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, bytes.data() + offset, static_cast<ZyanUSize>(bytes.size() - offset), &instruction, operands))) break;
                const std::uint64_t where = address + offset;
                offset += instruction.length;
                if (instruction.mnemonic == ZYDIS_MNEMONIC_JMP && operands[0].type == ZYDIS_OPERAND_TYPE_REGISTER) ++indirect;
                std::uint64_t target = 0;
                if (!DirectTarget(instruction, operands[0], where, target) || ExecutableSegmentEnd(image, target) == 0) continue;
                targets.push_back(target);
            }
            if (indirect != 0) {
                const auto decoded = ScanRange(image, decoder, address, address + size);
                std::vector<std::uint64_t> labels;
                for (const auto& item : decoded) labels.push_back(item.address);
                for (std::size_t index = 0; index < decoded.size(); ++index) {
                    if (decoded[index].instruction.mnemonic != ZYDIS_MNEMONIC_JMP || decoded[index].operands[0].type != ZYDIS_OPERAND_TYPE_REGISTER) continue;
                    const auto entries = JumpTableEntries(image, decoded, index, labels, functions);
                    if (entries.empty()) continue;
                    ++result.tables;
                    result.entries += entries.size();
                    targets.insert(targets.end(), entries.begin(), entries.end());
                }
            }
            for (const auto target : targets) {
                const auto* owner = Covering(functions, target);
                if (owner != nullptr) {
                    if (owner->address != address && !IsImportThunk(image, decoder, target) && InteriorTarget(image, decoder, *owner, target)) cut[owner->address].insert(target);
                    continue;
                }
                if (!mine.contains(address) || IsStub(decoder, image.Bytes(target, ZYDIS_MAX_INSTRUCTION_LENGTH))) continue;
                if (!extend(target)) continue;
                sources[target] = FunctionSource::Call;
                mine.insert(target);
                unseen.insert(target);
                queue.push_back(target);
                ++result.targets;
                if (stats) StatisticsLine(std::format("rx-stats: tail-target address={:#x} bytes={}\n", target, locate(target)->size));
            }
            for (const auto& [owner, entries] : cut) {
                const auto function = locate(owner);
                if (function == functions.end() || function->address != owner) continue;
                const std::uint64_t limit = function->address + function->size;
                function->size = *entries.begin() - owner;
                swept.insert(owner);
                queue.push_back(owner);
                for (auto entry = entries.begin(); entry != entries.end(); ++entry) {
                    char name[32];
                    std::snprintf(name, sizeof(name), "sub_%llx", static_cast<unsigned long long>(*entry));
                    const auto above = std::next(entry);
                    const ImageSymbol piece{name, *entry, (above == entries.end() ? limit : *above) - *entry};
                    functions.insert(locate(*entry), piece);
                    sources[*entry] = FunctionSource::Call;
                    mine.insert(*entry);
                    unseen.insert(*entry);
                    queue.push_back(*entry);
                    ++result.cuts;
                }
            }
            function = locate(address);
            if (function == functions.end() || function->address != address) continue;
            size = function->size;
        }
        kind = ClassifyTail(image, decoder, functions, sources, *function, end);
        if (kind != TailKind::Hole || Covering(functions, end) != nullptr) continue;
        if (!extend(end)) continue;
        sources[end] = FunctionSource::Tail;
        mine.insert(end);
        unseen.insert(end);
        queue.push_back(end);
        ++result.tails;
        if (stats) StatisticsLine(std::format("rx-stats: tail after={:#x} address={:#x} bytes={}\n", address, end, locate(end)->size));
    }
    return result;
}

void CheckTailInvariants(const ElfImage& image, const std::vector<ImageSymbol>& functions, const std::map<std::uint64_t, FunctionSource>& sources, ZydisDecoder& decoder) {
    std::vector<std::string> examples;
    std::size_t holes = 0;
    std::size_t empty = 0;
    std::size_t inside = 0;
    for (const auto& function : functions) {
        if (function.size == 0) {
            ++empty;
            if (examples.size() < 8) examples.push_back(std::format("empty function {} at {:#x}", function.name, function.address));
            continue;
        }
        ZydisDecodedInstruction instruction;
        ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT];
        const auto bytes = image.Bytes(function.address, function.size);
        for (std::uint64_t offset = 0; offset < bytes.size();) {
            if (ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, bytes.data() + offset, static_cast<ZyanUSize>(bytes.size() - offset), &instruction, operands))) break;
            const std::uint64_t where = function.address + offset;
            offset += instruction.length;
            const auto category = instruction.meta.category;
            if ((category != ZYDIS_CATEGORY_CALL && category != ZYDIS_CATEGORY_UNCOND_BR && category != ZYDIS_CATEGORY_COND_BR) || operands[0].type != ZYDIS_OPERAND_TYPE_IMMEDIATE) continue;
            std::uint64_t target = 0;
            if (ZYAN_FAILED(ZydisCalcAbsoluteAddress(&instruction, &operands[0], where, &target))) continue;
            const auto* owner = Covering(functions, target);
            if (owner == nullptr || owner->address == function.address || IsImportThunk(image, decoder, target) || !InteriorTarget(image, decoder, *owner, target)) continue;
            ++inside;
            if (examples.size() < 8) {
                examples.push_back(std::format("{} at {:#x} transfers to {:#x} inside {} [{:#x}, {:#x})", function.name, where, target, owner->name, owner->address, owner->address + owner->size));
            }
        }
        std::uint64_t end = 0;
        if (ClassifyTail(image, decoder, functions, sources, function, end) != TailKind::Hole) continue;
        ++holes;
        if (examples.size() < 8) examples.push_back(std::format("{} [{:#x}, {:#x}) transfers to {:#x}", function.name, function.address, function.address + function.size, end));
    }
    if (holes == 0 && empty == 0 && inside == 0) return;
    std::string text;
    for (const auto& example : examples) text += "; " + example;
    throw std::runtime_error(std::format("rx: {} function(s) transfer to code no translated function starts at, {} transfer(s) into the body of another function, {} empty function(s){}", holes, inside,
                                        empty, text));
}

void CheckStaticTargets(const ElfImage& image, const std::vector<ImageSymbol>& functions, ZydisDecoder& decoder, bool stats) {
    enum class Kind { Label, Entry, Exempt, Inside, Misaligned, Uncovered };
    struct Counts {
        std::size_t plt = 0;
        std::size_t padding = 0;
        std::size_t undecodable = 0;
        std::size_t outside = 0;
        std::size_t relative = 0;
        std::size_t relativeBad = 0;
        std::size_t unwind = 0;
        std::size_t unwindBad = 0;
        std::size_t tables = 0;
        std::size_t entries = 0;
        std::size_t rawPointers = 0;
        std::size_t rawBad = 0;
        std::size_t data = 0;
        std::size_t partial = 0;
        std::size_t gapBytes = 0;
        std::array<std::size_t, 3> direct{};
        std::array<std::size_t, 3> table{};
    } counts;
    std::vector<std::string> examples;
    const auto note = [&](const std::string& text) {
        if (examples.size() < 8) examples.push_back(text);
    };
    const auto isEntry = [&](std::uint64_t address) {
        const auto* owner = Covering(functions, address);
        return owner != nullptr && owner->address == address;
    };
    const auto inert = [&](std::uint64_t target) {
        if (ExecutableSegmentEnd(image, target) == 0) {
            ++counts.outside;
            return true;
        }
        const auto bytes = image.Bytes(target, ZYDIS_MAX_INSTRUCTION_LENGTH);
        if (bytes.empty()) {
            ++counts.outside;
            return true;
        }
        if (IsPadding(bytes[0])) {
            ++counts.padding;
            return true;
        }
        ZydisDecodedInstruction instruction;
        ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT];
        if (ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, bytes.data(), static_cast<ZyanUSize>(bytes.size()), &instruction, operands))) {
            ++counts.undecodable;
            return true;
        }
        return false;
    };
    const auto kind = [&](const std::vector<std::uint64_t>& labels, std::uint64_t target) {
        if (std::binary_search(labels.begin(), labels.end(), target)) return Kind::Label;
        const auto* owner = Covering(functions, target);
        if (owner != nullptr) {
            if (owner->address == target) return Kind::Entry;
            if (IsImportThunk(image, decoder, target)) {
                ++counts.plt;
                return Kind::Exempt;
            }
            if (InteriorTarget(image, decoder, *owner, target)) return Kind::Inside;
            return Kind::Misaligned;
        }
        if (inert(target)) return Kind::Exempt;
        if (!SeedPointers() || !SeedPrologues() || !SeedEntries()) {
            ++counts.partial;
            return Kind::Exempt;
        }
        return Kind::Uncovered;
    };
    const auto record = [&](std::array<std::size_t, 3>& tally, Kind state, std::uint64_t where, std::uint64_t target, const char* how) {
        if (state == Kind::Inside) {
            ++tally[0];
            note(std::format("a {} at {:#x} transfers to {:#x} inside another function", how, where, target));
        } else if (state == Kind::Misaligned) {
            ++tally[1];
            note(std::format("a {} at {:#x} transfers to {:#x}, which is not an instruction start", how, where, target));
        } else if (state == Kind::Uncovered) {
            ++tally[2];
            note(std::format("a {} at {:#x} transfers to {:#x}, where no translated function starts", how, where, target));
        }
    };
    for (const auto& function : functions) {
        if (function.size == 0) continue;
        const auto decoded = ScanRange(image, decoder, function.address, function.address + function.size);
        std::vector<std::uint64_t> labels;
        labels.reserve(decoded.size());
        for (const auto& item : decoded) labels.push_back(item.address);
        for (std::size_t index = 0; index < decoded.size(); ++index) {
            const auto& item = decoded[index];
            std::uint64_t target = 0;
            if (DirectTarget(item.instruction, item.operands[0], item.address, target) && ExecutableSegmentEnd(image, target) != 0) record(counts.direct, kind(labels, target), item.address, target, "transfer");
            if (item.instruction.mnemonic != ZYDIS_MNEMONIC_JMP || item.operands[0].type != ZYDIS_OPERAND_TYPE_REGISTER) continue;
            const auto entries = JumpTableEntries(image, decoded, index, labels, functions);
            if (entries.empty()) continue;
            ++counts.tables;
            counts.entries += entries.size();
            for (const auto entry : entries) record(counts.table, kind(labels, entry), item.address, entry, "jump-table entry");
        }
    }
    const bool pointers = SeedPointers() && SeedPrologues() && SeedEntries();
    const auto pointer = [&](std::uint64_t target) {
        const auto* owner = Covering(functions, target);
        if (isEntry(target) || (owner == nullptr ? inert(target) : !InteriorTarget(image, decoder, *owner, target))) {
            if (!isEntry(target)) ++counts.data;
            return false;
        }
        return true;
    };
    const auto [table, bytes] = image.Relocations();
    const auto relocations = image.Bytes(table, bytes);
    for (std::size_t offset = 0; pointers && offset + 24 <= relocations.size(); offset += 24) {
        std::uint64_t info = 0;
        std::int64_t addend = 0;
        std::memcpy(&info, relocations.data() + offset + 8, 8);
        std::memcpy(&addend, relocations.data() + offset + 16, 8);
        if (info != 8 || !image.IsExecutable(static_cast<std::uint64_t>(addend))) continue;
        ++counts.relative;
        if (pointer(static_cast<std::uint64_t>(addend))) {
            ++counts.relativeBad;
            note(std::format("a relative relocation points to {:#x}, where no translated function starts", static_cast<std::uint64_t>(addend)));
        }
    }
    for (const auto& frame : image.UnwindFunctions()) {
        ++counts.unwind;
        std::uint64_t cursor = frame.address;
        while (cursor < frame.address + frame.size) {
            const auto* part = Covering(functions, cursor);
            if (part == nullptr || part->address != cursor || part->size == 0) break;
            cursor = part->address + part->size;
        }
        if (isEntry(frame.address) && cursor == frame.address + frame.size) continue;
        ++counts.unwindBad;
        note(std::format("the unwind frame [{:#x}, {:#x}) does not start a translated function or ends inside one", frame.address, frame.address + frame.size));
    }
    if (pointers && !HasRelativeRelocations(image)) {
        for (const auto& segment : image.Segments()) {
            if (segment.executable) continue;
            const auto data = image.Bytes(segment.address, segment.size);
            for (std::size_t offset = 0; offset + 8 <= data.size(); offset += 8) {
                std::uint64_t value = 0;
                std::memcpy(&value, data.data() + offset, 8);
                if (!image.IsExecutable(value)) continue;
                ++counts.rawPointers;
                if (!pointer(value)) continue;
                ++counts.rawBad;
                note(std::format("the data qword at {:#x} points to {:#x}, where no translated function starts", segment.address + offset, value));
            }
        }
    }
    std::size_t gapFunctions = 0;
    std::size_t gapUndecodable = 0;
    std::uint64_t gapHead = 0;
    if (SeedPointers() && SeedPrologues() && SeedEntries()) {
        const auto gaps = ExamineGaps(image, decoder, functions);
        gapFunctions = gaps.functions;
        gapUndecodable = gaps.undecodable + gaps.data;
        gapHead = gaps.head;
        counts.gapBytes = gaps.bytes;
        for (const auto& [start, end] : gaps.added) note(std::format("the code gap [{:#x}, {:#x}) is not translated", start, end));
        for (const auto start : gaps.bad) StatisticsLine(std::format("rx-stats: gap-undecodable address={:#x}\n", start));
    }
    if (stats) {
        StatisticsLine(std::format("rx-stats: invariants exempt plt={} padding={} undecodable={} outside-segment={} relative-image={} raw-pointers={} checked relative={} data-pointers={} unwind={} jumptables={} entries={} direct-inside={} direct-misaligned={} direct-uncovered={} table-inside={} table-misaligned={} table-uncovered={} gap-functions={} gap-bytes={} gap-undecodable-or-data={} segment-head-not-examined-bytes={} uncovered-outside-full-seeding={}\n",
                                   counts.plt, counts.padding, counts.undecodable, counts.outside, HasRelativeRelocations(image) ? 1 : 0, counts.rawPointers, counts.relative, counts.data, counts.unwind, counts.tables,
                                   counts.entries, counts.direct[0], counts.direct[1], counts.direct[2], counts.table[0], counts.table[1], counts.table[2], gapFunctions, counts.gapBytes, gapUndecodable, gapHead, counts.partial));
    }
    const auto bad = counts.direct[0] + counts.direct[1] + counts.direct[2] + counts.table[0] + counts.table[1] + counts.table[2] + counts.relativeBad + counts.unwindBad + counts.rawBad + gapFunctions;
    if (bad == 0) return;
    std::string text;
    for (const auto& example : examples) text += "; " + example;
    throw std::runtime_error(std::format("rx: direct transfers: {} into the body of another function, {} to a location that is not an instruction start, {} to code no translated function starts at; "
                                         "jump-table entries: {} / {} / {}; relative relocations to a non-entry: {}; unwind frames not matching a function: {}; raw pointers to a non-entry: {}; "
                                         "code gaps without a function: {} (undecodable gaps listed but exempt: {})",
                                         counts.direct[0], counts.direct[1], counts.direct[2], counts.table[0], counts.table[1], counts.table[2], counts.relativeBad, counts.unwindBad, counts.rawBad,
                                         gapFunctions, gapUndecodable, text));
}

std::vector<ImageSymbol> DiscoverFunctions(const ElfImage& image, std::vector<ImageSymbol> functions, const TranslationProgress& progress) {
    const auto started = StatisticsClock();
    const bool stats = StatisticsEnabled();
    StatisticsArm();
    auto& sources = StatisticsSources();
    sources.clear();
    std::sort(functions.begin(), functions.end(), [](const ImageSymbol& left, const ImageSymbol& right) { return left.address < right.address; });
    if (stats) {
        for (const auto& function : functions) sources[function.address] = FunctionSource::Table;
        const auto shape = Shape(functions);
        StatisticsLine(std::format("rx-stats: discover start functions={} bytes={} largest=0x{:x}@0x{:x} over1MiB={} over64KiB={}\n", functions.size(), shape.bytes,
                                   shape.largest, shape.largestAddress, shape.overOneMebibyte, shape.overMaximumPiece));
    }
    const auto covering = [&](std::uint64_t address) -> const ImageSymbol* { return Covering(functions, address); };
    const auto covered = [&](std::uint64_t address) { return covering(address) != nullptr; };
    const auto segmentEnd = [&](std::uint64_t address) {
        for (const auto& segment : image.Segments()) {
            if (segment.executable && address >= segment.address && address - segment.address < segment.size) return segment.address + segment.size;
        }
        return std::uint64_t{0};
    };
    ZydisDecoder decoder;
    ZydisDecoderInit(&decoder, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64);
    std::vector<ImageSymbol> pending = functions;
    std::set<std::uint64_t> seeds;
    std::set<std::uint64_t> calledInside;
    std::set<std::uint64_t> called;
    const bool seeding = SeedPointers() || SeedPrologues() || SeedEntries();
    const std::uint64_t splitLimit = seeding ? MaximumPieceBytes : OversizedFunctionBytes;
    std::size_t scannedFunctions = 0;
    std::uint64_t scannedInstructions = 0;
    std::size_t seedRound = DiscoveryRounds;
    bool seeded = !seeding;
    std::size_t seedPasses = 0;
    bool changedSinceSeed = false;
    std::size_t boundedSeeds = 0;
    std::uint64_t boundedBytes = 0;
    for (std::size_t round = 0;; ++round) {
        std::size_t pass = 0;
        while (!pending.empty()) {
            std::vector<std::uint64_t> found;
            const std::size_t scanned = pending.size();
            for (const auto& function : pending) {
                const auto bytes = image.Bytes(function.address, function.size);
                ZydisDecodedInstruction instruction;
                ZydisDecodedOperand operands[ZYDIS_MAX_OPERAND_COUNT];
                for (std::uint64_t offset = 0; offset < bytes.size();) {
                    if (ZYAN_FAILED(ZydisDecoderDecodeFull(&decoder, bytes.data() + offset, bytes.size() - offset, &instruction, operands))) break;
                    const std::uint64_t address = function.address + offset;
                    offset += instruction.length;
                    ++scannedInstructions;
                    const bool transfer = instruction.meta.category == ZYDIS_CATEGORY_CALL || instruction.meta.category == ZYDIS_CATEGORY_UNCOND_BR ||
                                          instruction.meta.category == ZYDIS_CATEGORY_COND_BR;
                    if (!transfer || operands[0].type != ZYDIS_OPERAND_TYPE_IMMEDIATE) continue;
                    std::uint64_t target = 0;
                    if (ZYAN_FAILED(ZydisCalcAbsoluteAddress(&instruction, &operands[0], address, &target))) continue;
                    if (segmentEnd(target) == 0) continue;
                    if (instruction.meta.category == ZYDIS_CATEGORY_CALL) called.insert(target);
                    if (const auto* owner = covering(target)) {
                        if (owner->size > splitLimit && instruction.meta.category == ZYDIS_CATEGORY_CALL) seeds.insert(target);
                        if (SeedEntries() && instruction.meta.category == ZYDIS_CATEGORY_CALL && target != owner->address) calledInside.insert(target);
                        continue;
                    }
                    const auto head = image.Bytes(target, std::min<std::uint64_t>(ZYDIS_MAX_INSTRUCTION_LENGTH, segmentEnd(target) - target));
                    ZydisDecodedInstruction first;
                    ZydisDecodedOperand firstOperands[ZYDIS_MAX_OPERAND_COUNT];
                    const bool stub = ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder, head.data(), head.size(), &first, firstOperands)) &&
                                      first.mnemonic == ZYDIS_MNEMONIC_JMP && firstOperands[0].type == ZYDIS_OPERAND_TYPE_MEMORY &&
                                      firstOperands[0].mem.base == ZYDIS_REGISTER_RIP;
                    if (!stub) found.push_back(target);
                }
                if (++scannedFunctions % 1024 == 0 && progress)
                    progress(std::format("function discovery scanned {} functions and {} instructions", scannedFunctions, scannedInstructions));
            }
            std::sort(found.begin(), found.end());
            found.erase(std::unique(found.begin(), found.end()), found.end());
            pending.clear();
            for (std::size_t index = 0; index < found.size(); ++index) {
                const std::uint64_t start = found[index];
                if (covered(start)) continue;
                const auto next = std::upper_bound(functions.begin(), functions.end(), start, [](std::uint64_t value, const ImageSymbol& symbol) { return value < symbol.address; });
                std::uint64_t end = next == functions.end() ? segmentEnd(start) : std::min(next->address, segmentEnd(start));
                if (SeedEntries() && index + 1 < found.size()) end = std::min(end, found[index + 1]);
                char name[32];
                std::snprintf(name, sizeof(name), "sub_%llx", static_cast<unsigned long long>(start));
                const ImageSymbol symbol{name, start, end - start};
                functions.insert(next, symbol);
                sources[start] = FunctionSource::Call;
                pending.push_back(symbol);
            }
            if (stats) {
                const auto shape = Shape(functions);
                StatisticsLine(std::format("rx-stats: discover round={} pass={} scanned={} added={} functions={} bytes={} largest=0x{:x}@0x{:x} over1MiB={} over64KiB={} seeds={} elapsed_ms={}\n",
                                           round, pass, scanned, found.size(), functions.size(), shape.bytes, shape.largest, shape.largestAddress, shape.overOneMebibyte,
                                           shape.overMaximumPiece, seeds.size(), StatisticsClock() - started));
                ++pass;
            }
        }
        if (round == seedRound) {
            if (seeded) break;
            if (++seedPasses > SeedPassLimit) break;
            if (SeedFunctions(image, functions, decoder, sources, pending, stats, started, calledInside, called) == 0) break;
            seeded = true;
            seedRound = round + DiscoveryRounds + 1;
            continue;
        }
        std::vector<ImageSymbol> split;
        split.reserve(functions.size());
        bool changed = false;
        for (auto function : functions) {
            const auto source = sources.find(function.address);
            const bool bounded = source != sources.end() && (source->second == FunctionSource::Pointer || source->second == FunctionSource::Prologue || source->second == FunctionSource::Entry ||
                                                              (source->second == FunctionSource::Call && SeedEntries()));
            if (seeding && bounded) {
                const auto bounded = SeededFunctionEnd(image, decoder, function) - function.address;
                if (bounded < function.size) {
                    ++boundedSeeds;
                    boundedBytes += function.size - bounded;
                    function.size = bounded;
                    changed = true;
                }
            }
            if (function.size <= splitLimit) {
                split.push_back(function);
                continue;
            }
            auto pieces = SplitOversized(image, function, decoder, seeds);
            if (pieces.size() == 1 && pieces.front().size == function.size) {
                split.push_back(function);
                continue;
            }
            changed = true;
            split.insert(split.end(), std::make_move_iterator(pieces.begin()), std::make_move_iterator(pieces.end()));
            if (stats) {
                for (const auto& piece : pieces) sources[piece.address] = piece.address == function.address ? sources[function.address] : FunctionSource::Piece;
            }
        }
        seeds.clear();
        if (!changed) {
            if (seeded && (!SeedEntries() || !changedSinceSeed)) break;
            if (++seedPasses > SeedPassLimit) break;
            changedSinceSeed = false;
            if (SeedFunctions(image, functions, decoder, sources, pending, stats, started, calledInside, called) == 0) break;
            seeded = true;
            seedRound = round + DiscoveryRounds + 1;
            continue;
        }
        changedSinceSeed = true;
        functions = std::move(split);
        pending = functions;
    }
    const auto repair = std::getenv("RX_NO_TAIL_REPAIR") == nullptr ? RepairFunctionTails(image, functions, sources, decoder, stats) : TailRepair{};
    if (stats) {
        StatisticsLine(std::format("rx-stats: tail-repair removed={} restored={} tails={} call_targets={} cuts={} steps={} gaps={} gap_padding={} gap_undecodable={} jumptables={} table_entries={} elapsed_ms={}\n",
                                    repair.removed, repair.restored, repair.tails, repair.targets, repair.cuts, repair.steps, repair.gaps, repair.padding, repair.undecodable, repair.tables,
                                    repair.entries, StatisticsClock() - started));
        std::map<std::string, std::size_t> bySource;
        for (const auto& function : functions) {
            const auto source = sources.find(function.address);
            ++bySource[source == sources.end() ? "piece" : SourceName(source->second)];
        }
        std::string summary;
        for (const auto& [name, count] : bySource) summary += std::format(" {}={}", name, count);
        StatisticsLine(std::format("rx-stats: sources functions={}{}\n", functions.size(), summary));
        StatisticsLine(std::format("rx-stats: seed-bounds bounded={} dropped_bytes={}\n", boundedSeeds, boundedBytes));
        StatisticsLine(StatisticsSnapshot(functions, "discover-done", 0, StatisticsClock() - started));
        StatisticsTable(std::string("--- rx-stats top 20 functions (interrupted) ---\n  rank address bytes source name\n") + StatisticsTop(functions, 20));
        for (const auto& function : functions) {
            const auto source = sources.find(function.address);
            StatisticsLine(std::format("rx-stats: function address=0x{:x} bytes={} source={}\n", function.address, function.size,
                                       source == sources.end() ? "piece" : SourceName(source->second)));
        }
    }
    CheckTailInvariants(image, functions, sources, decoder);
    CheckStaticTargets(image, functions, decoder, stats);
    return functions;
}

std::vector<ImageSymbol> DiscoverEntries(const ElfImage& image, const std::vector<ImageSymbol>& functions,
                                         const std::vector<std::uint64_t>& pointers, const TranslationProgress& progress) {
    const EntryScanner scanner(image);
    const auto starts = FunctionStarts(functions);
    const auto known = [&](std::uint64_t address) { return std::binary_search(starts.begin(), starts.end(), address); };
    std::set<std::uint64_t> seen;
    std::vector<ImageSymbol> entries;
    std::vector<ImageSymbol> pending;
    const auto add = [&](std::uint64_t address) {
        if (!image.IsExecutable(address) || known(address) || seen.contains(address)) return;
        seen.insert(address);
        std::uint64_t limit = 0;
        for (const auto& segment : image.Segments())
            if (segment.executable && address >= segment.address && address - segment.address < segment.size) limit = segment.address + segment.size;
        const auto next = std::upper_bound(starts.begin(), starts.end(), address);
        if (next != starts.end()) limit = std::min(limit, *next);
        pending.push_back({std::format("sub_{:x}", address), address, scanner.Extent(address, limit)});
    };
    const auto addTransfer = [&](std::uint64_t address) {
        if (image.IsExecutable(address) && !known(address) && !seen.contains(address) && scanner.LooksLikeCode(address) && !scanner.IsImportStub(address))
            add(address);
    };
    const auto addPointer = [&](std::uint64_t address) {
        if (image.IsExecutable(address) && !known(address) && !seen.contains(address) && FunctionCovering(image.Functions(), address) == nullptr &&
            scanner.LooksLikeCode(address))
            add(address);
    };
    for (const std::uint64_t pointer : pointers) addPointer(pointer);
    std::size_t scanned = 0;
    for (const auto& function : functions) {
        scanner.Scan(function, addTransfer, addPointer);
        if (progress && ++scanned % 16384 == 0) progress(std::format("entry discovery scanned {}/{} functions", scanned, functions.size()));
    }
    while (!pending.empty()) {
        const auto batch = std::move(pending);
        pending.clear();
        for (const auto& entry : batch) scanner.Scan(entry, addTransfer, addPointer);
        entries.insert(entries.end(), batch.begin(), batch.end());
    }
    std::sort(entries.begin(), entries.end(), [](const ImageSymbol& left, const ImageSymbol& right) { return left.address < right.address; });
    return entries;
}

SplitTranslation TranslateSplit(const ElfImage& image, const std::vector<ImageSymbol>& functions, std::size_t parts, const JumpImports& jumps) {
    if (parts == 0) throw std::runtime_error("a split translation needs at least one part");
    SplitTranslation output;
    const auto starts = FunctionStarts(functions);
    std::vector<std::string> definitions;
    definitions.reserve(functions.size());
    std::size_t total = 0;
    for (const auto& function : functions) {
        std::ostringstream definition;
        FunctionEmitter emitter(image, starts, function, output.report, jumps, definition);
        emitter.Emit("");
        definitions.push_back(definition.str());
        total += definitions.back().size();
        output.report.largestFunctionSourceBytes = std::max(output.report.largestFunctionSourceBytes, definitions.back().size());
        ++output.report.functions;
    }

    std::ostringstream header;
    header << "#pragma once\n\n#include \"rx/Vector.hpp\"\n#include \"rx/Jumps.hpp\"\n#include \"rx/X87.hpp\"\n\n";
    header << "extern \"C\" std::uint64_t rx_module_base;\n\n";
    header << "#pragma GCC visibility push(hidden)\n";
    header << "namespace rx_guest {\n\n";
    for (const auto& function : functions) header << "void " << FunctionName(function.address) << "(rx::GuestContext* ctx);\n";
    header << "\n}\n";
    header << "#pragma GCC visibility pop\n";
    output.files.push_back({"Module.hpp", header.str()});

    std::ostringstream module;
    module << "#include \"Module.hpp\"\n\n";
    module << "extern \"C\" std::uint64_t rx_module_base = 0;\n\n";
    WriteLookupSource(module, functions, "rx_guest::");
    output.files.push_back({"Module.cpp", module.str()});

    std::vector<std::ostringstream> sources(parts);
    for (auto& source : sources) source << "#include \"Module.hpp\"\n\nnamespace rx_guest {\n\n";
    std::size_t part = 0;
    std::size_t inPart = 0;
    std::size_t remaining = total;
    std::size_t budget = total / parts;
    for (auto& definition : definitions) {
        if (inPart != 0 && inPart + definition.size() / 2 > budget && part + 1 < parts) {
            ++part;
            inPart = 0;
            budget = remaining / (parts - part);
        }
        sources[part] << definition;
        inPart += definition.size();
        remaining -= definition.size();
        std::string().swap(definition);
    }
    for (std::size_t index = 0; index < parts; ++index) {
        sources[index] << "}\n";
        output.files.push_back({PartName(index), sources[index].str()});
    }
    for (const auto& file : output.files) {
        output.report.generatedSourceBytes += file.source.size();
        output.report.largestCompilationUnitBytes = std::max(output.report.largestCompilationUnitBytes, file.source.size());
    }
    return output;
}

namespace {

class CountingBuffer final : public std::streambuf {
public:
    std::size_t Count() const { return count_; }

protected:
    std::streamsize xsputn(const char*, std::streamsize count) override {
        if (count < 0 || static_cast<std::uintmax_t>(count) > std::numeric_limits<std::size_t>::max() - count_)
            throw std::length_error("generated translation source exceeds addressable size");
        count_ += static_cast<std::size_t>(count);
        return count;
    }

    int_type overflow(int_type character) override {
        if (traits_type::eq_int_type(character, traits_type::eof())) return traits_type::not_eof(character);
        if (count_ == std::numeric_limits<std::size_t>::max()) throw std::length_error("generated translation source exceeds addressable size");
        ++count_;
        return character;
    }

private:
    std::size_t count_ = 0;
};

void CheckStream(const std::ofstream& stream, const std::filesystem::path& path) {
    if (!stream) throw std::runtime_error("cannot write translated source " + path.filename().string());
}

std::size_t FileSize(const std::filesystem::path& path) {
    const auto fileBytes = rx::CheckedSizeToUint64(std::filesystem::file_size(path), "generated translation file size");
    if (fileBytes > std::numeric_limits<std::size_t>::max()) throw std::length_error("generated translation file exceeds addressable size");
    return static_cast<std::size_t>(fileBytes);
}

void AddSourceBytes(std::size_t bytes, std::size_t& total) {
    if (bytes > std::numeric_limits<std::size_t>::max() - total) throw std::length_error("generated translation source exceeds addressable size");
    total += bytes;
}

}

TranslationReport TranslateSplitToDirectory(const ElfImage& image, const std::vector<ImageSymbol>& functions, std::size_t parts,
                                            const JumpImports& jumps, const std::filesystem::path& directory,
                                            const TranslationProgress& progress, std::size_t targetPartBytes, const TranslationTarget& target) {
    if (parts == 0) throw std::runtime_error("a split translation needs at least one part");
    const auto starts = FunctionStarts(functions);
    const bool localDeclarations = targetPartBytes && functions.size() >= 4096;
    std::vector<std::size_t> functionSizes;
    std::vector<std::size_t> sourceSizes;
    sourceSizes.reserve(functions.size());
    functionSizes.reserve(functions.size());
    TranslationReport report;
    std::size_t total = 0;
    const auto checkpoint = [&](std::string_view operation, std::size_t done) {
        if (progress && (done == functions.size() || done % 1024 == 0)) {
            progress(std::string(operation) + " " + std::to_string(done) + "/" + std::to_string(functions.size()));
        }
    };
    for (std::size_t index = 0; index < functions.size(); ++index) {
        CountingBuffer buffer;
        std::ostream output(&buffer);
        FunctionEmitter emitter(image, starts, functions[index], report, jumps, output, target, &progress);
        const auto before = report.instructions;
        emitter.Emit("", localDeclarations);
        const auto bytes = buffer.Count();
        const auto cost = FunctionBudget(bytes, report.instructions - before, emitter.Labels(), targetPartBytes);
        AddSourceBytes(cost, total);
        functionSizes.push_back(cost);
        sourceSizes.push_back(bytes);
        report.largestFunctionSourceBytes = std::max(report.largestFunctionSourceBytes, bytes);
        ++report.functions;
        checkpoint("sized functions", index + 1);
    }
    parts = TranslationPartCount(functionSizes, targetPartBytes, parts);
    std::filesystem::create_directories(directory);
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        const auto name = entry.path().filename().string();
        if (name == "Module.hpp" || name == "Module.cpp" || IsNumberedSource(name, "Part") || IsNumberedSource(name, "Entries"))
            std::filesystem::remove(entry.path());
    }
    std::size_t moduleBytes = 0;
    {
        const auto path = directory / "Module.hpp";
        std::ofstream header(path, std::ios::binary | std::ios::trunc);
        if (!header) throw std::runtime_error("cannot create translated source Module.hpp");
        header << "#pragma once\n\n#include \"rx/Vector.hpp\"\n#include \"rx/Jumps.hpp\"\n#include \"rx/X87.hpp\"\n\n";
        header << "extern \"C\" std::uint64_t rx_module_base;\n\n";
        header << "#pragma GCC visibility push(hidden)\n";
        header << "namespace rx_guest {\n\n";
        for (const auto& function : functions) header << "void " << FunctionName(function.address) << "(rx::GuestContext* ctx);\n";
        header << "\n}\n";
        header << "#pragma GCC visibility pop\n";
        header.flush();
        CheckStream(header, path);
        header.close();
        CheckStream(header, path);
        const auto bytes = FileSize(path);
        AddSourceBytes(bytes, moduleBytes);
        report.largestCompilationUnitBytes = std::max(report.largestCompilationUnitBytes, bytes);
    }
    {
        const auto path = directory / "Module.cpp";
        std::ofstream module(path, std::ios::binary | std::ios::trunc);
        if (!module) throw std::runtime_error("cannot create translated source Module.cpp");
        module << "#include \"Module.hpp\"\n\n";
        module << "extern \"C\" std::uint64_t rx_module_base = 0;\n\n";
        WriteLookupSource(module, functions, "rx_guest::");
        module.flush();
        CheckStream(module, path);
        module.close();
        CheckStream(module, path);
        const auto bytes = FileSize(path);
        AddSourceBytes(bytes, moduleBytes);
        report.largestCompilationUnitBytes = std::max(report.largestCompilationUnitBytes, bytes);
    }
    std::size_t part = 0;
    std::size_t inPart = 0;
    std::size_t remaining = total;
    std::size_t budget = targetPartBytes ? targetPartBytes : total / parts;
    std::ofstream source;
    std::filesystem::path currentPath;
    const auto openPart = [&](std::size_t index, std::ofstream& output, std::filesystem::path& path) {
        path = directory / PartName(index);
        output.open(path, std::ios::binary | std::ios::trunc);
        if (!output) throw std::runtime_error("cannot create translated source " + path.filename().string());
        if (localDeclarations)
            output << "#include \"rx/Vector.hpp\"\n#include \"rx/Jumps.hpp\"\n#include \"rx/X87.hpp\"\n#pragma GCC visibility push(hidden)\nnamespace rx_guest {\n\n";
        else
            output << "#include \"Module.hpp\"\n\nnamespace rx_guest {\n\n";
    };
    const auto closePart = [&] {
        source << "}\n";
        if (localDeclarations) source << "#pragma GCC visibility pop\n";
        source.flush();
        CheckStream(source, currentPath);
        source.close();
        CheckStream(source, currentPath);
    };
    openPart(part, source, currentPath);
    TranslationReport emittedReport;
    for (std::size_t index = 0; index < functions.size(); ++index) {
        const auto bytes = functionSizes[index];
        if (bytes > std::numeric_limits<std::size_t>::max() - inPart) throw std::length_error("translation part size overflows");
        if (StartTranslationPart(inPart, bytes, budget, part, parts)) {
            closePart();
            const auto currentBytes = FileSize(currentPath);
            report.largestCompilationUnitBytes = std::max(report.largestCompilationUnitBytes, currentBytes);
            ++part;
            inPart = 0;
            budget = targetPartBytes ? targetPartBytes : remaining / (parts - part);
            openPart(part, source, currentPath);
        }
        FunctionEmitter emitter(image, starts, functions[index], emittedReport, jumps, source, target, &progress);
        const auto before = emittedReport.instructions;
        emitter.Emit("", localDeclarations);
        auto& complexity = report.partComplexity[PartName(part)];
        complexity.instructions += emittedReport.instructions - before;
        complexity.labels += emitter.Labels();
        complexity.largestFunction = std::max(complexity.largestFunction, sourceSizes[index]);
        ++emittedReport.functions;
        CheckStream(source, currentPath);
        inPart += bytes;
        remaining -= bytes;
        checkpoint("emitted functions", index + 1);
    }
    closePart();
    auto currentBytes = FileSize(currentPath);
    report.largestCompilationUnitBytes = std::max(report.largestCompilationUnitBytes, currentBytes);
    while (++part < parts) {
        openPart(part, source, currentPath);
        closePart();
        currentBytes = FileSize(currentPath);
        report.largestCompilationUnitBytes = std::max(report.largestCompilationUnitBytes, currentBytes);
    }
    if (report.functions != emittedReport.functions || report.instructions != emittedReport.instructions ||
        report.unsupportedInstructions != emittedReport.unsupportedInstructions || report.traps != emittedReport.traps ||
        report.unsupported != emittedReport.unsupported || report.movedAreaEnds != emittedReport.movedAreaEnds ||
        report.changedConstants != emittedReport.changedConstants)
        throw std::runtime_error("translation sizing and source emission passes produced different analysis results");
    report.generatedSourceBytes = moduleBytes;
    for (std::size_t index = 0; index < parts; ++index) {
        AddSourceBytes(FileSize(directory / PartName(index)), report.generatedSourceBytes);
    }
    return report;
}

TranslationReport TranslateEntriesToDirectory(const ElfImage& image, const std::vector<ImageSymbol>& functions,
                                              const std::vector<ImageSymbol>& entries, const JumpImports& jumps,
                                              const std::filesystem::path& directory, std::size_t targetFileBytes, const TranslationTarget& target) {
    TranslationReport report;
    const auto starts = FunctionStarts(functions);
    std::size_t next = 0;
    for (std::size_t index = 0; next < entries.size(); ++index) {
        const auto name = EntryFileName(index);
        const auto path = directory / name;
        std::ofstream source(path, std::ios::binary | std::ios::trunc);
        if (!source) throw std::runtime_error("cannot create translated source " + name);
        source << "#include \"rx/Vector.hpp\"\n#include \"rx/Jumps.hpp\"\n#include \"rx/X87.hpp\"\n#pragma GCC visibility push(hidden)\nnamespace rx_guest {\n\n";
        std::vector<ImageSymbol> written;
        std::size_t fileBytes = 0;
        auto& complexity = report.partComplexity[name];
        while (next < entries.size() && (written.empty() || targetFileBytes == 0 || fileBytes < targetFileBytes)) {
            std::ostringstream definition;
            FunctionEmitter emitter(image, starts, entries[next], report, jumps, definition, target);
            const auto before = report.instructions;
            emitter.Emit("", true);
            const auto text = definition.str();
            source << text;
            AddSourceBytes(text.size(), fileBytes);
            complexity.instructions += report.instructions - before;
            complexity.labels += emitter.Labels();
            complexity.largestFunction = std::max(complexity.largestFunction, text.size());
            report.largestFunctionSourceBytes = std::max(report.largestFunctionSourceBytes, text.size());
            written.push_back(entries[next]);
            ++report.functions;
            ++next;
        }
        source << "}\n#pragma GCC visibility pop\n\n";
        WriteLookupSource(source, written, "rx_guest::", EntryLookup);
        source.flush();
        CheckStream(source, path);
        source.close();
        CheckStream(source, path);
        const auto bytes = FileSize(path);
        AddSourceBytes(bytes, report.generatedSourceBytes);
        report.largestCompilationUnitBytes = std::max(report.largestCompilationUnitBytes, bytes);
    }
    return report;
}

TranslationOutput Translate(const ElfImage& image, const std::vector<ImageSymbol>& functions, const JumpImports& jumps,
                            const std::vector<ImageSymbol>& entries, const TranslationTarget& target) {
    TranslationOutput output;
    const auto starts = FunctionStarts(functions);
    std::ostringstream source;
    source << "#include \"rx/Vector.hpp\"\n#include \"rx/Jumps.hpp\"\n#include \"rx/X87.hpp\"\n\n";
    source << "extern \"C\" std::uint64_t rx_module_base = 0;\n\n";
    for (const auto& function : functions) source << "static void " << FunctionName(function.address) << "(rx::GuestContext* ctx);\n";
    source << "\n";
    for (const auto& function : functions) {
        FunctionEmitter emitter(image, starts, function, output.report, jumps, source, target);
        emitter.Emit();
        ++output.report.functions;
    }
    WriteLookupSource(source, functions, "");
    if (!entries.empty()) {
        source << "\n";
        for (const auto& entry : entries) {
            FunctionEmitter emitter(image, starts, entry, output.report, jumps, source, target);
            emitter.Emit();
            ++output.report.functions;
        }
        WriteLookupSource(source, entries, "", EntryLookup);
    }
    output.source = source.str();
    return output;
}

}
