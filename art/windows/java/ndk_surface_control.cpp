// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// surface_control.h (art/windows/NDK-HOST.md, "The rest of the NDK's system
// libraries"). The compositor here has no layers under a window that an app
// could give buffers to, so no surface control exists: creating one gives
// null, the header's answer for a failure. A transaction exists and is
// applied at once; it can change nothing, its callbacks come, and their
// statistics name no control. A library that is linked with these functions
// loads. dlsym does not find them (AndroDosNdkImportOnly): an engine that asks
// for them that way takes their presence for a compositor with layers, and
// draws into the window itself without them.
#include "bionic_runtime.hpp"
#include "frame_clock.h"
#include "ndk_symbols.h"
#include <windows.h>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#define SYSV __attribute__((sysv_abi))

struct ASurfaceTransactionStats {int64_t latched;};
using StatsCallback=void (SYSV*)(void*,ASurfaceTransactionStats*);
struct ASurfaceTransaction {
    struct Callback {StatsCallback call=nullptr;void* context=nullptr;};
    Callback commit,complete;
};
namespace {
// Callbacks come in the order of the transactions, on a thread of the system's.
struct Applied {ASurfaceTransaction::Callback commit,complete;ASurfaceTransactionStats stats;};
std::mutex g_lock;
std::deque<Applied> g_applied;
bool g_telling=false;
void CALLBACK tell(PTP_CALLBACK_INSTANCE instance,void*) {
    CallbackMayRunLong(instance);adr_bionic::ensure_thread();
    std::unique_lock<std::mutex> guard(g_lock);
    while(!g_applied.empty()) {
        Applied a=g_applied.front();g_applied.pop_front();guard.unlock();
        if(a.commit.call)a.commit.call(a.commit.context,&a.stats);
        if(a.complete.call)a.complete.call(a.complete.context,&a.stats);
        guard.lock();
    }
    g_telling=false;
}
SYSV void* no_control(void*,const char*){return nullptr;}
SYSV void control_nothing(void*){}
SYSV ASurfaceTransaction* transaction_create(){return new ASurfaceTransaction;}
SYSV void transaction_delete(ASurfaceTransaction* t){delete t;}
SYSV void transaction_apply(ASurfaceTransaction* t) {
    if(!t)return;
    const Applied a{t->commit,t->complete,{androdos_frame::now_ns()}};*t={};  // the next one's begin anew
    if(!a.commit.call && !a.complete.call)return;
    std::lock_guard<std::mutex> guard(g_lock);
    g_applied.push_back(a);
    if(!g_telling)g_telling=TrySubmitThreadpoolCallback(tell,nullptr,nullptr);
}
SYSV void transaction_on_complete(ASurfaceTransaction* t,void* context,StatsCallback call){if(t)t->complete={call,context};}
SYSV void transaction_on_commit(ASurfaceTransaction* t,void* context,StatsCallback call){if(t)t->commit={call,context};}
// Every setter names a control, of which there is none. setBuffer's fence is the transaction's.
SYSV void transaction_set(ASurfaceTransaction*){}
SYSV void transaction_set_buffer(ASurfaceTransaction*,void*,void*,int fence){if(fence>=0)adr_bionic::host_syscall(3,fence,0,0);}
SYSV int64_t stats_latch(const ASurfaceTransactionStats* s){return s?s->latched:-1;}
SYSV int stats_present_fence(const ASurfaceTransactionStats*){return -1;}
SYSV void stats_controls(const ASurfaceTransactionStats*,void*** out,size_t* count){if(out)*out=nullptr;if(count)*count=0;}
SYSV int64_t stats_acquire(const ASurfaceTransactionStats*,void*){return -1;}
SYSV int stats_release_fence(const ASurfaceTransactionStats*,void*){return -1;}

#define SETTER(name) {"ASurfaceTransaction_" name,reinterpret_cast<void*>(&transaction_set)}
const AdrNdkEntry kEntries[]={
    ADR_NDK_ENTRY("ASurfaceControl_createFromWindow",no_control),ADR_NDK_ENTRY("ASurfaceControl_create",no_control),
    ADR_NDK_ENTRY("ASurfaceControl_fromJava",no_control),ADR_NDK_ENTRY("ASurfaceTransaction_fromJava",no_control),
    ADR_NDK_ENTRY("ASurfaceControl_acquire",control_nothing),ADR_NDK_ENTRY("ASurfaceControl_release",control_nothing),
    ADR_NDK_ENTRY("ASurfaceTransaction_create",transaction_create),ADR_NDK_ENTRY("ASurfaceTransaction_delete",transaction_delete),
    ADR_NDK_ENTRY("ASurfaceTransaction_apply",transaction_apply),ADR_NDK_ENTRY("ASurfaceTransaction_setOnComplete",transaction_on_complete),
    ADR_NDK_ENTRY("ASurfaceTransaction_setOnCommit",transaction_on_commit),ADR_NDK_ENTRY("ASurfaceTransaction_setBuffer",transaction_set_buffer),
    SETTER("reparent"),SETTER("setVisibility"),SETTER("setZOrder"),SETTER("setColor"),SETTER("setGeometry"),SETTER("setCrop"),SETTER("setPosition"),
    SETTER("setBufferTransform"),SETTER("setScale"),SETTER("setBufferTransparency"),SETTER("setDamageRegion"),SETTER("setDesiredPresentTime"),
    SETTER("setBufferAlpha"),SETTER("setBufferDataSpace"),SETTER("setHdrMetadata_smpte2086"),SETTER("setHdrMetadata_cta861_3"),
    SETTER("setExtendedRangeBrightness"),SETTER("setFrameRate"),SETTER("setFrameRateWithChangeStrategy"),SETTER("clearFrameRate"),
    SETTER("setEnableBackPressure"),SETTER("setFrameTimeline"),SETTER("setLuts"),
    ADR_NDK_ENTRY("ASurfaceTransactionStats_getLatchTime",stats_latch),ADR_NDK_ENTRY("ASurfaceTransactionStats_getPresentFenceFd",stats_present_fence),
    ADR_NDK_ENTRY("ASurfaceTransactionStats_getASurfaceControls",stats_controls),
    ADR_NDK_ENTRY("ASurfaceTransactionStats_releaseASurfaceControls",control_nothing),
    ADR_NDK_ENTRY("ASurfaceTransactionStats_getAcquireTime",stats_acquire),
    ADR_NDK_ENTRY("ASurfaceTransactionStats_getPreviousReleaseFenceFd",stats_release_fence),
};
}  // namespace

void* AndroDosNdkSurfaceControlSymbol(const char* name) noexcept{return AdrNdkFind(kEntries,name);}
bool AndroDosNdkImportOnly(const char* name) noexcept{return AdrNdkFind(kEntries,name)!=nullptr;}
