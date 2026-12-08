#pragma once
// libbinder's IInterface/BnInterface for the media units. Android's media
// framework talks to the media servers through Binder interfaces
// (IMediaExtractor, IMediaSource, IDataSource); with the extractors in the
// app's process (media.stagefright.extractremote false, a configuration
// Android supports) the same objects are called directly. This keeps the
// original interface declarations (libmedia's headers) and gives them an
// in-process Binder: no IBinder object, no transactions, no proxies (a
// remote reference can never arrive: asInterface/interface_cast give null).
#include <utils/Errors.h>
#include <utils/RefBase.h>
#include <utils/String16.h>
#include <utils/String8.h>
#include <utils/StrongPointer.h>
#include <binder/Parcel.h>  // the Parcel bridge of art/framework/windows/sqlite

namespace android {

class IBinder : public virtual RefBase {
public:
    enum { FIRST_CALL_TRANSACTION = 0x00000001, LAST_CALL_TRANSACTION = 0x00ffffff, FLAG_ONEWAY = 0x00000001 };
    // Death notifications of a remote process (none here: nothing is remote).
    class DeathRecipient : public virtual RefBase {
    public:
        virtual void binderDied(const wp<IBinder>& who) = 0;
    };
    virtual ~IBinder() {}
};

class BBinder : public IBinder {
public:
    virtual status_t onTransact(uint32_t /*code*/, const Parcel& /*data*/, Parcel* /*reply*/, uint32_t /*flags*/ = 0) {
        return UNKNOWN_TRANSACTION;
    }
};

class IInterface : public virtual RefBase {
public:
    IInterface() {}
    static sp<IBinder> asBinder(const IInterface*) { return nullptr; }
    static sp<IBinder> asBinder(const sp<IInterface>&) { return nullptr; }
protected:
    virtual ~IInterface() {}
};

template <typename INTERFACE>
class BnInterface : public INTERFACE, public BBinder {
public:
    virtual const String16& getInterfaceDescriptor() const { return INTERFACE::descriptor(); }
protected:
    virtual ~BnInterface() {}
};

template <typename INTERFACE>
class BpInterface : public INTERFACE {
public:
    explicit BpInterface(const sp<IBinder>& remote) : mRemote(remote) {}
protected:
    IBinder* remote() const { return mRemote.get(); }
private:
    sp<IBinder> mRemote;
};

template <typename INTERFACE>
inline sp<INTERFACE> interface_cast(const sp<IBinder>&) { return nullptr; }

}  // namespace android

#define DECLARE_META_INTERFACE(INTERFACE)                                              \
public:                                                                                \
    static const ::android::String16& descriptor() {                                   \
        static const ::android::String16 name("android.media.I" #INTERFACE);          \
        return name;                                                                   \
    }                                                                                  \
    static ::android::sp<I##INTERFACE> asInterface(const ::android::sp<::android::IBinder>&) { \
        return nullptr;                                                                \
    }                                                                                  \
    virtual const ::android::String16& getInterfaceDescriptor() const { return descriptor(); } \
    I##INTERFACE() {}                                                                  \
    virtual ~I##INTERFACE() {}

#define IMPLEMENT_META_INTERFACE(INTERFACE, NAME)
