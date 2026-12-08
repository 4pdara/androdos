// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Prints, for an x86-64 ELF shared object, the rewrite plan the AndroDos
// loader computes (art/windows/java/elf_rewrite.hpp): every %fs-relative
// instruction with its form, every syscall instruction with its stub window,
// the function ranges from .eh_frame and every decoded instruction start.
// scripts/bionic-rewrite-coverage.py compares it with llvm-objdump.
// Usage: x86-decode-check LIBRARY.so > plan.json
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include "../../art/windows/java/elf_rewrite.hpp"

struct Ehdr {unsigned char ident[16];uint16_t type,machine;uint32_t version;uint64_t entry,phoff,shoff;uint32_t flags;uint16_t ehsize,phentsize,phnum,shentsize,shnum,shstrndx;};
struct Phdr {uint32_t type,flags;uint64_t offset,vaddr,paddr,filesz,memsz,align;};

int main(int argc,char** argv) {
    if(argc!=2){std::fprintf(stderr,"usage: %s LIBRARY\n",argv[0]);return 2;}
    std::ifstream f(argv[1],std::ios::binary);std::vector<uint8_t> file((std::istreambuf_iterator<char>(f)),{});
    if(file.size()<sizeof(Ehdr)){std::fprintf(stderr,"not an ELF file\n");return 1;}
    Ehdr h;std::memcpy(&h,file.data(),sizeof h);
    if(std::memcmp(h.ident,"\177ELF",4) || h.ident[4]!=2 || h.machine!=62 || h.phoff+uint64_t(h.phnum)*sizeof(Phdr)>file.size()){std::fprintf(stderr,"not an x86-64 ELF64 file\n");return 1;}
    std::vector<Phdr> ph(h.phnum);std::memcpy(ph.data(),file.data()+h.phoff,ph.size()*sizeof(Phdr));
    uint64_t low=UINT64_MAX,high=0;
    for(const auto& p:ph)if(p.type==1){low=std::min<uint64_t>(low,p.vaddr&~uint64_t(4095));high=std::max<uint64_t>(high,p.vaddr+p.memsz);}
    if(low>=high){std::fprintf(stderr,"no PT_LOAD\n");return 1;}
    std::vector<uint8_t> image(high-low);std::vector<adr_rewrite::Range> exec;uint64_t eh=0,eh_size=0;
    for(const auto& p:ph) {
        if(p.type==1){if(p.offset+p.filesz>file.size())return 1;std::memcpy(image.data()+(p.vaddr-low),file.data()+p.offset,p.filesz);
            if(p.flags&1)exec.push_back({p.vaddr,p.vaddr+p.filesz});}
        if(p.type==0x6474e550){eh=p.vaddr;eh_size=p.memsz;}
    }
    exec=adr_rewrite::code_ranges(file.data(),file.size(),exec);
    auto plan=adr_rewrite::plan(image.data(),low,image.size(),exec,eh,eh_size,true);
    std::vector<adr_rewrite::Range> fns;adr_rewrite::functions(image.data(),low,image.size(),eh,eh_size,fns);
    std::printf("{\"file\":\"%s\",\"eh_frame\":%s,\"functions\":%zu,\"instructions\":%zu,\"undecodable\":%zu,\"resyncs\":%zu,\n",
        argv[1],plan.eh_frame?"true":"false",plan.functions,plan.instructions,plan.undecodable,plan.resyncs);
    std::printf("\"exec\":[");for(size_t i=0;i<exec.size();++i)std::printf("%s[%llu,%llu]",i?",":"",(unsigned long long)exec[i].start,(unsigned long long)exec[i].end);std::printf("],\n");
    std::printf("\"function_ranges\":[");for(size_t i=0;i<fns.size();++i)std::printf("%s[%llu,%llu]",i?",":"",(unsigned long long)fns[i].start,(unsigned long long)fns[i].end);std::printf("],\n");
    std::printf("\"fs\":[");
    for(size_t i=0;i<plan.fs.size();++i){const auto& s=plan.fs[i];
        std::printf("%s{\"vaddr\":%llu,\"length\":%u,\"form\":\"%s\"}",i?",":"",(unsigned long long)s.vaddr,s.length,adr_x86::fs_form_name(s.form));}
    std::printf("],\n\"syscalls\":[");
    for(size_t i=0;i<plan.syscalls.size();++i){const auto& s=plan.syscalls[i];
        std::printf("%s{\"vaddr\":%llu,\"window\":%llu,\"displaced\":%u,\"patchable\":%s,\"reason\":\"%s\"}",i?",":"",(unsigned long long)s.vaddr,
            (unsigned long long)s.window,s.displaced,s.patchable?"true":"false",s.reason);}
    std::printf("],\n\"starts\":[");
    for(size_t i=0;i<plan.instruction_starts.size();++i)std::printf("%s%llu",i?",":"",(unsigned long long)plan.instruction_starts[i]);
    std::printf("]}\n");
    return 0;
}
