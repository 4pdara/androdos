// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// A4 (art/windows/NDK-HOST.md, "%fs to TEB rewrite"): an x86-64 instruction
// length decoder for the code of app native libraries (ELF64, System V).
//
// The loader decodes each function of a library's executable segments (the
// ranges of its .eh_frame FDEs, found through PT_GNU_EH_FRAME) and needs, per
// instruction: its length, its prefixes (the %fs/%gs segment overrides), the
// ModRM/SIB/displacement layout (to tell %fs:disp32 absolute accesses from
// register-relative ones and to rewrite them in place), immediates, and the
// targets of direct branches (so a rewrite never moves an instruction a branch
// lands on). Platform independent and allocation free: the same header is
// compiled into the Windows loader and into the Linux coverage check
// (tests/bionic/x86-decode-check.cpp), which compares every decoded
// instruction boundary and every %fs/syscall site with llvm-objdump in CI.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace adr_x86 {

enum class Map : uint8_t {primary,map0f,map0f38,map0f3a,vex,evex};

struct Insn {
    unsigned length=0;          // 0: not decodable (invalid in 64-bit mode or truncated)
    uint8_t segment=0;          // 0x64 (fs), 0x65 (gs) or 0
    bool opsize=false,addrsize=false,lock=false,rep=false,repne=false;
    uint8_t rex=0;              // 0 or 0x40..0x4f
    unsigned prefix_bytes=0;    // legacy prefixes and REX before the opcode
    Map map=Map::primary;unsigned vex_map=0;  // vex_map: 1 (0F), 2 (0F38), 3 (0F3A), 5, 6 (EVEX maps)
    uint8_t opcode=0;
    unsigned opcode_offset=0;   // offset of the opcode byte
    bool has_modrm=false;uint8_t modrm=0;unsigned modrm_offset=0;
    bool has_sib=false;uint8_t sib=0;
    unsigned disp_offset=0,disp_size=0;   // displacement (or moffs) bytes
    unsigned imm_offset=0,imm_size=0;
    bool rip_relative=false;
    bool moffs=false;           // A0..A3 absolute moffs
    // Direct branch: rel8/rel32 relative to the end of the instruction.
    enum Branch : uint8_t {none,jump,conditional,call} branch=none;
    int64_t branch_disp=0;
    bool memory() const {return has_modrm && (modrm>>6)!=3;}
    // [disp32] with no base and no index (ModRM mod 00, rm 100, SIB base 101, index 100).
    bool absolute_disp32() const {return memory() && (modrm>>6)==0 && (modrm&7)==4 && has_sib && (sib&7)==5 && ((sib>>3)&7)==4 && !(rex&2);}
    bool syscall() const {return map==Map::map0f && opcode==0x05;}
};

namespace detail {
// One-byte opcodes: bit 0 ModRM; bits 1-3 immediate: 0 none, 1 ib, 2 iz, 3 iw, 4 iw+ib, 5 moffs,
// 6 iv (B8+r: iz, or 8 bytes with REX.W), 7 invalid in 64-bit mode. Bit 4: prefix (handled separately).
constexpr uint8_t M=1,IB=2,IZ=4,IW=6,IWB=8,MO=10,IV=12,BAD=14;
constexpr uint8_t primary[256]={
    /*00*/M,M,M,M,IB,IZ,BAD,BAD, M,M,M,M,IB,IZ,BAD,0,
    /*10*/M,M,M,M,IB,IZ,BAD,BAD, M,M,M,M,IB,IZ,BAD,BAD,
    /*20*/M,M,M,M,IB,IZ,0,BAD,   M,M,M,M,IB,IZ,0,BAD,
    /*30*/M,M,M,M,IB,IZ,0,BAD,   M,M,M,M,IB,IZ,0,BAD,
    /*40*/0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,
    /*50*/0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0,
    /*60*/BAD,BAD,BAD,M, 0,0,0,0, IZ,M|IZ,IB,M|IB, 0,0,0,0,
    /*70*/IB,IB,IB,IB,IB,IB,IB,IB, IB,IB,IB,IB,IB,IB,IB,IB,
    /*80*/M|IB,M|IZ,BAD,M|IB, M,M,M,M, M,M,M,M, M,M,M,M,
    /*90*/0,0,0,0,0,0,0,0, 0,0,BAD,0,0,0,0,0,
    /*A0*/MO,MO,MO,MO, 0,0,0,0, IB,IZ,0,0, 0,0,0,0,
    /*B0*/IB,IB,IB,IB,IB,IB,IB,IB, IV,IV,IV,IV,IV,IV,IV,IV,
    /*C0*/M|IB,M|IB,IW,0, 0,0,M|IB,M|IZ, IWB,0,IW,0, 0,IB,BAD,0,
    /*D0*/M,M,M,M, BAD,BAD,BAD,0, M,M,M,M,M,M,M,M,
    /*E0*/IB,IB,IB,IB, IB,IB,IB,IB, IZ,IZ,BAD,IB, 0,0,0,0,
    /*F0*/0,0,0,0, 0,0,M,M, 0,0,0,0, 0,0,M,M,
};
// Two-byte opcodes (0F xx): bit 0 ModRM, bit 1 ib, bit 2 rel32, bit 3 invalid.
constexpr uint8_t R32=4,X=8;
constexpr uint8_t twobyte[256]={
    /*00*/M,M,M,M, X,0,0,0, 0,0,X,0, X,M,0,M|IB,
    /*10*/M,M,M,M,M,M,M,M, M,M,M,M,M,M,M,M,
    /*20*/M,M,M,M, X,X,X,X, M,M,M,M,M,M,M,M,
    /*30*/0,0,0,0,0,0,X,0, M,X,M|IB,X,X,X,X,X,
    /*40*/M,M,M,M,M,M,M,M, M,M,M,M,M,M,M,M,
    /*50*/M,M,M,M,M,M,M,M, M,M,M,M,M,M,M,M,
    /*60*/M,M,M,M,M,M,M,M, M,M,M,M,M,M,M,M,
    /*70*/M|IB,M|IB,M|IB,M|IB, M,M,M,0, M,M,M,M, M,M,M,M,
    /*80*/R32,R32,R32,R32,R32,R32,R32,R32, R32,R32,R32,R32,R32,R32,R32,R32,
    /*90*/M,M,M,M,M,M,M,M, M,M,M,M,M,M,M,M,
    /*A0*/0,0,0,M, M|IB,M,X,X, 0,0,0,M, M|IB,M,M,M,
    /*B0*/M,M,M,M,M,M,M,M, M,M,M|IB,M, M,M,M,M,
    /*C0*/M,M,M|IB,M, M|IB,M|IB,M|IB,M, 0,0,0,0,0,0,0,0,
    /*D0*/M,M,M,M,M,M,M,M, M,M,M,M,M,M,M,M,
    /*E0*/M,M,M,M,M,M,M,M, M,M,M,M,M,M,M,M,
    /*F0*/M,M,M,M,M,M,M,M, M,M,M,M,M,M,M,M,
};
inline bool map1_imm8(uint8_t op){return (op>=0x70 && op<=0x73) || op==0xc2 || (op>=0xc4 && op<=0xc6);}
}

// Decodes the instruction at code[0..size). Returns its length (0 if not decodable).
inline unsigned decode(const uint8_t* code,size_t size,Insn& in) {
    using namespace detail;
    in=Insn{};
    size_t i=0;const size_t limit=size<15?size:15;
    auto need=[&](size_t n){return i+n<=limit;};
    // Legacy prefixes, then REX (a REX followed by a legacy prefix is ignored by the CPU).
    for(;;) {
        if(!need(1))return 0;
        const uint8_t b=code[i];
        if(b==0x64 || b==0x65){in.segment=b;++i;in.rex=0;continue;}
        if(b==0x2e || b==0x36 || b==0x3e || b==0x26){++i;in.rex=0;continue;}
        if(b==0x66){in.opsize=true;++i;in.rex=0;continue;}
        if(b==0x67){in.addrsize=true;++i;in.rex=0;continue;}
        if(b==0xf0){in.lock=true;++i;in.rex=0;continue;}
        if(b==0xf2){in.repne=true;++i;in.rex=0;continue;}
        if(b==0xf3){in.rep=true;++i;in.rex=0;continue;}
        if((b&0xf0)==0x40){in.rex=b;++i;continue;}
        break;
    }
    in.prefix_bytes=static_cast<unsigned>(i);
    const bool w=(in.rex&8)!=0;
    unsigned imm=0;bool modrm=false;
    const uint8_t op=code[i];
    if(op==0xc4 || op==0xc5 || op==0x62) {
        // VEX (C4: 3 bytes, C5: 2 bytes) and EVEX (62: 4 bytes) are always these prefixes in 64-bit mode.
        unsigned map=1;
        if(op==0xc5){if(!need(3))return 0;i+=2;in.map=Map::vex;}
        else if(op==0xc4){if(!need(4))return 0;map=code[i+1]&0x1f;i+=3;in.map=Map::vex;}
        else{if(!need(5))return 0;map=code[i+1]&7;i+=4;in.map=Map::evex;}
        in.vex_map=map;in.opcode_offset=static_cast<unsigned>(i);in.opcode=code[i++];
        if(map==0 || map==4 || map>6 || (in.map==Map::vex && map>3))return 0;
        modrm=!(in.map==Map::vex && map==1 && in.opcode==0x77);   // vzeroupper/vzeroall
        if(map==3)imm=1;else if(map==1 && map1_imm8(in.opcode))imm=1;
    } else if(op==0x0f) {
        if(!need(2))return 0;
        const uint8_t op2=code[i+1];
        if(op2==0x38 || op2==0x3a) {
            if(!need(3))return 0;
            in.map=op2==0x38?Map::map0f38:Map::map0f3a;in.opcode_offset=static_cast<unsigned>(i+2);in.opcode=code[i+2];i+=3;
            modrm=true;imm=op2==0x3a?1:0;
        } else {
            in.map=Map::map0f;in.opcode_offset=static_cast<unsigned>(i+1);in.opcode=op2;i+=2;
            const uint8_t f=twobyte[op2];
            if(f&X)return 0;
            modrm=f&M;if(f&IB)imm=1;
            if(f&R32){imm=4;in.branch=Insn::conditional;}
        }
    } else {
        in.map=Map::primary;in.opcode_offset=static_cast<unsigned>(i);in.opcode=op;++i;
        const uint8_t f=primary[op];const uint8_t kind=f&14;
        if(kind==BAD)return 0;
        modrm=f&M;
        switch(kind) {
        case IB:imm=1;break;
        case IZ:imm=in.opsize?2:4;break;
        case IW:imm=2;break;
        case IWB:imm=3;break;
        case MO:in.moffs=true;break;
        case IV:imm=w?8:(in.opsize?2:4);break;
        default:break;
        }
        if(op==0xe8){imm=4;in.branch=Insn::call;}
        else if(op==0xe9){imm=4;in.branch=Insn::jump;}
        else if(op==0xeb){in.branch=Insn::jump;}
        else if(op>=0x70 && op<=0x7f){in.branch=Insn::conditional;}
        else if(op>=0xe0 && op<=0xe3){in.branch=Insn::conditional;}   // loop/jrcxz
        else if(op==0x68 || op==0x69){imm=in.opsize?2:4;}
    }
    if(modrm) {
        if(!need(1))return 0;
        in.has_modrm=true;in.modrm_offset=static_cast<unsigned>(i);in.modrm=code[i++];
        const unsigned mod=in.modrm>>6,rm=in.modrm&7;
        // F6/F7 /0 and /1 (test) carry an immediate.
        if(in.map==Map::primary && (in.opcode==0xf6 || in.opcode==0xf7)) {
            const unsigned reg=(in.modrm>>3)&7;
            if(reg<2)imm=in.opcode==0xf6?1:(in.opsize?2:4);
        }
        if(mod!=3) {
            if(rm==4){if(!need(1))return 0;in.has_sib=true;in.sib=code[i++];}
            if(mod==0 && rm==5){in.rip_relative=true;in.disp_size=4;}
            else if(mod==0 && in.has_sib && (in.sib&7)==5)in.disp_size=4;
            else if(mod==1)in.disp_size=1;
            else if(mod==2)in.disp_size=4;
            in.disp_offset=static_cast<unsigned>(i);
            if(!need(in.disp_size))return 0;
            i+=in.disp_size;
        }
    }
    if(in.moffs){in.disp_offset=static_cast<unsigned>(i);in.disp_size=in.addrsize?4:8;if(!need(in.disp_size))return 0;i+=in.disp_size;}
    if(imm){in.imm_offset=static_cast<unsigned>(i);in.imm_size=imm;if(!need(imm))return 0;i+=imm;}
    if(in.branch!=Insn::none) {
        if(in.imm_size==1){int8_t d;std::memcpy(&d,code+in.imm_offset,1);in.branch_disp=d;}
        else if(in.imm_size==4){int32_t d;std::memcpy(&d,code+in.imm_offset,4);in.branch_disp=d;}
        else in.branch=Insn::none;
    }
    in.length=static_cast<unsigned>(i);
    return in.length;
}

// The kinds of %fs-relative access the loader rewrites (NDK-HOST.md lists them per library).
enum class FsForm : uint8_t {
    none,
    abs_tp,        // %fs:0 as disp32: bionic's thread pointer (TLS_SLOT_SELF), __get_tls()
    abs_canary,    // %fs:0x28 as disp32: the stack protector's canary (TLS_SLOT_STACK_GUARD)
    abs_other,     // another absolute %fs:disp32
    moffs,         // A0..A3 with %fs (absolute moffs)
    reg_relative,  // %fs:(reg)/%fs:disp(reg): initial-exec ELF TLS through a TPOFF GOT entry
    no_memory,     // a %fs prefix on an instruction without a memory operand
};
inline FsForm fs_form(const uint8_t* code,const Insn& in) {
    if(in.segment!=0x64)return FsForm::none;
    if(in.moffs)return FsForm::moffs;
    if(!in.memory())return FsForm::no_memory;
    if(in.absolute_disp32()) {
        int32_t d;std::memcpy(&d,code+in.disp_offset,4);
        return d==0?FsForm::abs_tp:d==0x28?FsForm::abs_canary:FsForm::abs_other;
    }
    if(in.rip_relative)return FsForm::abs_other;  // %fs:disp(%rip) is meaningless for TLS
    return FsForm::reg_relative;
}
inline const char* fs_form_name(FsForm f) {
    switch(f){case FsForm::abs_tp:return "abs_tp";case FsForm::abs_canary:return "abs_canary";case FsForm::abs_other:return "abs_other";
        case FsForm::moffs:return "moffs";case FsForm::reg_relative:return "reg_relative";case FsForm::no_memory:return "no_memory";default:return "none";}
}

}  // namespace adr_x86
