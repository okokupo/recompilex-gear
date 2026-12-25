#ifndef CORE_RECOMPILER_INCLUDE_RX_X87_HPP
#define CORE_RECOMPILER_INCLUDE_RX_X87_HPP

#include "rx/GuestContext.hpp"
#include "rx/Std.hpp"

namespace rx {

struct X87Value {
    std::uint16_t signExp;
    std::uint64_t significand;
};

enum class X87Operation : std::uint8_t { Add, Sub, Mul, Div };

namespace x87detail {

using u128 = unsigned __int128;

constexpr std::uint16_t InvalidFlag = 0x0001;
constexpr std::uint16_t DenormalFlag = 0x0002;
constexpr std::uint16_t ZeroFlag = 0x0004;
constexpr std::uint16_t OverflowFlag = 0x0008;
constexpr std::uint16_t UnderflowFlag = 0x0010;
constexpr std::uint16_t PrecisionFlag = 0x0020;
constexpr std::uint16_t StackFaultFlag = 0x0040;
constexpr std::uint16_t Condition0 = 0x0100;
constexpr std::uint16_t Condition1 = 0x0200;
constexpr std::uint16_t Condition2 = 0x0400;
constexpr std::uint16_t TopMask = 0x3800;
constexpr std::uint16_t Condition3 = 0x4000;

enum class Kind : std::uint8_t { Finite, Infinity, QuietNaN, SignalingNaN, Unsupported };

struct Parts {
    Kind kind = Kind::Finite;
    bool sign = false;
    bool zero = false;
    bool denormal = false;
    int exponent = 0;
    std::uint64_t significand = 0;
};

inline unsigned LeadingZero(u128 value) {
    const std::uint64_t high = static_cast<std::uint64_t>(value >> 64);
    const std::uint64_t low = static_cast<std::uint64_t>(value);
    if (high != 0) return static_cast<unsigned>(__builtin_clzll(high));
    if (low != 0) return 64 + static_cast<unsigned>(__builtin_clzll(low));
    return 128;
}

inline u128 ShiftRightJam(u128 value, int shift) {
    if (shift <= 0) return value << static_cast<unsigned>(-shift);
    if (shift >= 128) return value != 0 ? 1 : 0;
    return (value >> static_cast<unsigned>(shift)) | ((value & ((u128(1) << static_cast<unsigned>(shift)) - 1)) != 0 ? 1 : 0);
}

inline X87Value Load(const std::uint8_t* bytes) {
    X87Value value;
    std::memcpy(&value.significand, bytes, 8);
    std::memcpy(&value.signExp, bytes + 8, 2);
    return value;
}

inline void Save(std::uint8_t* bytes, const X87Value& value) {
    std::memset(bytes, 0, 16);
    std::memcpy(bytes, &value.significand, 8);
    std::memcpy(bytes + 8, &value.signExp, 2);
}

inline Parts Classify(const X87Value& value) {
    Parts parts;
    parts.sign = (value.signExp >> 15) != 0;
    const unsigned field = value.signExp & 0x7FFF;
    const bool integerBit = (value.significand >> 63) != 0;
    if (field == 0x7FFF) {
        if (!integerBit) {
            parts.kind = Kind::Unsupported;
        } else if ((value.significand << 1) == 0) {
            parts.kind = Kind::Infinity;
        } else {
            parts.kind = (value.significand >> 62) & 1 ? Kind::QuietNaN : Kind::SignalingNaN;
        }
        return parts;
    }
    if (field == 0) {
        if (value.significand == 0) {
            parts.zero = true;
            return parts;
        }
        parts.denormal = true;
        const unsigned shift = __builtin_clzll(value.significand);
        parts.significand = value.significand << shift;
        parts.exponent = (integerBit ? -16383 : -16382) - static_cast<int>(shift);
        return parts;
    }
    if (!integerBit) {
        parts.kind = Kind::Unsupported;
        return parts;
    }
    parts.significand = value.significand;
    parts.exponent = static_cast<int>(field) - 16383;
    return parts;
}

inline X87Value Make(bool sign, unsigned field, std::uint64_t significand) {
    return {static_cast<std::uint16_t>((sign ? 0x8000u : 0u) | field), significand};
}

inline X87Value Infinity(bool sign) {
    return Make(sign, 0x7FFF, 1ull << 63);
}

inline X87Value Quiet(const X87Value& value) {
    return Make((value.signExp >> 15) != 0, value.signExp & 0x7FFF, value.significand | (1ull << 62) | (1ull << 63));
}

inline X87Value Indefinite() {
    return Make(true, 0x7FFF, 0xC000000000000000ull);
}

inline bool RoundIncrement(unsigned mode, bool sign, std::uint64_t kept, unsigned roundBits) {
    if (mode == 0) return roundBits > 4 || (roundBits == 4 && (kept & 1) != 0);
    if (mode == 1) return sign && roundBits != 0;
    if (mode == 2) return !sign && roundBits != 0;
    return false;
}

struct Rounded {
    std::uint64_t significand = 0;
    int field = 0;
    int bits = 64;
    bool infinite = false;
};

inline Rounded Round(GuestContext* context, bool sign, int exponent, u128 magnitude, int precision, int bias, int maxField) {
    const unsigned mode = (context->x87Control >> 10) & 3;
    const int lead = 127 - static_cast<int>(LeadingZero(magnitude));
    int field = lead + exponent + bias;
    int lowest = lead - precision + 1;
    if (lowest + exponent + bias < 2 - precision) lowest = (2 - precision) - bias - exponent;
    const int count = lead - lowest + 1;
    const u128 shifted = ShiftRightJam(magnitude, lowest - 3);
    const unsigned roundBits = static_cast<unsigned>(shifted) & 7;
    const bool increment = RoundIncrement(mode, sign, static_cast<std::uint64_t>(shifted >> 3), roundBits);
    const u128 carried = (shifted >> 3) + (increment ? 1 : 0);
    int bits = count;
    if (count > 0 && (carried >> count) != 0) {
        if (count == precision) {
            field++;
        } else if (count == precision - 1) {
            field++;
            bits = precision;
        }
    }
    std::uint16_t status = static_cast<std::uint16_t>((context->x87Status & ~Condition1) | (increment ? Condition1 : 0) | (roundBits != 0 ? PrecisionFlag : 0));
    if (roundBits != 0 && field < 1) {
        const u128 unbounded = ShiftRightJam(magnitude, (lead - precision + 1) - 3);
        const u128 roundedKept = (unbounded >> 3) + (RoundIncrement(mode, sign, static_cast<std::uint64_t>(unbounded >> 3), static_cast<unsigned>(unbounded) & 7) ? 1 : 0);
        if (field + ((roundedKept >> precision) != 0 ? 1 : 0) < 1) status |= UnderflowFlag;
    }
    Rounded rounded;
    rounded.bits = bits;
    if (count == precision && (carried >> count) != 0) rounded.significand = static_cast<std::uint64_t>(carried >> 1);
    else rounded.significand = static_cast<std::uint64_t>(carried);
    if (rounded.significand == 0 || field < 1) {
        context->x87Status = status;
        return rounded;
    }
    rounded.field = field;
    if (field >= maxField) {
        const bool toInfinity = mode == 0 || (mode == 2 && !sign) || (mode == 1 && sign);
        status = static_cast<std::uint16_t>((status & ~Condition1) | OverflowFlag | PrecisionFlag | (toInfinity ? Condition1 : 0));
        rounded.infinite = toInfinity;
        rounded.field = toInfinity ? maxField : maxField - 1;
        rounded.significand = toInfinity ? (1ull << (precision - 1)) : (precision >= 64 ? ~0ull : (1ull << precision) - 1);
    } else if (bits < precision) {
        rounded.significand <<= static_cast<unsigned>(precision - bits);
    }
    rounded.bits = precision;
    context->x87Status = status;
    return rounded;
}

constexpr int Precision = 64;

inline X87Value Extended(bool sign, const Rounded& rounded) {
    if (rounded.infinite) return Infinity(sign);
    if (rounded.field == 0) return Make(sign, 0, rounded.significand);
    return Make(sign, static_cast<unsigned>(rounded.field), rounded.significand << (64 - rounded.bits));
}

inline void NoteDenormal(GuestContext* context, const Parts& parts) {
    if (parts.denormal) context->x87Status |= DenormalFlag;
}

inline bool IsNaN(const Parts& parts) {
    return parts.kind == Kind::QuietNaN || parts.kind == Kind::SignalingNaN || parts.kind == Kind::Unsupported;
}

inline bool Special(GuestContext* context, const X87Value& first, const Parts& a, const X87Value& second, const Parts& b, X87Operation operation,
                    X87Value& result) {
    if (IsNaN(a) || IsNaN(b)) {
        context->x87Status &= ~Condition1;
        if (a.kind == Kind::SignalingNaN || b.kind == Kind::SignalingNaN) context->x87Status |= InvalidFlag;
        if (a.kind == Kind::Unsupported || b.kind == Kind::Unsupported) {
            context->x87Status |= InvalidFlag;
            result = Indefinite();
            return true;
        }

        const X87Value* chosen = IsNaN(a) ? &first : &second;
        const bool secondLarger = second.significand > first.significand || (second.significand == first.significand && second.signExp < first.signExp);
        if (IsNaN(a) && IsNaN(b) && ((a.kind == Kind::QuietNaN) != (b.kind == Kind::QuietNaN) ? b.kind == Kind::QuietNaN : secondLarger)) {
            chosen = &second;
        }
        result = Quiet(*chosen);
        return true;
    }
    const std::uint16_t denormalBefore = static_cast<std::uint16_t>(context->x87Status & DenormalFlag);
    NoteDenormal(context, a);
    NoteDenormal(context, b);
    context->x87Status &= ~Condition1;
    const bool sign = a.sign ^ b.sign;
    if (operation == X87Operation::Mul) {
        if (a.kind == Kind::Infinity || b.kind == Kind::Infinity) {
            if (a.zero || b.zero) {
                context->x87Status |= InvalidFlag;
                context->x87Status &= ~Condition1;
                result = Indefinite();
            } else {
                result = Infinity(sign);
            }
            return true;
        }
        if (a.zero || b.zero) {
            NoteDenormal(context, a);
            NoteDenormal(context, b);
            context->x87Status &= ~Condition1;
            result = Make(sign, 0, 0);
            return true;
        }
        return false;
    }
    if (operation == X87Operation::Div) {
        if (a.kind == Kind::Infinity || b.kind == Kind::Infinity) {
            if (a.kind == Kind::Infinity && b.kind == Kind::Infinity) {
                context->x87Status |= InvalidFlag;
                context->x87Status &= ~Condition1;
                result = Indefinite();
            } else {
                context->x87Status &= ~Condition1;
                result = a.kind == Kind::Infinity ? Infinity(sign) : Make(sign, 0, 0);
            }
            return true;
        }
        if (b.zero) {
            context->x87Status = static_cast<std::uint16_t>((context->x87Status & ~(Condition1 | DenormalFlag)) | denormalBefore);
            if (a.zero) {
                context->x87Status |= InvalidFlag;
                result = Indefinite();
            } else {
                context->x87Status |= ZeroFlag;
                result = Infinity(sign);
            }
            return true;
        }
        if (a.zero) {
            NoteDenormal(context, b);
            context->x87Status &= ~Condition1;
            result = Make(sign, 0, 0);
            return true;
        }
        return false;
    }
    const bool subtract = operation == X87Operation::Sub;
    const bool rightSign = b.sign ^ subtract;
    if (a.kind == Kind::Infinity || b.kind == Kind::Infinity) {
        if (a.kind == Kind::Infinity && b.kind == Kind::Infinity && a.sign != rightSign) {
            context->x87Status |= InvalidFlag;
            context->x87Status &= ~Condition1;
            result = Indefinite();
        } else {
            result = a.kind == Kind::Infinity ? Infinity(a.sign) : Infinity(rightSign);
        }
        return true;
    }
    if (a.zero && b.zero) {
        context->x87Status &= ~Condition1;
        result = Make(a.sign == rightSign ? a.sign : ((context->x87Control >> 10) & 3) == 1, 0, 0);
        return true;
    }
    if (a.zero || b.zero) {
        const Parts& source = a.zero ? b : a;
        NoteDenormal(context, source);
        context->x87Status &= ~Condition1;
        result = a.zero ? Make(rightSign, second.signExp & 0x7FFF, second.significand) : first;
        return true;
    }
    return false;
}

inline X87Value Compute(GuestContext* context, X87Operation operation, const X87Value& first, const X87Value& second) {
    const Parts a = Classify(first);
    const Parts b = Classify(second);
    X87Value result;
    if (Special(context, first, a, second, b, operation, result)) return result;
    NoteDenormal(context, a);
    NoteDenormal(context, b);
    const int precision = Precision;
    if (operation == X87Operation::Mul) {
        const u128 product = u128(a.significand) * u128(b.significand);
        return Extended(a.sign ^ b.sign, Round(context, a.sign ^ b.sign, a.exponent + b.exponent - 126, product, precision, 16383, 0x7FFF));
    }
    if (operation == X87Operation::Div) {
        const int shift = a.significand >= b.significand ? 62 : 63;
        const u128 numerator = u128(a.significand) << static_cast<unsigned>(shift);
        const u128 quotient = numerator / b.significand;
        const u128 remainder = numerator - quotient * b.significand;
        const u128 fraction = (remainder << 3) / b.significand;
        const u128 magnitude = (quotient << 3) | fraction | ((remainder << 3) - fraction * b.significand != 0 ? 1 : 0);
        return Extended(a.sign ^ b.sign, Round(context, a.sign ^ b.sign, a.exponent - b.exponent - shift - 3, magnitude, precision, 16383, 0x7FFF));
    }
    const bool subtract = operation == X87Operation::Sub;
    const bool sameSign = a.sign == (b.sign ^ subtract);
    Parts left = a;
    Parts right = b;
    right.sign ^= subtract;
    if (left.exponent < right.exponent || (left.exponent == right.exponent && !sameSign && left.significand < right.significand)) {
        const Parts swap = left;
        left = right;
        right = swap;
    }
    const int difference = left.exponent - right.exponent;
    if (!sameSign && difference == 0 && left.significand == right.significand) {
        context->x87Status &= ~Condition1;
        return Make(((context->x87Control >> 10) & 3) == 1, 0, 0);
    }
    u128 magnitude = u128(left.significand) << 63;
    if (difference == 0) {
        const u128 other = u128(right.significand) << 63;
        magnitude = sameSign ? magnitude + other : magnitude - other;
    } else if (difference <= 63) {
        const u128 other = u128(right.significand) << static_cast<unsigned>(63 - difference);
        magnitude = sameSign ? magnitude + other : magnitude - other;
    } else {
        const u128 other = ShiftRightJam(u128(right.significand), difference - 63);
        magnitude = sameSign ? magnitude + other : magnitude - other;
    }
    return Extended(left.sign, Round(context, left.sign, left.exponent - 126, magnitude, precision, 16383, 0x7FFF));
}

}

inline X87Value X87St(const GuestContext* context, unsigned index) {
    return x87detail::Load(context->x87[(context->x87Top + index) & 7u]);
}

inline unsigned X87Tag(const X87Value& value) {
    const unsigned field = value.signExp & 0x7FFF;
    if (field == 0) return value.significand == 0 ? 1 : 2;
    if (field == 0x7FFF || (value.significand >> 63) == 0) return 2;
    return 0;
}

inline void X87Set(GuestContext* context, unsigned index, const X87Value& value) {
    const unsigned physical = (context->x87Top + index) & 7u;
    x87detail::Save(context->x87[physical], value);
    context->x87Tag = static_cast<std::uint16_t>((context->x87Tag & ~(3u << (2 * physical))) | (X87Tag(value) << (2 * physical)));
}

inline void X87SetTop(GuestContext* context, unsigned top) {
    context->x87Top = static_cast<std::uint16_t>(top);
    context->x87Status = static_cast<std::uint16_t>((context->x87Status & ~x87detail::TopMask) | (top << 11));
}

inline bool X87Empty(const GuestContext* context, unsigned index) {
    return ((context->x87Tag >> (2 * ((context->x87Top + index) & 7u))) & 3u) == 3u;
}

inline void X87NoteRead(GuestContext* context, unsigned index) {
    if (!X87Empty(context, index)) return;
    context->x87Status = static_cast<std::uint16_t>((context->x87Status & ~x87detail::Condition1) | x87detail::InvalidFlag | x87detail::StackFaultFlag);
}

inline X87Value X87Operand(GuestContext* context, unsigned index) {
    if (!X87Empty(context, index)) return X87St(context, index);
    X87NoteRead(context, index);
    X87Set(context, index, x87detail::Indefinite());
    return x87detail::Indefinite();
}

inline void X87Push(GuestContext* context, const X87Value& value) {
    const unsigned target = (context->x87Top + 7u) & 7u;
    const bool overflow = ((context->x87Tag >> (2 * target)) & 3u) != 3u;
    if (overflow) x87detail::Save(context->x87[context->x87Top & 7u], x87detail::Indefinite());
    X87SetTop(context, target);
    X87Set(context, 0, overflow ? x87detail::Indefinite() : value);
    context->x87Status &= ~x87detail::Condition1;
    if (overflow) context->x87Status = static_cast<std::uint16_t>(context->x87Status | x87detail::Condition1 | x87detail::InvalidFlag | x87detail::StackFaultFlag);
}

inline void X87Copy(GuestContext* context, unsigned index, const X87Value& value) {
    X87Set(context, index, value);
}

inline void X87Store(GuestContext* context, unsigned index, const X87Value& value) {
    X87Set(context, index, value);
    context->x87Status &= ~x87detail::Condition1;
}

template <bool Absolute>
inline void X87Sign(GuestContext* context) {
    const X87Value top = X87Operand(context, 0);
    X87Set(context, 0, {static_cast<std::uint16_t>(Absolute ? top.signExp & 0x7FFF : top.signExp ^ 0x8000), top.significand});
    context->x87Status &= ~x87detail::Condition1;
}

inline void X87Pop(GuestContext* context) {
    X87NoteRead(context, 0);
    const unsigned top = context->x87Top & 7u;
    context->x87Tag = static_cast<std::uint16_t>(context->x87Tag | (3u << (2 * top)));
    X87SetTop(context, (top + 1u) & 7u);
}

inline void X87ClearCondition1(GuestContext* context) {
    context->x87Status = static_cast<std::uint16_t>(context->x87Status & ~x87detail::Condition1);
}

inline void X87Exchange(GuestContext* context, unsigned index) {
    const X87Value top = X87Operand(context, 0);
    const X87Value other = X87Operand(context, index);
    X87Set(context, 0, other);
    X87Set(context, index, top);
    context->x87Status &= ~x87detail::Condition1;
}

inline void X87ClearExceptions(GuestContext* context) {
    context->x87Status = static_cast<std::uint16_t>(context->x87Status & ~0x807Fu);
}

inline void X87Reset(GuestContext* context) {
    context->x87Control = 0x037F;
    context->x87Status = 0;
    context->x87Tag = 0xFFFF;
    X87SetTop(context, 0);
}

inline X87Value X87FromF32(GuestContext* context, std::uint32_t bits) {
    const bool sign = (bits >> 31) != 0;
    const unsigned field = (bits >> 23) & 0xFF;
    const std::uint64_t fraction = bits & 0x7FFFFF;
    if (field == 0xFF) {
        if (fraction == 0) return x87detail::Make(sign, 0x7FFF, 1ull << 63);
        if ((fraction >> 22) == 0) context->x87Status |= x87detail::InvalidFlag;
        return x87detail::Make(sign, 0x7FFF, (1ull << 63) | (1ull << 62) | (fraction << 40));
    }
    if (field == 0) {
        if (fraction == 0) return x87detail::Make(sign, 0, 0);
        context->x87Status |= x87detail::DenormalFlag;
        const unsigned shift = __builtin_clzll(fraction);
        return x87detail::Make(sign, static_cast<unsigned>(16383 + 63 - 149 - static_cast<int>(shift)), fraction << shift);
    }
    return x87detail::Make(sign, field + 16256, (1ull << 63) | (fraction << 40));
}

inline X87Value X87FromF64(GuestContext* context, std::uint64_t bits) {
    const bool sign = (bits >> 63) != 0;
    const unsigned field = static_cast<unsigned>((bits >> 52) & 0x7FF);
    const std::uint64_t fraction = bits & 0xFFFFFFFFFFFFFull;
    if (field == 0x7FF) {
        if (fraction == 0) return x87detail::Make(sign, 0x7FFF, 1ull << 63);
        if ((fraction >> 51) == 0) context->x87Status |= x87detail::InvalidFlag;
        return x87detail::Make(sign, 0x7FFF, (1ull << 63) | (1ull << 62) | (fraction << 11));
    }
    if (field == 0) {
        if (fraction == 0) return x87detail::Make(sign, 0, 0);
        context->x87Status |= x87detail::DenormalFlag;
        const unsigned shift = __builtin_clzll(fraction);
        return x87detail::Make(sign, static_cast<unsigned>(16383 + 63 - 1074 - static_cast<int>(shift)), fraction << shift);
    }
    return x87detail::Make(sign, field + 15360, (1ull << 63) | (fraction << 11));
}

inline X87Value X87FromF80(std::uint64_t significand, std::uint16_t signExp) {
    return {signExp, significand};
}

inline X87Value X87FromInt(std::int64_t value) {
    if (value == 0) return x87detail::Make(false, 0, 0);
    const bool sign = value < 0;
    const std::uint64_t magnitude = sign ? ~static_cast<std::uint64_t>(value) + 1 : static_cast<std::uint64_t>(value);
    const unsigned shift = __builtin_clzll(magnitude);
    return x87detail::Make(sign, static_cast<unsigned>(16383 + 63 - static_cast<int>(shift)), magnitude << shift);
}

template <unsigned Width>
inline std::uint64_t X87ToFloat(GuestContext* context, const X87Value& value) {
    X87NoteRead(context, 0);
    const x87detail::Parts parts = x87detail::Classify(value);
    const bool sign = parts.sign;
    constexpr int fractionBits = Width == 32 ? 23 : 52;
    constexpr int exponentBits = Width == 32 ? 8 : 11;
    constexpr int bias = Width == 32 ? 127 : 1023;
    constexpr std::uint64_t signBit = 1ull << (Width - 1);
    const std::uint64_t head = sign ? signBit : 0;
    const std::uint64_t maxField = (1ull << exponentBits) - 1;
    if (x87detail::IsNaN(parts)) {
        if (parts.kind != x87detail::Kind::QuietNaN) context->x87Status |= x87detail::InvalidFlag;
        if (parts.kind == x87detail::Kind::Unsupported) return signBit | (maxField << fractionBits) | (1ull << (fractionBits - 1));
        const std::uint64_t fraction = (value.significand >> (63 - fractionBits)) & ((1ull << fractionBits) - 1);
        return head | (maxField << fractionBits) | fraction | (1ull << (fractionBits - 1));
    }
    if (parts.kind == x87detail::Kind::Infinity) return head | (maxField << fractionBits);
    if (parts.zero) return head;
    const x87detail::Rounded rounded = x87detail::Round(context, sign, parts.exponent - 63, parts.significand, Width == 32 ? 24 : 53, bias, maxField);
    if (rounded.significand == 0) return head;
    if (rounded.field >= static_cast<int>(maxField)) return head | (rounded.infinite ? maxField << fractionBits : (maxField - 1) << fractionBits | ((1ull << fractionBits) - 1));
    return head | (rounded.field == 0 ? rounded.significand : std::uint64_t(rounded.field) << fractionBits | (rounded.significand & ((1ull << fractionBits) - 1)));
}

inline std::uint64_t X87ToInteger(GuestContext* context, unsigned width, bool truncate) {
    const X87Value value = X87Operand(context, 0);
    const x87detail::Parts parts = x87detail::Classify(value);
    const std::uint64_t indefinite = 1ull << (width - 1);
    const auto invalid = [&]() -> std::uint64_t {
        context->x87Status |= x87detail::InvalidFlag;
        context->x87Status &= ~x87detail::Condition1;
        return indefinite;
    };
    if (parts.kind == x87detail::Kind::Infinity || x87detail::IsNaN(parts)) return invalid();
    if (parts.zero) return 0;
    if (parts.exponent > static_cast<int>(width - 1)) return invalid();
    const int dropped = 63 - parts.exponent;
    const std::uint64_t integral = dropped >= 64 ? 0 : parts.significand >> dropped;
    const unsigned roundBit = dropped >= 1 && dropped <= 64 ? (parts.significand >> (dropped - 1)) & 1 : 0;
    const bool sticky = dropped == 0 ? false : dropped <= 63 ? (parts.significand & ((1ull << dropped) - 1)) != 0 : dropped == 64 ? (parts.significand << 1) != 0 : true;
    std::uint64_t result = integral;
    bool increment = false;
    if (!truncate && (roundBit != 0 || sticky)) increment = x87detail::RoundIncrement((context->x87Control >> 10) & 3, parts.sign, integral, (roundBit << 2) | (sticky ? 1 : 0));
    result += increment ? 1 : 0;
    context->x87Status = static_cast<std::uint16_t>((context->x87Status & ~x87detail::Condition1) | (increment ? x87detail::Condition1 : 0) |
        (roundBit != 0 || sticky ? x87detail::PrecisionFlag : 0));
    if (!parts.sign && result >= indefinite) return invalid();
    if (parts.sign && result > indefinite) return invalid();
    return parts.sign ? ~result + 1 : result;
}

inline int X87Compare(const X87Value& first, const X87Value& second) {
    const x87detail::Parts a = x87detail::Classify(first);
    const x87detail::Parts b = x87detail::Classify(second);
    if (x87detail::IsNaN(a) || x87detail::IsNaN(b)) return 2;
    if (a.zero && b.zero) return 0;
    if (a.zero) return b.sign ? 1 : -1;
    if (b.zero) return a.sign ? -1 : 1;
    if (a.kind == x87detail::Kind::Infinity || b.kind == x87detail::Kind::Infinity) {
        if (a.kind == x87detail::Kind::Infinity && b.kind == x87detail::Kind::Infinity) return a.sign == b.sign ? 0 : a.sign ? -1 : 1;
        if (a.kind == x87detail::Kind::Infinity) return a.sign ? -1 : 1;
        return b.sign ? 1 : -1;
    }
    if (a.sign != b.sign) return a.sign ? -1 : 1;
    const int order = a.exponent != b.exponent ? (a.exponent > b.exponent ? 1 : -1) : (a.significand > b.significand ? 1 : a.significand < b.significand ? -1 : 0);
    return a.sign ? -order : order;
}

template <bool Ordered>
inline void X87NoteCompare(GuestContext* context, const X87Value& first, const X87Value& second) {
    const x87detail::Parts a = x87detail::Classify(first);
    const x87detail::Parts b = x87detail::Classify(second);
    if (a.kind == x87detail::Kind::Unsupported || b.kind == x87detail::Kind::Unsupported || a.kind == x87detail::Kind::SignalingNaN ||
        b.kind == x87detail::Kind::SignalingNaN || (Ordered && (x87detail::IsNaN(a) || x87detail::IsNaN(b)))) {
        context->x87Status |= x87detail::InvalidFlag;
    }
    if (!x87detail::IsNaN(a) && !x87detail::IsNaN(b)) {
        x87detail::NoteDenormal(context, a);
        x87detail::NoteDenormal(context, b);
    }
}

inline void X87Compute(GuestContext* context, X87Operation operation, const X87Value& first, const X87Value& second, unsigned destination, bool pop) {
    X87Set(context, destination, x87detail::Compute(context, operation, first, second));
    if (pop) X87Pop(context);
}


struct X87Condition {
    bool zf;
    bool pf;
    bool cf;
};

inline X87Condition X87CompareEflags(GuestContext* context, const X87Value& first, const X87Value& second) {
    X87NoteCompare<false>(context, first, second);
    const int order = X87Compare(first, second);
    return {order == 2 || order == 0, order == 2, order == 2 || order < 0};
}

inline void X87CompareStatus(GuestContext* context, bool ordered, const X87Value& first, const X87Value& second) {
    context->x87Status &= ~x87detail::Condition1;
    if (ordered) X87NoteCompare<true>(context, first, second);
    else X87NoteCompare<false>(context, first, second);
    const int order = X87Compare(first, second);
    context->x87Status = static_cast<std::uint16_t>((context->x87Status & ~0x4500u) | (order == 2 ? 0x4500u : order == 0 ? 0x4000u : order < 0 ? 0x0100u : 0));
}

}

#endif
