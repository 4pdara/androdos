// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The loader of 32-bit ARM libraries (docs/ARM-TRANSLATION.md): part of app_native.cpp, inside its
// unnamed namespace, before load(). It follows bionic's linker for armeabi-v7a: REL relocations with
// their addends in place, 32-bit RELR and packed relocations, and the unwind table .ARM.exidx. A
// library's symbols and program headers are kept as copies with 64-bit fields, so that everything that
// looks through loaded libraries (dlsym, dladdr, crash reports, /proc/self/maps) is the same code.

constexpr uint32_t kArmNone=0,kArmAbs32=2,kArmRel32=3,kArmDtpmod32=17,kArmDtpoff32=18,kArmTpoff32=19,kArmGlobDat=21,kArmJumpSlot=22,kArmRelative=23,kArmIrelative=160;
bool relocate32(Library& library,uint64_t offset,uint32_t type,uint32_t symbol) {
    if(offset<library.min_vaddr || offset-library.min_vaddr+4>library.span)return fail_load("relocation outside the image");
    unsigned char* where=library.base+offset-library.min_vaddr;
    const uint32_t bias=address32(library.base)-static_cast<uint32_t>(library.min_vaddr);
    uint32_t addend;std::memcpy(&addend,where,4);uint32_t value=0;
    switch(type) {
    case kArmNone:return true;
    case kArmRelative:value=bias+addend;break;
    case kArmAbs32:case kArmRel32:case kArmGlobDat:case kArmJumpSlot: {
        if(symbol>=library.symbols)return fail_load("relocation symbol out of range");
        const auto& s=library.symtab[symbol];bool okay=true;
        void* address=s.st_shndx!=SHN_UNDEF?library.base+s.st_value-library.min_vaddr:
            resolve(library,library.strtab+s.st_name,ELF64_ST_BIND(s.st_info)==STB_WEAK,(s.st_info&0xf)==kSttObject,okay);
        if(!okay){missing_imports=true;return true;}
        const bool data=type==kArmAbs32 || type==kArmRel32;
        if(s.st_shndx!=SHN_UNDEF && (s.st_info&0xf)==kSttGnuIfunc) {
            library.ifuncs.push_back({reinterpret_cast<uint64_t*>(where),reinterpret_cast<uint64_t>(address),data?static_cast<int64_t>(addend):0});return true;
        }
        value=address32(address)+(data?addend:0);
        if(type==kArmRel32)value-=address32(where);
        break;
    }
    case kArmDtpmod32:case kArmDtpoff32: {  // as for x86_64 (relocate): the defining library's module, and the variable's place in its block
        if(symbol>=library.symbols)return fail_load("relocation symbol out of range");
        Library* owner=&library;uint64_t at=0;
        if(symbol) {
            const auto& s=library.symtab[symbol];const char* name=library.strtab+s.st_name;
            if(s.st_shndx!=SHN_UNDEF)at=s.st_value;
            else {
                owner=nullptr;
                for(Library* d:lookup_order(library))if(const auto* found=find_symbol(*d,name)){owner=d;at=found->st_value;break;}
                if(!owner)return fail_load(library.name+": cannot locate the TLS symbol \""+name+"\"");
            }
        }
        if(!owner->tls_module)return fail_load(library.name+": a TLS relocation against "+owner->name+", which has no TLS segment");
        value=type==kArmDtpmod32?static_cast<uint32_t>(owner->tls_module):static_cast<uint32_t>(at)+addend;break;
    }
    case kArmTpoff32:  // initial-exec: only libc.so's own block has a place that every thread knows
        if(!library.tls_in_teb)return fail_load("TLS symbol in dlopened \""+library.name+"\" using IE access model");
        if(symbol>=library.symbols)return fail_load("relocation symbol out of range");
        value=static_cast<uint32_t>(library.tls_offset)+(symbol?static_cast<uint32_t>(library.symtab[symbol].st_value):0)+addend;break;
    case kArmIrelative:
        library.ifuncs.push_back({reinterpret_cast<uint64_t*>(where),uint64_t{bias}+addend,0});return true;
    default:return fail_load("unsupported ARM relocation type "+std::to_string(type));
    }
    std::memcpy(where,&value,4);return true;
}
// The dynamic symbol count, as symbol_count: the bloom filter's words are 32 bits here.
size_t symbol_count32(const uint32_t* hash,const uint32_t* gnu) {
    if(hash)return hash[1];
    if(!gnu)return 0;
    const uint32_t buckets=gnu[0],offset=gnu[1];const uint32_t* bucket=gnu+4+gnu[2];const uint32_t* chain=bucket+buckets;
    uint32_t last=0;for(uint32_t i=0;i<buckets;++i)last=std::max(last,bucket[i]);
    if(last<offset)return offset;
    while(!(chain[last-offset]&1))++last;
    return last+1;
}
Library* load32(const std::vector<unsigned char>& file,const std::wstring& directory,const std::string& name,int depth,const Place* place) {
    if(file.size()<sizeof(Elf32_Ehdr)){fail_load("not an ELF file");return nullptr;}
    Elf32_Ehdr header;std::memcpy(&header,file.data(),sizeof header);
    if(std::memcmp(header.e_ident,ELFMAG,SELFMAG) || header.e_ident[EI_CLASS]!=ELFCLASS32 || header.e_ident[EI_DATA]!=ELFDATA2LSB || header.e_type!=ET_DYN || header.e_machine!=EM_ARM) {
        fail_load(name+": not a 32-bit ARM shared object (the app's other native code is armeabi-v7a)");return nullptr;
    }
    if(header.e_phoff>file.size() || header.e_phnum>64 || header.e_phoff+header.e_phnum*sizeof(Elf32_Phdr)>file.size()){fail_load("bad program headers");return nullptr;}
    std::vector<Elf32_Phdr> phdrs(header.e_phnum);std::memcpy(phdrs.data(),file.data()+header.e_phoff,phdrs.size()*sizeof(Elf32_Phdr));
    uint64_t low=UINT64_MAX,high=0;const Elf32_Phdr* dynamic=nullptr;const Elf32_Phdr* tls=nullptr;const Elf32_Phdr* exidx=nullptr;
    for(const auto& ph:phdrs) {
        const uint64_t start=ph.p_vaddr,end=start+ph.p_memsz;
        if(ph.p_type==PT_LOAD) {
            low=std::min(low,start&~(kPage-1));high=std::max(high,(end+kPage-1)&~(kPage-1));
            if(uint64_t{ph.p_offset}+ph.p_filesz>file.size() || ph.p_filesz>ph.p_memsz){fail_load("segment outside the file");return nullptr;}
        }
        if(ph.p_type==PT_DYNAMIC)dynamic=&ph;
        if(ph.p_type==PT_TLS)tls=&ph;
        if(ph.p_type==0x70000001)exidx=&ph;  // PT_ARM_EXIDX
    }
    if(low>=high || high-low>(1ULL<<31) || !dynamic){fail_load("no loadable image");return nullptr;}
    auto owned=std::make_unique<Library>();Library* const raw=owned.get();
    raw->name=name;raw->directory=directory;raw->min_vaddr=low;raw->span=high-low;raw->arm32=true;raw->system=directory==system_directory();
    if(place) {
        const bool fits=!(reinterpret_cast<uintptr_t>(place->address)&(kPage-1)) && place->size>=raw->span;
        if(fits)raw->base=take_place(*place,raw->span);
        if(!raw->base && place->required) {
            fail_load(fits?"the address space for \""+name+"\" is not a reservation of the app":
                "reserved address space "+std::to_string(place->size)+" smaller than "+std::to_string(raw->span)+" bytes needed for \""+name+"\"");
            return nullptr;
        }
    }
    if(!raw->base)raw->base=static_cast<unsigned char*>(adr_arm32::low_reserve(raw->span,MEM_COMMIT,PAGE_READWRITE));
    if(!raw->base){fail_load("no memory below 4 GB for the image");return nullptr;}
    for(const auto& ph:phdrs)if(ph.p_type==PT_LOAD)std::memcpy(raw->base+ph.p_vaddr-low,file.data()+ph.p_offset,ph.p_filesz);
    auto at=[raw,low](uint64_t vaddr)->unsigned char*{return vaddr>=low && vaddr-low<raw->span?raw->base+vaddr-low:nullptr;};
    for(const Elf32_Phdr* ph:{tls,exidx})if(ph && (!at(ph->p_vaddr) || ph->p_vaddr-low+uint64_t{ph->p_filesz}>raw->span)){fail_load(name+": a segment outside the image");return nullptr;}
    if(exidx){raw->exidx=address32(at(exidx->p_vaddr));raw->exidx_count=exidx->p_memsz/8;}
    if(!at(dynamic->p_vaddr) || dynamic->p_vaddr-low+uint64_t{dynamic->p_memsz}>raw->span){fail_load("bad dynamic section");return nullptr;}
    const auto* dyn=reinterpret_cast<const Elf32_Dyn*>(at(dynamic->p_vaddr));
    uint32_t rel=0,relsz=0,jmprel=0,pltrelsz=0,relr=0,relrsz=0,packed=0,packedsz=0,init=0,init_array=0,init_arraysz=0,symtab=0;
    const uint32_t* hash=nullptr;const uint32_t* gnu=nullptr;std::vector<uint32_t> needed;
    for(size_t i=0;i<dynamic->p_memsz/sizeof(Elf32_Dyn) && dyn[i].d_tag!=DT_NULL;++i) {
        const uint32_t v=dyn[i].d_un.d_val;
        switch(static_cast<uint32_t>(dyn[i].d_tag)) {
        case DT_NEEDED:needed.push_back(v);break;
        case DT_STRTAB:raw->strtab=reinterpret_cast<const char*>(at(v));break;
        case DT_SYMTAB:symtab=v;break;
        case DT_HASH:hash=reinterpret_cast<const uint32_t*>(at(v));break;
        case DT_GNU_HASH:gnu=reinterpret_cast<const uint32_t*>(at(v));break;
        case DT_REL:rel=v;break;case DT_RELSZ:relsz=v;break;
        case DT_RELA:fail_load(name+": RELA relocations (armeabi-v7a has REL)");return nullptr;
        case DT_JMPREL:jmprel=v;break;case DT_PLTRELSZ:pltrelsz=v;break;
        case 36:case 0x6fffe000:relr=v;break;case 35:case 0x6fffe001:relrsz=v;break;  // DT_RELR(SZ), DT_ANDROID_RELR(SZ)
        case 0x6000000f:packed=v;break;case 0x60000010:packedsz=v;break;              // DT_ANDROID_REL(SZ)
        case DT_INIT:init=v;break;case DT_INIT_ARRAY:init_array=v;break;case DT_INIT_ARRAYSZ:init_arraysz=v;break;
        default:break;
        }
    }
    if(!raw->strtab || !at(symtab)){fail_load("no dynamic symbols");return nullptr;}
    raw->symbols=symbol_count32(hash,gnu);
    if(uint64_t{symtab}-low+raw->symbols*sizeof(Elf32_Sym)>raw->span){fail_load("bad dynamic symbols");return nullptr;}
    {   // Kept for the life of the process, as the library.
        auto* wide=new Elf64_Sym[raw->symbols+1]{};const auto* symbols=reinterpret_cast<const Elf32_Sym*>(at(symtab));
        for(size_t i=0;i<raw->symbols;++i){wide[i].st_name=symbols[i].st_name;wide[i].st_info=symbols[i].st_info;wide[i].st_other=symbols[i].st_other;
            wide[i].st_shndx=symbols[i].st_shndx;wide[i].st_value=symbols[i].st_value;wide[i].st_size=symbols[i].st_size;}
        raw->symtab=wide;
        auto* headers=new Elf64_Phdr[phdrs.size()]{};
        for(size_t i=0;i<phdrs.size();++i){const auto& ph=phdrs[i];headers[i].p_type=ph.p_type;headers[i].p_flags=ph.p_flags;headers[i].p_offset=ph.p_offset;
            headers[i].p_vaddr=ph.p_vaddr;headers[i].p_paddr=ph.p_paddr;headers[i].p_filesz=ph.p_filesz;headers[i].p_memsz=ph.p_memsz;headers[i].p_align=ph.p_align;
            if(ph.p_type==PT_LOAD && header.e_phoff>=ph.p_offset && header.e_phoff<ph.p_offset+ph.p_filesz)raw->phdr32=reinterpret_cast<const Elf32_Phdr*>(at(uint64_t{ph.p_vaddr}+header.e_phoff-ph.p_offset));}
        if(!raw->phdr32) {  // headers that no segment holds: a copy where the guest can read it
            auto* copy=static_cast<Elf32_Phdr*>(adr_arm32::low_reserve(kPage,MEM_COMMIT,PAGE_READWRITE));if(!copy){fail_load("no memory below 4 GB");return nullptr;}
            std::memcpy(copy,phdrs.data(),phdrs.size()*sizeof(Elf32_Phdr));raw->phdr32=copy;
        }
        raw->phdr=headers;raw->phnum=header.e_phnum;
    }
    {std::lock_guard<std::mutex> guard(phdr_lock);libraries.push_back(std::move(owned));}
    loading_pending+=needed.size();
    for(uint32_t offset:needed){--loading_pending;if(!load_dependency(*raw,raw->strtab+offset,directory,depth))return nullptr;}
    if(tls && name=="libc.so" && raw->system) {
        Library* glue=loaded_system("ld-android.so");const auto* placed=glue?find_symbol(*glue,"androdos_bionic_static_tls"):nullptr;
        if(!placed){fail_load("ld-android.so is not the 32-bit loader glue");return nullptr;}
        raw->tls_offset=adr_arm32::call(address32(defined_value(*glue,*placed)),at(tls->p_vaddr),tls->p_filesz,tls->p_memsz,tls->p_align);
        raw->tls_in_teb=arm_tls_placed=true;
    } else if(tls && !register_tls(*raw,at(tls->p_vaddr),tls->p_filesz,tls->p_memsz,tls->p_align))return nullptr;
    // Relocations: RELR, REL, packed REL, PLT.
    if(relr && relrsz) {
        const auto* entries=reinterpret_cast<const uint32_t*>(at(relr));uint64_t where=0;const uint32_t delta=address32(raw->base)-static_cast<uint32_t>(low);
        if(!entries){fail_load("bad RELR");return nullptr;}
        const auto add=[&](uint64_t w){unsigned char* p=at(w);if(!p || !at(w+3))return false;uint32_t v;std::memcpy(&v,p,4);v+=delta;std::memcpy(p,&v,4);return true;};
        for(size_t i=0;i<relrsz/4;++i) {
            const uint32_t e=entries[i];bool okay=true;
            if(!(e&1)){okay=add(e);where=uint64_t{e}+4;}
            else{uint64_t w=where;for(uint32_t bits=e>>1;bits;bits>>=1,w+=4)if(bits&1)okay=add(w) && okay;where+=31*4;}
            if(!okay){fail_load("RELR outside");return nullptr;}
        }
    }
    const auto plain=[&](uint32_t start,uint32_t size) {
        if(!start || !size)return true;
        const auto* r=reinterpret_cast<const Elf32_Rel*>(at(start));if(!r || !at(uint64_t{start}+size-1))return fail_load("bad REL");
        for(size_t i=0;i<size/sizeof(Elf32_Rel);++i)if(!relocate32(*raw,r[i].r_offset,ELF32_R_TYPE(r[i].r_info),ELF32_R_SYM(r[i].r_info)))return false;
        return true;
    };
    if(!plain(rel,relsz))return nullptr;
    if(packed && packedsz) {
        const unsigned char* p=at(packed);const unsigned char* end=p?p+packedsz:nullptr;
        if(!p || !at(uint64_t{packed}+packedsz-1) || packedsz<4 || std::memcmp(p,"APS2",4)){fail_load("bad packed relocations");return nullptr;}
        p+=4;bool okay=true;int64_t count=sleb(p,end,okay);auto offset=static_cast<uint32_t>(sleb(p,end,okay));
        while(okay && count>0) {
            const int64_t group=sleb(p,end,okay),flags=sleb(p,end,okay);const bool by_info=flags&1,by_delta=flags&2,has_addend=flags&8;
            const auto group_delta=by_delta?static_cast<uint32_t>(sleb(p,end,okay)):0;const auto group_info=by_info?static_cast<uint32_t>(sleb(p,end,okay)):0;
            if(group<=0 || group>count || has_addend){okay=false;break;}
            for(int64_t i=0;okay && i<group;++i) {
                offset+=by_delta?group_delta:static_cast<uint32_t>(sleb(p,end,okay));const uint32_t info=by_info?group_info:static_cast<uint32_t>(sleb(p,end,okay));
                if(okay && !relocate32(*raw,offset,ELF32_R_TYPE(info),ELF32_R_SYM(info)))return nullptr;
            }
            count-=group;
        }
        if(!okay){if(!loader_error[0])fail_load("bad packed relocations");return nullptr;}
    }
    if(!plain(jmprel,pltrelsz))return nullptr;
    if(missing_imports || !located(*raw))return nullptr;
    for(const auto& ph:phdrs) {
        if(ph.p_type!=PT_LOAD)continue;
        if(ph.p_flags&PF_X)adr_arm64::add_code(reinterpret_cast<uint64_t>(at(ph.p_vaddr)),reinterpret_cast<uint64_t>(at(ph.p_vaddr))+ph.p_filesz);
        const uint64_t start=ph.p_vaddr&~(kPage-1),end=(uint64_t{ph.p_vaddr}+ph.p_memsz+kPage-1)&~(kPage-1);
        const int prot=((ph.p_flags&PF_R)?kPROT_READ:0)|((ph.p_flags&PF_W)?kPROT_WRITE:0);
        DWORD old=0;VirtualProtect(raw->base+start-low,end-start,page_protection(prot),&old);
    }
    adr_bionic::register_library(reinterpret_cast<uintptr_t>(raw->base),reinterpret_cast<uintptr_t>(raw->base)+raw->span);
    if(!raw->ifuncs.empty())adr_bionic::ensure_thread();
    for(const auto& f:raw->ifuncs) {
        const uint32_t value=address32(ifunc_value(reinterpret_cast<void*>(f.resolver)))+static_cast<uint32_t>(f.addend);
        DWORD old=0;const bool guarded=VirtualProtect(f.where,4,PAGE_READWRITE,&old);std::memcpy(f.where,&value,4);if(guarded)VirtualProtect(f.where,4,old,&old);
    }
    std::string stubs;for(const auto& n:raw->stubbed)if(stubs.size()<1500)stubs+=" "+n;
    adr_bionic::log_line("ANDRODOS_APP_NATIVE loaded %s symbols=%zu needed=%zu libc=original abi=armeabi-v7a ifuncs=%zu tls_module=%zu stubbed=%zu%s",
        name.c_str(),raw->symbols,raw->needed.size(),raw->ifuncs.size(),raw->tls_module,raw->stubbed.size(),stubs.c_str());
    if(arm_tls_placed)adr_bionic::ensure_thread();
    if(raw->system && name=="libc.so" && !give_thread_functions(*raw,file))return nullptr;
    // Initializers: DT_INIT, then DT_INIT_ARRAY (bionic passes argc, argv, envp).
    if(init)if(auto* f=at(init))adr_arm32::call(address32(f),0,0,0);
    if(init_array)if(const auto* list=reinterpret_cast<const uint32_t*>(at(init_array)))
        for(size_t i=0;i<init_arraysz/4;++i)if(list[i] && list[i]!=0xffffffffu)adr_arm32::call(list[i],0,0,0);
    return raw;
}
// ---- the host's functions for 32-bit code, by signature (guest_arm32.hpp)
void* arm32_import(const char* name) {
    struct Entry {const char* name;const void* function;const char* signature;};
    if(!std::strcmp(name,"netdClientInitDnsOpenProxy")) {  // void (int (**)()): the slot gets a function
        static const uint32_t set=adr_arm32::guest_function([](adr_arm32::State& s,uint64_t){
            if(s.r[0])*reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(s.r[0]))=adr_arm32::host_function(reinterpret_cast<const void*>(&adr_bionic::dns_open_proxy),"i");},0);
        return reinterpret_cast<void*>(static_cast<uintptr_t>(set));
    }
    static const Entry entries[]={
        {"androdos_host___android_log_write",reinterpret_cast<const void*>(&app_android_log_write),"iipp"},
    };
    for(const auto& e:entries)if(!std::strcmp(e.name,name))return reinterpret_cast<void*>(static_cast<uintptr_t>(adr_arm32::host_function(e.function,e.signature)));
    return nullptr;
}
