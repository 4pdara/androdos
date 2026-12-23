// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// A4 (art/windows/NDK-HOST.md, "%fs to TEB rewrite" and "Syscall layer"):
// finds, in a loaded ELF image, every instruction the Windows loader must
// rewrite before the code becomes executable:
//   - %fs-relative accesses (bionic's thread pointer %fs:0, the stack
//     protector's canary %fs:0x28, and initial-exec TLS through %fs:(reg));
//   - `syscall` instructions (Linux system calls), each with the preceding
//     instructions that are moved into a stub so that a 5-byte jump fits.
// Code is decoded instruction by instruction (x86_decode.hpp), resynchronized
// at the start of every function described by .eh_frame (PT_GNU_EH_FRAME);
// the targets of direct branches are collected first so that no rewrite moves
// an instruction a branch lands on.
//
// Data between code is left alone. A packed library keeps its code encrypted in an
// executable section until it runs; decoded, that gives a few `syscall` and %fs
// "instructions" by chance, and rewriting them damages what the library later
// decrypts. A site outside every .eh_frame function with several instructions near it
// that compiled code does not hold (strange) counts as data (data_sites).
//
// Platform independent and side-effect free: the loader applies the plan;
// tests/bionic/x86-decode-check.cpp prints it on Linux so CI can compare every
// site with llvm-objdump's disassembly (scripts/bionic-rewrite-coverage.py).
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>
#include "x86_decode.hpp"

namespace adr_rewrite {

struct Range {uint64_t start,end;};  // virtual addresses, end exclusive

struct FsSite {uint64_t vaddr;unsigned length;adr_x86::FsForm form;unsigned prefix_index;  // offset of the 0x64 byte
    adr_x86::Insn insn;};
struct SyscallSite {
    uint64_t vaddr;            // the syscall instruction
    uint64_t window;           // first byte of the patched window (displaced instructions, then the syscall)
    unsigned displaced;        // bytes moved into the stub (instructions before the syscall)
    bool patchable;            // false: the window would move a branch target or a RIP-relative/branch instruction
    const char* reason;
};
struct Plan {
    std::vector<FsSite> fs;
    std::vector<SyscallSite> syscalls;
    std::vector<uint64_t> instruction_starts;   // filled only when asked (coverage checks)
    size_t instructions=0,undecodable=0,functions=0,resyncs=0;
    size_t data_sites=0;       // sites taken for data and not planned
    bool eh_frame=false;       // PT_GNU_EH_FRAME parsed
};

// ------------------------------------------------------------ .eh_frame_hdr
namespace detail {
struct Reader {
    const uint8_t* image;uint64_t base;uint64_t size;  // image[0] is at virtual address base
    bool ok=true;
    bool in(uint64_t vaddr,uint64_t n) const {return vaddr>=base && vaddr-base<=size && n<=size-(vaddr-base);}
    template<class T> T get(uint64_t vaddr){T v{};if(!in(vaddr,sizeof(T))){ok=false;return v;}std::memcpy(&v,image+(vaddr-base),sizeof(T));return v;}
    uint64_t uleb(uint64_t& at){uint64_t r=0;unsigned s=0;for(int i=0;i<10;++i){uint8_t b=get<uint8_t>(at++);if(!ok)return 0;r|=uint64_t(b&0x7f)<<s;s+=7;if(!(b&0x80))return r;}ok=false;return 0;}
    int64_t sleb(uint64_t& at){int64_t r=0;unsigned s=0;uint8_t b=0;for(int i=0;i<10;++i){b=get<uint8_t>(at++);if(!ok)return 0;r|=int64_t(b&0x7f)<<s;s+=7;if(!(b&0x80))break;}
        if(s<64 && (b&0x40))r|=-(int64_t(1)<<s);
        return r;}
    // DWARF pointer encodings used by .eh_frame (absptr, udata/sdata 2/4/8, pcrel, datarel).
    uint64_t encoded(uint64_t& at,uint8_t enc,uint64_t datarel){
        if(enc==0xff){ok=false;return 0;}
        const uint64_t field=at;uint64_t v=0;
        switch(enc&0x0f){
        case 0x00:v=get<uint64_t>(at);at+=8;break;
        case 0x01:v=uleb(at);break;
        case 0x02:v=get<uint16_t>(at);at+=2;break;
        case 0x03:v=get<uint32_t>(at);at+=4;break;
        case 0x04:v=get<uint64_t>(at);at+=8;break;
        case 0x09:v=uint64_t(sleb(at));break;
        case 0x0a:v=uint64_t(int64_t(get<int16_t>(at)));at+=2;break;
        case 0x0b:v=uint64_t(int64_t(get<int32_t>(at)));at+=4;break;
        case 0x0c:v=get<uint64_t>(at);at+=8;break;
        default:ok=false;return 0;
        }
        switch(enc&0x70){case 0x00:break;case 0x10:v+=field;break;case 0x30:v+=datarel;break;default:ok=false;return 0;}
        return v;
    }
};
}
// Function ranges from PT_GNU_EH_FRAME (.eh_frame_hdr's sorted table and each FDE's pc_range).
inline bool functions(const uint8_t* image,uint64_t base,uint64_t size,uint64_t hdr,uint64_t hdr_size,std::vector<Range>& out) {
    detail::Reader r{image,base,size};
    if(!r.in(hdr,hdr_size) || hdr_size<4 || r.get<uint8_t>(hdr)!=1)return false;
    const uint8_t frame_enc=r.get<uint8_t>(hdr+1),count_enc=r.get<uint8_t>(hdr+2),table_enc=r.get<uint8_t>(hdr+3);
    uint64_t at=hdr+4;r.encoded(at,frame_enc,hdr);const uint64_t count=r.encoded(at,count_enc,hdr);
    if(!r.ok || table_enc!=0x3b || count>(1u<<22))return false;  // datarel|sdata4, the only table form lld writes
    for(uint64_t i=0;i<count && r.ok;++i) {
        uint64_t e=at+i*8;const uint64_t start=uint64_t(int64_t(r.get<int32_t>(e)))+hdr;const uint64_t fde=uint64_t(int64_t(r.get<int32_t>(e+4)))+hdr;
        // FDE: length, CIE pointer, pc_begin, pc_range (encoding from the CIE's 'R' augmentation).
        uint64_t p=fde;uint32_t len=r.get<uint32_t>(p);p+=4;if(len==0xffffffffu || len<8)return false;
        const uint64_t cie_ptr_field=p;const uint32_t cie_off=r.get<uint32_t>(p);p+=4;
        if(cie_off==0 || cie_off>cie_ptr_field)return false;
        uint64_t c=cie_ptr_field-cie_off;uint32_t clen=r.get<uint32_t>(c);c+=4;if(clen==0xffffffffu)return false;
        if(r.get<uint32_t>(c)!=0)return false;
        c+=4;
        const uint8_t version=r.get<uint8_t>(c++);
        char aug[16]{};for(int k=0;k<15;++k){aug[k]=char(r.get<uint8_t>(c++));if(!aug[k])break;}
        if(!r.ok || aug[15])return false;
        r.uleb(c);r.sleb(c);if(version==1)c++;else r.uleb(c);
        uint8_t fde_enc=0;
        if(aug[0]=='z') {
            r.uleb(c);
            for(int k=1;aug[k];++k) {
                if(aug[k]=='R')fde_enc=r.get<uint8_t>(c++);
                else if(aug[k]=='P'){const uint8_t penc=r.get<uint8_t>(c++);r.encoded(c,penc,hdr);}
                else if(aug[k]=='L')c++;
                else if(aug[k]=='S' || aug[k]=='B'){}
                else return false;
            }
        }
        const uint64_t pc=r.encoded(p,fde_enc,hdr);const uint64_t range=r.encoded(p,fde_enc&0x0f,hdr);
        if(!r.ok || pc!=start)return false;
        out.push_back({pc,pc+range});
    }
    return r.ok;
}

// The code to decode: the executable sections (SHF_ALLOC|SHF_EXECINSTR) inside
// the executable segments, when the file's section headers are present and
// sane; else the executable segments whole. Older linkers (gold) put .rodata
// and .eh_frame in the R+X segment, and decoding data as code finds %fs and
// syscall byte patterns that are no instructions.
inline std::vector<Range> code_ranges(const uint8_t* file,size_t size,const std::vector<Range>& segments) {
    uint64_t shoff;uint16_t shentsize,shnum;
    if(size<64)return segments;
    std::memcpy(&shoff,file+40,8);std::memcpy(&shentsize,file+58,2);std::memcpy(&shnum,file+60,2);
    if(!shoff || shentsize!=64 || !shnum || shoff>size || uint64_t(shnum)*64>size-shoff)return segments;
    std::vector<Range> out;
    for(uint16_t i=0;i<shnum;++i) {
        const uint8_t* s=file+shoff+uint64_t(i)*64;uint32_t type;uint64_t flags,addr,length;
        std::memcpy(&type,s+4,4);std::memcpy(&flags,s+8,8);std::memcpy(&addr,s+16,8);std::memcpy(&length,s+32,8);
        if(type!=1 || (flags&0x6)!=0x6 || !length)continue;  // SHT_PROGBITS, SHF_ALLOC|SHF_EXECINSTR
        for(const auto& seg:segments) {
            const uint64_t a=std::max(seg.start,addr),b=std::min(seg.end,addr+length);
            if(a<b)out.push_back({a,b});
        }
    }
    if(out.empty())return segments;
    std::sort(out.begin(),out.end(),[](const Range& x,const Range& y){return x.start<y.start;});
    return out;
}

// Whether an instruction is one that compilers do not write into user code: port, privileged and far
// instructions, segment loads, absolute moffs, and %fs at an address no thread slot has. Of random
// bytes about one instruction in five is this or cannot be decoded at all.
constexpr size_t kNearby=32;  // instructions looked at on each side of a site
constexpr size_t kOdd=3;      // so many of them strange: data (random bytes give about 13; code may hold a hlt)
inline bool strange(const uint8_t* code,const adr_x86::Insn& in) {
    if(in.map==adr_x86::Map::primary) {
        const uint8_t o=in.opcode;
        if((o>=0x6c && o<=0x6f) || (o>=0xa0 && o<=0xa3) || (o>=0xe4 && o<=0xe7) || (o>=0xec && o<=0xef))return true;
        switch(o){case 0x8c:case 0x8e:case 0xc8:case 0xca:case 0xcb:case 0xcd:case 0xcf:case 0xd7:case 0xe0:case 0xe1:case 0xf1:case 0xf4:case 0xfa:case 0xfb:return true;default:break;}
    }
    if(in.segment==0x64 && in.absolute_disp32()) {
        int32_t at=0;std::memcpy(&at,code+in.disp_offset,4);
        if(at<0 || at>=0x200 || (at&7))return true;
    }
    return false;
}

// ------------------------------------------------------------ the plan
// exec: the executable segments (virtual address ranges); eh_frame_hdr: PT_GNU_EH_FRAME (0 if none).
inline Plan plan(const uint8_t* image,uint64_t base,uint64_t size,const std::vector<Range>& exec,uint64_t eh_hdr,uint64_t eh_hdr_size,bool keep_starts=false) {
    Plan p;std::vector<Range> fns;
    if(eh_hdr && functions(image,base,size,eh_hdr,eh_hdr_size,fns))p.eh_frame=true;else fns.clear();
    std::sort(fns.begin(),fns.end(),[](const Range& a,const Range& b){return a.start<b.start;});
    p.functions=fns.size();
    // The code is walked twice, decoding the same instructions both times: the first walk
    // collects the targets of direct branches, the second plans the rewrites. No list of every
    // decoded instruction is kept (about 90 bytes each: VLC's libvlc.so and OsmAnd's core
    // library needed more than the app process's 2 GiB commit limit, and the load failed with
    // "allocation failed", matrix run 49369399500); only the last few instructions are, which is
    // all a syscall's window needs (it moves at most 3 bytes of instructions before the syscall).
    std::vector<size_t> odd;  // the numbers of the strange and undecodable instructions, ascending
    auto walk=[&](bool count,auto&& visit) {
        for(const auto& seg:exec) {
            if(seg.start<base || seg.end>base+size || seg.start>=seg.end)continue;
            auto next=std::lower_bound(fns.begin(),fns.end(),seg.start,[](const Range& f,uint64_t v){return f.start<v;});
            uint64_t at=seg.start;
            while(at<seg.end) {
                // Resynchronize at the next function start this instruction would overlap or reach.
                while(next!=fns.end() && next->start<at)++next;
                adr_x86::Insn in;const unsigned n=adr_x86::decode(image+(at-base),seg.end-at,in);
                if(next!=fns.end() && next->start>at && (n==0 || at+n>next->start)){at=next->start;if(count)++p.resyncs;continue;}
                if(n==0){if(count){++p.undecodable;odd.push_back(p.instructions);}++at;continue;}
                if(count){if(strange(image+(at-base),in))odd.push_back(p.instructions);++p.instructions;}
                visit(at,in,n);
                at+=n;
            }
        }
    };
    std::vector<uint64_t> targets;
    walk(true,[&](uint64_t at,const adr_x86::Insn& in,unsigned n){if(in.branch!=adr_x86::Insn::none)targets.push_back(at+n+uint64_t(in.branch_disp));});
    std::sort(targets.begin(),targets.end());
    targets.erase(std::unique(targets.begin(),targets.end()),targets.end());
    auto is_target=[&](uint64_t v){return std::binary_search(targets.begin(),targets.end(),v);};
    auto is_data=[&](uint64_t v,size_t number) {
        if(odd.empty())return false;
        auto f=std::upper_bound(fns.begin(),fns.end(),v,[](uint64_t x,const Range& y){return x<y.start;});
        if(f!=fns.begin() && v<(--f)->end)return false;  // in a function the file describes
        const auto from=std::lower_bound(odd.begin(),odd.end(),number>kNearby?number-kNearby:0);
        return std::upper_bound(from,odd.end(),number+kNearby)-from>=std::ptrdiff_t(kOdd);
    };
    struct Item {uint64_t vaddr;adr_x86::Insn insn;};
    constexpr size_t kRecent=8;Item recent[kRecent];size_t seen=0;  // the last instructions, in walk order
    walk(false,[&](uint64_t vaddr,const adr_x86::Insn& insn,unsigned) {
        const Item it{vaddr,insn};const uint8_t* code=image+(it.vaddr-base);
        if(keep_starts)p.instruction_starts.push_back(it.vaddr);
        const auto form=adr_x86::fs_form(code,it.insn);
        if(form!=adr_x86::FsForm::none && is_data(vaddr,seen))++p.data_sites;
        else if(form!=adr_x86::FsForm::none) {
            unsigned prefix=0;while(prefix<it.insn.prefix_bytes && code[prefix]!=0x64)++prefix;
            p.fs.push_back({it.vaddr,it.insn.length,form,prefix,it.insn});
        }
        if(it.insn.syscall() && it.insn.length==2 && is_data(vaddr,seen))++p.data_sites;
        else if(it.insn.syscall() && it.insn.length==2) {
            SyscallSite s{it.vaddr,it.vaddr,0,false,"no room"};
            if(is_target(it.vaddr))s.reason="the syscall is a branch target";
            else {
                // Move the instructions just before the syscall (contiguous, same run) into the stub.
                size_t back=0;uint64_t window=it.vaddr;bool ok=true;
                while(it.vaddr+2-window<5) {
                    const Item* prev=back<seen && back<kRecent?&recent[(seen-1-back)%kRecent]:nullptr;
                    if(!prev || prev->vaddr+prev->insn.length!=window){ok=false;s.reason="no contiguous instruction before the syscall";break;}
                    ++back;
                    if(prev->insn.rip_relative || prev->insn.branch!=adr_x86::Insn::none){ok=false;s.reason="a RIP-relative or branch instruction before the syscall";break;}
                    if(prev->insn.map==adr_x86::Map::primary && (prev->insn.opcode==0xc3 || prev->insn.opcode==0xc2 || prev->insn.opcode==0xff)){ok=false;s.reason="a control transfer before the syscall";break;}
                    if(window!=it.vaddr && is_target(window)){ok=false;s.reason="a moved instruction is a branch target";break;}
                    window=prev->vaddr;
                }
                if(ok){s.window=window;s.displaced=unsigned(it.vaddr-window);s.patchable=true;s.reason="";}
            }
            p.syscalls.push_back(s);
        }
        recent[seen%kRecent]=it;++seen;
    });
    return p;
}

}  // namespace adr_rewrite
