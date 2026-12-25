// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The instructions of 32-bit ARM that dynarmic has no translation for and programs may use: VQRSHL,
// V(R)ADDHN, V(R)SUBHN, VQDMLAL, VQDMLSL, VQDMULL, VQADD and VQSUB of 64-bit elements, VMULL.P64.
// They reach the translator as undefined ones and
// are done here on the register file. Used by translator.cpp and by its test
// (tests/arm32/instruction_runner.cpp, scripts/arm32-instruction-tests.py).
#pragma once
#include <cstdint>
#include <cstring>

namespace androdos_a32 {
template <class T> struct Lanes {
    T v[16 / sizeof(T)];
};
template <class T> Lanes<T> load(const uint64_t* d, unsigned reg, bool quad) {
    Lanes<T> r{};
    std::memcpy(r.v, d + reg, quad ? 16 : 8);
    return r;
}
template <class T> void store(uint64_t* d, unsigned reg, const Lanes<T>& r, bool quad) { std::memcpy(d + reg, r.v, quad ? 16 : 8); }

inline __int128 saturate(__int128 value, unsigned bits, bool is_signed, bool& qc) {
    const __int128 low = is_signed ? -(static_cast<__int128>(1) << (bits - 1)) : 0;
    const __int128 high = (static_cast<__int128>(1) << (is_signed ? bits - 1 : bits)) - 1;
    if (value < low) { qc = true; return low; }
    if (value > high) { qc = true; return high; }
    return value;
}

template <class T> void vqrshl(uint64_t* d, unsigned vd, unsigned vn, unsigned vm, bool quad, bool& qc) {
    constexpr bool is_signed = static_cast<T>(-1) < static_cast<T>(0);
    constexpr int bits = sizeof(T) * 8;
    const Lanes<T> value = load<T>(d, vm, quad), by = load<T>(d, vn, quad);
    Lanes<T> out{};
    for (unsigned i = 0; i < (quad ? 16 : 8) / sizeof(T); ++i) {
        const int shift = static_cast<int8_t>(by.v[i]);  // the bottom byte of each element
        const __int128 x = value.v[i];
        __int128 result;
        if (shift >= 0) {
            // Beyond the element's width only zero stays inside the range.
            if (shift >= bits) result = x == 0 ? 0 : x < 0 ? -(static_cast<__int128>(1) << 100) : static_cast<__int128>(1) << 100;
            else result = x * (static_cast<__int128>(1) << shift);
        } else {
            const int right = -shift;
            result = right > bits ? 0 : (x + (static_cast<__int128>(1) << (right - 1))) >> right;
        }
        out.v[i] = static_cast<T>(saturate(result, bits, is_signed, qc));
    }
    store(d, vd, out, quad);
}

template <class Wide, class Narrow> void add_high(uint64_t* d, unsigned vd, unsigned vn, unsigned vm, bool subtract, bool round) {
    const Lanes<Wide> a = load<Wide>(d, vn, true), b = load<Wide>(d, vm, true);
    Lanes<Narrow> out{};
    constexpr unsigned half = sizeof(Narrow) * 8;
    for (unsigned i = 0; i < 8 / sizeof(Narrow); ++i) {
        Wide sum = static_cast<Wide>(subtract ? a.v[i] - b.v[i] : a.v[i] + b.v[i]);
        if (round) sum = static_cast<Wide>(sum + (static_cast<Wide>(1) << (half - 1)));
        out.v[i] = static_cast<Narrow>(sum >> half);
    }
    store(d, vd, out, false);
}

enum class Accumulate { None, Add, Subtract };
template <class Narrow, class Wide> void doubling_multiply(uint64_t* d, unsigned vd, unsigned vn, Lanes<Narrow> b, Accumulate how, bool& qc) {
    constexpr unsigned bits = sizeof(Wide) * 8;
    const Lanes<Narrow> a = load<Narrow>(d, vn, false);
    Lanes<Wide> out = load<Wide>(d, vd, true);
    for (unsigned i = 0; i < 8 / sizeof(Narrow); ++i) {
        const __int128 product = saturate(static_cast<__int128>(a.v[i]) * b.v[i] * 2, bits, true, qc);
        const __int128 sum = how == Accumulate::None ? product : how == Accumulate::Add ? out.v[i] + product : out.v[i] - product;
        out.v[i] = static_cast<Wide>(saturate(sum, bits, true, qc));
    }
    store(d, vd, out, true);
}
template <class Narrow> Lanes<Narrow> repeat(const uint64_t* d, unsigned reg, unsigned index) {
    Lanes<Narrow> r = load<Narrow>(d, reg, false);
    const Narrow value = r.v[index];
    for (Narrow& x : r.v) x = value;
    return r;
}

// Thumb's encoding of an Advanced SIMD data-processing instruction (first halfword in the high half) as ARM's.
inline bool arm_from_thumb(uint32_t& word) {
    if ((word & 0xef000000u) != 0xef000000u) return false;
    word = 0xf2000000u | (word >> 28 & 1) << 24 | (word & 0x00ffffffu);
    return true;
}

// d: D0..D31; qc is set, never cleared. False: not one of these.
inline bool advanced_simd(uint32_t w, uint64_t* d, bool& qc) {
    if ((w & 0xfe000000u) != 0xf2000000u) return false;
    const unsigned vd = (w >> 12 & 15) | (w >> 22 & 1) << 4, vn = (w >> 16 & 15) | (w >> 7 & 1) << 4, vm = (w & 15) | (w >> 5 & 1) << 4;
    const unsigned size = w >> 20 & 3, op = w >> 8 & 15;
    const bool u = w >> 24 & 1, quad = w >> 6 & 1;
    if (!(w >> 23 & 1)) {
        if (size == 3 && (op == 0 || op == 2) && (w >> 4 & 1)) {  // VQADD, VQSUB
            if (quad && ((vd | vn | vm) & 1)) return false;
            uint64_t out[2];
            for (unsigned i = 0; i < (quad ? 2u : 1u); ++i) {
                const __int128 a = u ? static_cast<__int128>(d[vn + i]) : static_cast<int64_t>(d[vn + i]), b = u ? static_cast<__int128>(d[vm + i]) : static_cast<int64_t>(d[vm + i]);
                out[i] = static_cast<uint64_t>(saturate(op == 2 ? a - b : a + b, 64, !u, qc));
            }
            std::memcpy(d + vd, out, quad ? 16 : 8);
            return true;
        }
        if (op != 5 || !(w >> 4 & 1)) return false;  // VQRSHL
        if (quad && ((vd | vn | vm) & 1)) return false;
        switch (size << 1 | u) {
        case 0: vqrshl<int8_t>(d, vd, vn, vm, quad, qc); break;
        case 1: vqrshl<uint8_t>(d, vd, vn, vm, quad, qc); break;
        case 2: vqrshl<int16_t>(d, vd, vn, vm, quad, qc); break;
        case 3: vqrshl<uint16_t>(d, vd, vn, vm, quad, qc); break;
        case 4: vqrshl<int32_t>(d, vd, vn, vm, quad, qc); break;
        case 5: vqrshl<uint32_t>(d, vd, vn, vm, quad, qc); break;
        case 6: vqrshl<int64_t>(d, vd, vn, vm, quad, qc); break;
        default: vqrshl<uint64_t>(d, vd, vn, vm, quad, qc);
        }
        return true;
    }
    if (size == 2 && op == 14 && !u && !quad && !(w >> 4 & 1)) {  // VMULL.P64
        if (vd & 1) return false;
        const uint64_t a = d[vn], b = d[vm];
        uint64_t low = 0, high = 0;
        for (unsigned i = 0; i < 64; ++i) {
            if (!(b >> i & 1)) continue;
            low ^= a << i;
            if (i) high ^= a >> (64 - i);
        }
        d[vd] = low;
        d[vd + 1] = high;
        return true;
    }
    if (size == 3 || (w >> 4 & 1)) return false;
    if (!quad && (op == 4 || op == 6)) {
        if ((vn | vm) & 1) return false;
        if (size == 0) add_high<uint16_t, uint8_t>(d, vd, vn, vm, op == 6, u);
        else if (size == 1) add_high<uint32_t, uint16_t>(d, vd, vn, vm, op == 6, u);
        else add_high<uint64_t, uint32_t>(d, vd, vn, vm, op == 6, u);
        return true;
    }
    Accumulate how;
    if (quad ? op == 3 : op == 9) how = Accumulate::Add;
    else if (quad ? op == 7 : op == 11) how = Accumulate::Subtract;
    else if (quad ? op == 11 : op == 13) how = Accumulate::None;
    else return false;
    if (u || size == 0 || (vd & 1)) return false;
    if (size == 1) doubling_multiply<int16_t, int32_t>(d, vd, vn, quad ? repeat<int16_t>(d, vm & 7, vm >> 3 & 3) : load<int16_t>(d, vm, false), how, qc);
    else doubling_multiply<int32_t, int64_t>(d, vd, vn, quad ? repeat<int32_t>(d, vm & 15, vm >> 4 & 1) : load<int32_t>(d, vm, false), how, qc);
    return true;
}

// Any of them; the word as ARM's encoding, or Thumb's with the first halfword in the high half.
inline bool extra(uint32_t w, bool thumb, uint64_t* d, uint32_t& fpscr) {
    bool qc = false;
    if ((thumb && !arm_from_thumb(w)) || !advanced_simd(w, d, qc)) return false;
    if (qc) fpscr |= 1u << 27;
    return true;
}
}  // namespace androdos_a32
