// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// ------------------------------------------------------------------ inotify
// Included by bionic_runtime.cpp. inotify_init1, inotify_add_watch and
// inotify_rm_watch for the app's native code, from Windows directory change
// notifications (ReadDirectoryChangesW, on the process's thread pool), with the
// same mapping as the Java side's (framework_fileobserver.cpp): added -> CREATE,
// removed -> DELETE, modified -> MODIFY then CLOSE_WRITE, renamed ->
// MOVED_FROM/MOVED_TO with a shared cookie. A watched file is watched through its
// folder. Not reported, as Windows does not tell: OPEN, ACCESS, CLOSE_NOWRITE and
// ATTRIB. Flutter's Directory.watch needs it (the owner's report 34, Otzaria).
constexpr uint32_t kInModify=0x2,kInCloseWrite=0x8,kInMovedFrom=0x40,kInMovedTo=0x80,kInCreate=0x100,kInDelete=0x200,kInDeleteSelf=0x400,
    kInMoveSelf=0x800,kInOverflow=0x4000,kInIgnored=0x8000,kInOnlyDir=0x01000000,kInMaskCreate=0x10000000,kInMaskAdd=0x20000000,kInIsDir=0x40000000,
    kInOneshot=0x80000000,kInAllEvents=0xfff;
struct LinuxInotifyEvent {int32_t wd;uint32_t mask,cookie,len;};
// What waits to be read. A callback keeps it alive; the watches belong to Notify alone.
struct NotifyQueue {
    std::mutex lock;std::deque<std::string> events;size_t bytes=0;uint64_t arrivals=0;
    void put(int32_t wd,uint32_t mask,uint32_t cookie,const std::string& name) {
        std::lock_guard<std::mutex> guard(lock);
        const size_t room=name.empty()?0:(name.size()/16+1)*16;  // the name, its end, and padding
        LinuxInotifyEvent e{wd,mask,cookie,static_cast<uint32_t>(room)};
        if(events.size()>=16384)e={-1,kInOverflow,0,0};
        std::string event(reinterpret_cast<const char*>(&e),sizeof e);
        if(e.len){event+=name;event.resize(sizeof e+room,'\0');}
        if(!events.empty() && events.back()==event)return;  // as Linux: the same event again is one
        bytes+=event.size();events.push_back(std::move(event));++arrivals;
    }
};
struct NotifyWatch {
    std::shared_ptr<NotifyQueue> queue;int32_t wd=0;std::wstring path,folder,file;  // file: a watched file's name in folder
    std::mutex lock;std::condition_variable idle;uint32_t mask=0;bool stopped=false,pending=false,gone=false;
    HANDLE handle=INVALID_HANDLE_VALUE;PTP_IO io=nullptr;OVERLAPPED overlapped{};uint32_t cookie=0;
    std::vector<std::wstring> folders;  // the folders in it by name: a removed one is told as a folder
    alignas(DWORD) unsigned char buffer[16384];
    bool arm() {  // lock held
        overlapped={};StartThreadpoolIo(io);pending=true;
        if(ReadDirectoryChangesW(handle,buffer,sizeof buffer,FALSE,FILE_NOTIFY_CHANGE_FILE_NAME|FILE_NOTIFY_CHANGE_DIR_NAME|FILE_NOTIFY_CHANGE_LAST_WRITE|
            FILE_NOTIFY_CHANGE_SIZE,nullptr,&overlapped,nullptr))return true;
        CancelThreadpoolIo(io);pending=false;return false;
    }
    void tell(uint32_t event,uint32_t extra,uint32_t with,const std::string& name){if(mask&event)queue->put(wd,event|extra,with,name);}
    void end(uint32_t event){tell(event,0,0,{});queue->put(wd,kInIgnored,0,{});gone=true;}  // lock held
    void read_changes(DWORD bytes);
    void stop();  // not from a callback
    ~NotifyWatch(){stop();}
};
void NotifyWatch::read_changes(DWORD bytes) {
    if(!bytes){queue->put(-1,kInOverflow,0,{});return;}
    for(size_t at=0;!gone && at+offsetof(FILE_NOTIFY_INFORMATION,FileName)<=bytes;) {
        const auto* info=reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(buffer+at);
        std::wstring name(info->FileName,info->FileNameLength/sizeof(wchar_t));
        if(!file.empty()) {
            if(CompareStringOrdinal(name.c_str(),-1,file.c_str(),-1,TRUE)==CSTR_EQUAL) {
                if(info->Action==FILE_ACTION_MODIFIED){tell(kInModify,0,0,{});tell(kInCloseWrite,0,0,{});}
                else if(info->Action==FILE_ACTION_REMOVED)end(kInDeleteSelf);
                else if(info->Action==FILE_ACTION_RENAMED_OLD_NAME)end(kInMoveSelf);  // (Linux follows the file to its new name)
            }
        } else {
            const auto known=std::find(folders.begin(),folders.end(),name);bool dir=known!=folders.end();
            if(info->Action==FILE_ACTION_REMOVED || info->Action==FILE_ACTION_RENAMED_OLD_NAME){if(dir)folders.erase(known);}
            else {
                const DWORD attributes=GetFileAttributesW((folder+L'\\'+name).c_str());
                if(attributes!=INVALID_FILE_ATTRIBUTES){const bool is=attributes&FILE_ATTRIBUTE_DIRECTORY;if(is && !dir)folders.push_back(name);dir=is;}
            }
            adr_system_path::guest_characters(name);
            const std::string guest=narrow(name.c_str());const uint32_t extra=dir?kInIsDir:0;
            switch(info->Action) {
            case FILE_ACTION_ADDED:tell(kInCreate,extra,0,guest);break;
            case FILE_ACTION_REMOVED:tell(kInDelete,extra,0,guest);break;
            case FILE_ACTION_MODIFIED:if(!dir){tell(kInModify,0,0,guest);tell(kInCloseWrite,0,0,guest);}break;  // a folder: something in it changed
            case FILE_ACTION_RENAMED_OLD_NAME:{static std::atomic<uint32_t> cookies{0};cookie=++cookies;tell(kInMovedFrom,extra,cookie,guest);break;}
            case FILE_ACTION_RENAMED_NEW_NAME:tell(kInMovedTo,extra,cookie,guest);break;
            default:break;
            }
        }
        if(!info->NextEntryOffset)break;
        at+=info->NextEntryOffset;
    }
}
void CALLBACK notify_change(PTP_CALLBACK_INSTANCE,PVOID context,PVOID,ULONG result,ULONG_PTR bytes,PTP_IO) {
    auto& w=*static_cast<NotifyWatch*>(context);
    {
        std::lock_guard<std::mutex> guard(w.lock);w.pending=false;
        if(!w.stopped) {
            size_t before;{std::lock_guard<std::mutex> q(w.queue->lock);before=w.queue->events.size();}
            if(result==NO_ERROR)w.read_changes(static_cast<DWORD>(bytes));
            else w.end(kInDeleteSelf);  // the folder is gone
            if((w.mask&kInOneshot) && !w.gone){std::unique_lock<std::mutex> q(w.queue->lock);const bool told=w.queue->events.size()>before;q.unlock();if(told)w.end(0);}
            if(!w.gone && !w.arm())w.end(kInDeleteSelf);
        }
        w.idle.notify_all();
    }
    notify_ready();
}
void NotifyWatch::stop() {
    {
        std::unique_lock<std::mutex> guard(lock);stopped=true;
        if(pending){CancelIoEx(handle,&overlapped);idle.wait(guard,[&]{return !pending;});}
    }
    if(io){WaitForThreadpoolIoCallbacks(io,FALSE);CloseThreadpoolIo(io);io=nullptr;}
    if(handle!=INVALID_HANDLE_VALUE){CloseHandle(handle);handle=INVALID_HANDLE_VALUE;}
}
struct Notify {
    std::shared_ptr<NotifyQueue> queue=std::make_shared<NotifyQueue>();
    std::mutex lock;std::map<int32_t,std::shared_ptr<NotifyWatch>> watches;int32_t next=0;
};
uint32_t notify_readiness(Notify& n){std::lock_guard<std::mutex> guard(n.queue->lock);return n.queue->events.empty()?0:kPOLLIN|kPOLLRDNORM;}
int64_t notify_read(File& f,uint8_t* buffer,size_t n) {
    NotifyQueue& q=*f.notify->queue;
    for(;;) {
        const uint64_t seen=ready_generation();
        {
            std::lock_guard<std::mutex> guard(q.lock);size_t done=0;
            while(!q.events.empty() && q.events.front().size()<=n-done) {
                std::memcpy(buffer+done,q.events.front().data(),q.events.front().size());
                done+=q.events.front().size();q.bytes-=q.events.front().size();q.events.pop_front();
            }
            if(done)return static_cast<int64_t>(done);
            if(!q.events.empty())return -kEINVAL;  // no room for the first one
        }
        if(f.status&kO_NONBLOCK)return -kEAGAIN;
        wait_change(seen,-1);
    }
}
int64_t notify_init(int64_t flags) {
    if(flags&~static_cast<int64_t>(kO_NONBLOCK|kO_CLOEXEC))return -kEINVAL;
    auto f=std::make_shared<File>();f->kind=Kind::notify;f->status=static_cast<int>(flags&kO_NONBLOCK);f->notify=std::make_shared<Notify>();
    return install(std::move(f),flags&kO_CLOEXEC);
}
int64_t notify_add(int64_t fd,const char* path,uint32_t mask) {
    if(!(mask&(kInAllEvents|0x2000)) || ((mask&kInMaskAdd) && (mask&kInMaskCreate)))return -kEINVAL;
    Slot s=slot_of(fd);if(!valid(s))return -kEBADF;
    if(!s.file || s.file->kind!=Kind::notify)return -kEINVAL;
    std::wstring host;if(int64_t r=resolve(-100 /*AT_FDCWD*/,path,host))return r;
    while(host.size()>3 && host.back()==L'\\')host.pop_back();
    const DWORD attributes=GetFileAttributesW(host.c_str());if(attributes==INVALID_FILE_ATTRIBUTES)return -linux_error(GetLastError());
    const bool dir=attributes&FILE_ATTRIBUTE_DIRECTORY;if((mask&kInOnlyDir) && !dir)return -kENOTDIR;
    const uint32_t wanted=mask&(kInAllEvents|kInOneshot);
    Notify& n=*s.file->notify;std::lock_guard<std::mutex> guard(n.lock);
    for(auto& [wd,w]:n.watches) {
        std::lock_guard<std::mutex> own(w->lock);
        if(w->gone || CompareStringOrdinal(w->path.c_str(),-1,host.c_str(),-1,TRUE)!=CSTR_EQUAL)continue;
        if(mask&kInMaskCreate)return -kEEXIST;
        w->mask=(mask&kInMaskAdd)?w->mask|wanted:wanted;return wd;
    }
    if(n.watches.size()>=8192)return -kENOSPC;
    auto w=std::make_shared<NotifyWatch>();w->queue=n.queue;w->path=host;w->folder=host;w->mask=wanted;w->wd=n.next+1;
    if(!dir) {
        const auto slash=host.find_last_of(L'\\');if(slash==std::wstring::npos)return -kENOENT;
        w->file=host.substr(slash+1);w->folder.resize(slash);
    }
    w->handle=CreateFileW(w->folder.c_str(),FILE_LIST_DIRECTORY,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OVERLAPPED,nullptr);
    if(w->handle==INVALID_HANDLE_VALUE)return -linux_error(GetLastError());
    w->io=CreateThreadpoolIo(w->handle,notify_change,w.get(),nullptr);if(!w->io)return -kENOMEM;
    {
        std::lock_guard<std::mutex> own(w->lock);
        if(!w->arm())return -linux_error(GetLastError());
        WIN32_FIND_DATAW data;HANDLE find=dir?FindFirstFileW((w->folder+L"\\*").c_str(),&data):INVALID_HANDLE_VALUE;
        if(find!=INVALID_HANDLE_VALUE) {
            do {
                const std::wstring name=data.cFileName;
                if((data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) && name!=L"." && name!=L"..")w->folders.push_back(name);
            } while(FindNextFileW(find,&data));
            FindClose(find);
        }
    }
    n.watches[++n.next]=w;return n.next;
}
int64_t notify_remove(int64_t fd,int32_t wd) {
    Slot s=slot_of(fd);if(!valid(s))return -kEBADF;
    if(!s.file || s.file->kind!=Kind::notify)return -kEINVAL;
    std::shared_ptr<NotifyWatch> w;
    {
        std::lock_guard<std::mutex> guard(s.file->notify->lock);auto it=s.file->notify->watches.find(wd);
        if(it==s.file->notify->watches.end())return -kEINVAL;
        w=std::move(it->second);s.file->notify->watches.erase(it);
    }
    w->stop();
    if(w->gone)return -kEINVAL;  // it had ended by itself
    w->queue->put(wd,kInIgnored,0,{});notify_ready();return 0;
}
