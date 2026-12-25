// SPDX-License-Identifier: Apache-2.0
// A4 fixture (art/windows/NDK-HOST.md, "Native gaps"): what real apps' native
// code needs from the kernel beyond files and threads, through the original
// bionic libc.so: sockets (TCP and UDP over IPv4 and IPv6 loopback, AF_UNIX),
// readiness (poll, ppoll, select, epoll, eventfd, pipes) with a native event
// loop, record locks (POSIX and OFD, threads contending) and SQLite in WAL
// mode, and signal delivery to handlers (SIGSEGV, SIGBUS, SIGFPE, SIGILL with
// SA_SIGINFO and a ucontext; siglongjmp out of the handler or return to the
// faulting code; sigaltstack; raise and pthread_kill to the calling thread).
// Like fixturelibc.c, every section writes only what must be the same on any
// correct Android 16 x86_64 system (no addresses, ports, times or paths) and
// the result is each section's FNV-1a hash: CI runs it under Google's linker64
// and libc.so on Linux (scripts/bionic-libc-compare.py) and pins the result;
// the Windows probe and product run require it exactly.
// fixture_sys_internet() is separate (not hashed): Android's connectivity
// check host through getaddrinfo (netd's DNS proxy) and a TCP request.
#define _GNU_SOURCE
#include <jni.h>
#include <arpa/inet.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>
#include "sqlite3.h"

#if defined(__arm__)
// F_OFD_* take the 64-bit structure on every 32-bit system, so the suite uses it (and its commands) throughout.
#define flock flock64
#undef F_GETLK
#undef F_SETLK
#undef F_SETLKW
#define F_GETLK F_GETLK64
#define F_SETLK F_SETLK64
#define F_SETLKW F_SETLKW64
#endif

struct text {char* data;size_t length,capacity;};
static void add(struct text* t,const char* format,...) {
    char line[1024];va_list ap;va_start(ap,format);int n=vsnprintf(line,sizeof line,format,ap);va_end(ap);
    if(n<0)return;
    if((size_t)n>=sizeof line)n=sizeof line-1;
    if(t->length+n+2>t->capacity){size_t c=t->capacity?t->capacity*2:4096;while(c<t->length+n+2)c*=2;t->data=realloc(t->data,c);t->capacity=c;}
    memcpy(t->data+t->length,line,n);t->length+=n;t->data[t->length++]='\n';t->data[t->length]=0;
    // FIXTURE_SYS_TRACE=1 (diagnostics): each line on stderr as it is written, so a hang shows where.
    static int trace=-1;if(trace<0)trace=getenv("FIXTURE_SYS_TRACE")!=NULL;
    if(trace){write(2,line,(size_t)n);write(2,"\n",1);}
}
static void append(struct text* t,const char* data,size_t n) {
    if(t->length+n+1>t->capacity){size_t c=t->capacity?t->capacity*2:4096;while(c<t->length+n+1)c*=2;t->data=realloc(t->data,c);t->capacity=c;}
    memcpy(t->data+t->length,data,n);t->length+=n;t->data[t->length]=0;
}
static uint64_t fnv(const char* s,size_t n){uint64_t h=1469598103934665603ULL;for(size_t i=0;i<n;++i){h^=(unsigned char)s[i];h*=1099511628211ULL;}return h;}
static int64_t now_ms(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (int64_t)t.tv_sec*1000+t.tv_nsec/1000000;}
static void sleep_ms(int ms){struct timespec t={ms/1000,(ms%1000)*1000000L};nanosleep(&t,NULL);}
// errno as its name, so the text is the same wherever strerror's wording would differ.
static const char* en(int e) {
    switch(e) {
    case 0:return "0";case EAGAIN:return "EAGAIN";case EINPROGRESS:return "EINPROGRESS";case ECONNREFUSED:return "ECONNREFUSED";
    case EBADF:return "EBADF";case EINVAL:return "EINVAL";case EEXIST:return "EEXIST";case ENOENT:return "ENOENT";case EPERM:return "EPERM";
    case EPIPE:return "EPIPE";case ENOTCONN:return "ENOTCONN";case EISCONN:return "EISCONN";case EADDRINUSE:return "EADDRINUSE";
    case ENOTSOCK:return "ENOTSOCK";case EOPNOTSUPP:return "EOPNOTSUPP";case EAFNOSUPPORT:return "EAFNOSUPPORT";case EACCES:return "EACCES";
    case EDEADLK:return "EDEADLK";case ESPIPE:return "ESPIPE";case ETIMEDOUT:return "ETIMEDOUT";case ECONNRESET:return "ECONNRESET";
    case EMSGSIZE:return "EMSGSIZE";case ENOPROTOOPT:return "ENOPROTOOPT";case EPROTOTYPE:return "EPROTOTYPE";case EFAULT:return "EFAULT";
    default:{static char b[8][16];static unsigned next;char* s=b[next++%8];snprintf(s,16,"errno%d",e);return s;}  // (no ELF TLS here: libfixturetls.so tests it)
    }
}
#define R(call) ({errno=0;long r_=(long)(call);r_<0?-errno:r_;})

// ---------------------------------------------------------------- sockets
struct peer {int fd;size_t bytes;uint32_t sum;int ok;};
static void* tcp_sender(void* argument) {
    struct peer* p=argument;unsigned char block[4096];size_t sent=0;
    while(sent<p->bytes) {
        size_t n=p->bytes-sent<sizeof block?p->bytes-sent:sizeof block;
        for(size_t i=0;i<n;++i)block[i]=(unsigned char)((sent+i)*7+3);
        ssize_t r=send(p->fd,block,n,MSG_NOSIGNAL);if(r<=0)return NULL;sent+=(size_t)r;
    }
    p->ok=1;return NULL;
}
// A TCP round trip over the loopback of `family`: a non-blocking connect, accept4, 256 KiB one
// way from a second thread, a reply, half-close, peek and readiness as Linux reports them.
static void tcp_round_trip(struct text* t,int family) {
    const char* name=family==AF_INET?"tcp4":"tcp6";
    struct sockaddr_storage a;memset(&a,0,sizeof a);socklen_t alen;
    if(family==AF_INET){struct sockaddr_in* v=(struct sockaddr_in*)&a;v->sin_family=AF_INET;v->sin_addr.s_addr=htonl(INADDR_LOOPBACK);alen=sizeof *v;}
    else{struct sockaddr_in6* v=(struct sockaddr_in6*)&a;v->sin6_family=AF_INET6;v->sin6_addr=in6addr_loopback;alen=sizeof *v;}
    int server=socket(family,SOCK_STREAM|SOCK_CLOEXEC,0);
    add(t,"%s socket=%d",name,server>=0);
    if(server<0){add(t,"%s socket errno=%s",name,en(errno));return;}
    int one=1;add(t,"%s reuseaddr=%ld",name,R(setsockopt(server,SOL_SOCKET,SO_REUSEADDR,&one,sizeof one)));
    {long b1=R(bind(server,(struct sockaddr*)&a,alen));long l1=R(listen(server,8));add(t,"%s bind=%ld listen=%ld",name,b1,l1);}
    struct sockaddr_storage bound;socklen_t blen=sizeof bound;getsockname(server,(struct sockaddr*)&bound,&blen);
    const int port=family==AF_INET?ntohs(((struct sockaddr_in*)&bound)->sin_port):ntohs(((struct sockaddr_in6*)&bound)->sin6_port);
    add(t,"%s getsockname len=%u family_ok=%d port_ok=%d",name,(unsigned)blen,bound.ss_family==family,port>0);
    int type=0;socklen_t tl=sizeof type;getsockopt(server,SOL_SOCKET,SO_TYPE,&type,&tl);
    int acc=0;socklen_t al=sizeof acc;getsockopt(server,SOL_SOCKET,SO_ACCEPTCONN,&acc,&al);
    add(t,"%s so_type=%d acceptconn=%d",name,type,acc);
    // Nothing to accept yet (non-blocking accept4 on a non-blocking listener).
    int flags=fcntl(server,F_GETFL);fcntl(server,F_SETFL,flags|O_NONBLOCK);
    add(t,"%s accept-empty=%s",name,en(-(int)R(accept4(server,NULL,NULL,0))));
    fcntl(server,F_SETFL,flags);
    int client=socket(family,SOCK_STREAM|SOCK_NONBLOCK,0);
    long c=R(connect(client,(struct sockaddr*)&bound,blen));
    add(t,"%s connect-nonblocking=%s",name,c==0||c==-EINPROGRESS?"started":en((int)-c));
    struct pollfd p={client,POLLOUT,0};int pr=poll(&p,1,10000);
    add(t,"%s poll-connect=%d revents=%#x",name,pr,p.revents&(POLLOUT|POLLERR|POLLHUP));
    int err=-1;socklen_t el=sizeof err;getsockopt(client,SOL_SOCKET,SO_ERROR,&err,&el);add(t,"%s so_error=%d",name,err);
    add(t,"%s connect-again=%s",name,en(-(int)R(connect(client,(struct sockaddr*)&bound,blen))));
    struct sockaddr_storage from;socklen_t flen=sizeof from;
    int accepted=accept4(server,(struct sockaddr*)&from,&flen,SOCK_CLOEXEC);
    add(t,"%s accept4=%d peer_family_ok=%d fd_cloexec=%d",name,accepted>=0,from.ss_family==family,(fcntl(accepted,F_GETFD)&FD_CLOEXEC)!=0);
    struct sockaddr_storage local,remote;socklen_t ll=sizeof local,rl=sizeof remote;
    getsockname(client,(struct sockaddr*)&local,&ll);getpeername(accepted,(struct sockaddr*)&remote,&rl);
    add(t,"%s peer-matches=%d",name,ll==rl && memcmp(&local,&remote,ll)==0);
    int nodelay=1;setsockopt(client,IPPROTO_TCP,TCP_NODELAY,&nodelay,sizeof nodelay);nodelay=0;socklen_t nl=sizeof nodelay;
    getsockopt(client,IPPROTO_TCP,TCP_NODELAY,&nodelay,&nl);add(t,"%s nodelay=%d",name,nodelay!=0);
    // The client back to blocking; 256 KiB from a second thread.
    fcntl(client,F_SETFL,fcntl(client,F_GETFL)&~O_NONBLOCK);
    struct peer sender={client,262144,0,0};pthread_t thread;pthread_create(&thread,NULL,tcp_sender,&sender);
    size_t got=0;uint32_t sum=0;int bad=0;unsigned char buffer[3000];
    while(got<sender.bytes){ssize_t r=recv(accepted,buffer,sizeof buffer,0);if(r<=0)break;for(ssize_t i=0;i<r;++i){if(buffer[i]!=(unsigned char)((got+i)*7+3))++bad;sum=sum*31+buffer[i];}got+=(size_t)r;}
    pthread_join(thread,NULL);
    add(t,"%s stream bytes=%zu bad=%d sum=%08x sender=%d",name,got,bad,sum,sender.ok);
    // Empty: MSG_DONTWAIT gives EAGAIN; then a reply, peeked and read with MSG_WAITALL.
    add(t,"%s recv-empty=%s",name,en(-(int)R(recv(client,buffer,sizeof buffer,MSG_DONTWAIT))));
    add(t,"%s send-reply=%ld",name,R(send(accepted,"pong-reply",10,0)));
    char peek[16]={0};add(t,"%s peek=%ld [%.4s]",name,R(recv(client,peek,4,MSG_PEEK)),peek);
    char all[16]={0};add(t,"%s waitall=%ld [%s]",name,R(recv(client,all,10,MSG_WAITALL)),all);
    // Half-close: the server's FIN reads as end of stream, POLLIN|POLLRDHUP (no POLLHUP yet).
    add(t,"%s shutdown=%ld",name,R(shutdown(accepted,SHUT_WR)));
    struct pollfd h={client,POLLIN|POLLRDHUP,0};poll(&h,1,10000);
    add(t,"%s after-fin revents=%#x read=%ld",name,h.revents,R(recv(client,buffer,sizeof buffer,0)));
    add(t,"%s client-still-writes=%ld",name,R(send(client,"x",1,MSG_NOSIGNAL)));
    char x=0;add(t,"%s server-reads=%ld",name,R(recv(accepted,&x,1,0)));
    {long c1=R(close(client));long c2=R(close(accepted));long c3=R(close(server));add(t,"%s close=%ld,%ld,%ld",name,c1,c2,c3);}
}
// UDP over 127.0.0.1: sendto/recvfrom with the sender's address, a connected socket, a datagram
// larger than the buffer (MSG_TRUNC in recvmsg's flags), message boundaries kept.
static void udp_datagrams(struct text* t) {
    int a=socket(AF_INET,SOCK_DGRAM,0),b=socket(AF_INET,SOCK_DGRAM|SOCK_NONBLOCK,0);
    struct sockaddr_in la={0};la.sin_family=AF_INET;la.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    struct sockaddr_in lb=la;
    {long b1=R(bind(a,(struct sockaddr*)&la,sizeof la));long b2=R(bind(b,(struct sockaddr*)&lb,sizeof lb));add(t,"udp bind=%ld,%ld",b1,b2);}
    socklen_t l=sizeof la;getsockname(a,(struct sockaddr*)&la,&l);l=sizeof lb;getsockname(b,(struct sockaddr*)&lb,&l);
    char buffer[64];
    add(t,"udp recv-empty=%s",en(-(int)R(recv(b,buffer,sizeof buffer,0))));
    {long s1=R(sendto(a,"first",5,0,(struct sockaddr*)&lb,sizeof lb));long s2=R(sendto(a,"second!",7,0,(struct sockaddr*)&lb,sizeof lb));add(t,"udp sendto=%ld,%ld",s1,s2);}
    struct pollfd p={b,POLLIN,0};{int pr=poll(&p,1,10000);add(t,"udp poll=%d revents=%#x",pr,p.revents);}
    struct sockaddr_in from;socklen_t fl=sizeof from;memset(buffer,0,sizeof buffer);
    long n=R(recvfrom(b,buffer,sizeof buffer,0,(struct sockaddr*)&from,&fl));
    add(t,"udp recvfrom=%ld [%s] from_len=%u from_is_sender=%d",n,buffer,(unsigned)fl,from.sin_port==la.sin_port && from.sin_addr.s_addr==la.sin_addr.s_addr);
    poll(&p,1,10000);
    char small[4];struct iovec v={small,sizeof small};struct msghdr m={0};m.msg_iov=&v;m.msg_iovlen=1;
    n=R(recvmsg(b,&m,0));add(t,"udp truncated=%ld trunc_flag=%d [%.4s]",n,(m.msg_flags&MSG_TRUNC)!=0,small);
    {long c1=R(connect(b,(struct sockaddr*)&la,sizeof la));long s1=R(send(b,"reply",5,0));add(t,"udp connect=%ld send=%ld",c1,s1);}
    memset(buffer,0,sizeof buffer);add(t,"udp reply=%ld [%s]",R(recv(a,buffer,sizeof buffer,0)),buffer);
    struct sockaddr_in peer;socklen_t pl=sizeof peer;getpeername(b,(struct sockaddr*)&peer,&pl);add(t,"udp peer_is_a=%d",peer.sin_port==la.sin_port);
    close(a);close(b);
}
// A refused connection: a port nobody listens on (bound, then closed).
static void refused(struct text* t) {
    int s=socket(AF_INET,SOCK_STREAM,0);struct sockaddr_in a={0};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    bind(s,(struct sockaddr*)&a,sizeof a);socklen_t l=sizeof a;getsockname(s,(struct sockaddr*)&a,&l);close(s);
    s=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK,0);
    long r=R(connect(s,(struct sockaddr*)&a,sizeof a));
    struct pollfd p={s,POLLOUT,0};int pr=r==-EINPROGRESS?poll(&p,1,15000):1;
    int err=0;socklen_t el=sizeof err;getsockopt(s,SOL_SOCKET,SO_ERROR,&err,&el);
    add(t,"refused poll=%d error=%s pollerr=%d",pr,r==-EINPROGRESS?en(err):en((int)-r),r==-EINPROGRESS?(p.revents&POLLERR)!=0:1);
    close(s);
}
// Numeric name resolution (in libc, no resolver involved) and address text.
static void numeric(struct text* t) {
    struct addrinfo hints={0},*r=NULL;hints.ai_flags=AI_NUMERICHOST|AI_NUMERICSERV;hints.ai_socktype=SOCK_STREAM;
    int e=getaddrinfo("127.0.0.1","8080",&hints,&r);
    if(!e && r){char h[64];struct sockaddr_in* v=(struct sockaddr_in*)r->ai_addr;inet_ntop(AF_INET,&v->sin_addr,h,sizeof h);
        add(t,"gai4=%d family=%d socktype=%d protocol=%d addrlen=%u host=%s port=%d",e,r->ai_family,r->ai_socktype,r->ai_protocol,(unsigned)r->ai_addrlen,h,ntohs(v->sin_port));}
    else add(t,"gai4=%d",e);
    if(r)freeaddrinfo(r);r=NULL;hints.ai_family=AF_INET6;
    e=getaddrinfo("::1","443",&hints,&r);
    if(!e && r){char h[64];struct sockaddr_in6* v=(struct sockaddr_in6*)r->ai_addr;inet_ntop(AF_INET6,&v->sin6_addr,h,sizeof h);
        add(t,"gai6=%d family=%d addrlen=%u host=%s port=%d",e,r->ai_family,(unsigned)r->ai_addrlen,h,ntohs(v->sin6_port));}
    else add(t,"gai6=%d",e);
    if(r)freeaddrinfo(r);
    add(t,"gai-bad-numeric=%d",getaddrinfo("not a number","80",&hints,&r));
}
// AF_UNIX: socketpair (stream and seqpacket boundaries), an abstract-name server, errors.
static void unix_sockets(struct text* t) {
    int sv[2];add(t,"unix socketpair=%ld",R(socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,sv)));
    {long w1=R(write(sv[0],"abc",3));long w2=R(write(sv[0],"defg",4));add(t,"unix write=%ld,%ld",w1,w2);}
    char b[32]={0};add(t,"unix stream-read=%ld [%s]",R(read(sv[1],b,sizeof b)),b);
    struct ucred cred;memset(&cred,0,sizeof cred);socklen_t cl=sizeof cred;{long g=R(getsockopt(sv[0],SOL_SOCKET,SO_PEERCRED,&cred,&cl));add(t,"unix peercred=%ld same_pid=%d",g,cred.pid==getpid());}
    add(t,"unix close=%ld",R(close(sv[0])));
    struct pollfd p={sv[1],POLLIN|POLLOUT|POLLRDHUP,0};{int pr=poll(&p,1,0);add(t,"unix peer-closed poll=%d revents=%#x",pr,p.revents);}
    add(t,"unix read-eof=%ld",R(read(sv[1],b,sizeof b)));
    add(t,"unix write-epipe=%s",en(-(int)R(send(sv[1],"z",1,MSG_NOSIGNAL))));
    close(sv[1]);
    add(t,"unix seqpacket=%ld",R(socketpair(AF_UNIX,SOCK_SEQPACKET,0,sv)));
    send(sv[0],"one",3,0);send(sv[0],"two-two",7,0);
    memset(b,0,sizeof b);long n1=R(recv(sv[1],b,sizeof b,0));char c[32]={0};long n2=R(recv(sv[1],c,sizeof c,0));
    add(t,"unix messages=%ld [%s] %ld [%s]",n1,b,n2,c);
    close(sv[0]);close(sv[1]);
    // An abstract-name server.
    struct sockaddr_un a={0};a.sun_family=AF_UNIX;const char name[]="\0androdos-fixture-sys";memcpy(a.sun_path,name,sizeof name-1);
    socklen_t alen=(socklen_t)(offsetof(struct sockaddr_un,sun_path)+sizeof name-1);
    int server=socket(AF_UNIX,SOCK_STREAM,0);
    {long b1=R(bind(server,(struct sockaddr*)&a,alen));long l1=R(listen(server,4));add(t,"unix bind=%ld listen=%ld",b1,l1);}
    int dup_server=socket(AF_UNIX,SOCK_STREAM,0);add(t,"unix bind-again=%s",en(-(int)R(bind(dup_server,(struct sockaddr*)&a,alen))));close(dup_server);
    int client=socket(AF_UNIX,SOCK_STREAM,0);add(t,"unix connect=%ld",R(connect(client,(struct sockaddr*)&a,alen)));
    int conn=accept(server,NULL,NULL);add(t,"unix accept=%d",conn>=0);
    struct sockaddr_un peer;socklen_t pl=sizeof peer;getpeername(client,(struct sockaddr*)&peer,&pl);
    add(t,"unix peername len=%u abstract=%d",(unsigned)pl,pl>2 && peer.sun_path[0]==0 && memcmp(peer.sun_path+1,name+1,sizeof name-2)==0);
    add(t,"unix send=%ld",R(send(client,"hello unix",10,0)));memset(b,0,sizeof b);{long n=R(recv(conn,b,sizeof b,0));add(t,"unix recv=%ld [%s]",n,b);}
    close(client);close(conn);close(server);
    int lost=socket(AF_UNIX,SOCK_STREAM,0);
    add(t,"unix connect-gone=%s",en(-(int)R(connect(lost,(struct sockaddr*)&a,alen))));
    struct sockaddr_un path={0};path.sun_family=AF_UNIX;strcpy(path.sun_path,"/data/androdos-fixture-no-such-socket");
    add(t,"unix connect-no-path=%s",en(-(int)R(connect(lost,(struct sockaddr*)&path,sizeof path))));
    close(lost);
    add(t,"notsock=%s",en(-(int)R(listen(0,1))));
    add(t,"socketpair-inet=%s",en(-(int)R(socketpair(AF_INET,SOCK_STREAM,0,sv))));
}
// AF_UNIX names and ancillary data: a name bound but not listening, the backlog, a path's socket
// file, the client's own name, timeouts, a listener shut down; descriptors (SCM_RIGHTS), what a
// small buffer or a plain read loses, and the sender's credentials.
static socklen_t unix_name(struct sockaddr_un* a,const char* name) {  // "@name": abstract
    memset(a,0,sizeof *a);a->sun_family=AF_UNIX;strncpy(a->sun_path,name,sizeof a->sun_path-1);
    if(name[0]!='@')return (socklen_t)sizeof *a;
    a->sun_path[0]=0;return (socklen_t)(offsetof(struct sockaddr_un,sun_path)+strlen(name));
}
static long send_fds(int s,const char* data,const int* fds,int count,int type) {
    char control[256];memset(control,0,sizeof control);struct iovec v={(void*)data,strlen(data)};
    struct msghdr m={0};m.msg_iov=&v;m.msg_iovlen=1;m.msg_control=control;m.msg_controllen=CMSG_SPACE(sizeof(int)*(size_t)count);
    struct cmsghdr* c=CMSG_FIRSTHDR(&m);c->cmsg_level=SOL_SOCKET;c->cmsg_type=type;c->cmsg_len=CMSG_LEN(sizeof(int)*(size_t)count);
    memcpy(CMSG_DATA(c),fds,sizeof(int)*(size_t)count);return R(sendmsg(s,&m,MSG_NOSIGNAL));
}
// Receives up to size-1 bytes and the descriptors; what else came is in kinds.
static long receive_fds(int s,char* data,size_t size,size_t room,int* fds,int* count,int flags,char* kinds) {
    char control[256];memset(control,0,sizeof control);memset(data,0,size);struct iovec v={data,size-1};
    struct msghdr m={0};m.msg_iov=&v;m.msg_iovlen=1;m.msg_control=control;m.msg_controllen=room;*count=0;kinds[0]=0;
    const long n=R(recvmsg(s,&m,flags));if(n<0)return n;
    for(struct cmsghdr* c=CMSG_FIRSTHDR(&m);c;c=CMSG_NXTHDR(&m,c)) {
        if(c->cmsg_type==SCM_RIGHTS){*count=(int)((c->cmsg_len-CMSG_LEN(0))/sizeof(int));memcpy(fds,CMSG_DATA(c),sizeof(int)*(size_t)*count);strcat(kinds,"rights ");}
        else if(c->cmsg_type==SCM_CREDENTIALS){struct ucred u;memcpy(&u,CMSG_DATA(c),sizeof u);strcat(kinds,u.pid==getpid() && u.uid==getuid()?"own-credentials ":"credentials ");}
    }
    if(m.msg_flags&MSG_CTRUNC)strcat(kinds,"truncated ");
    return n;
}
static void unix_names(struct text* t,const char* dir) {
    struct sockaddr_un a,p;socklen_t al=unix_name(&a,"@androdos-fixture-names");
    int s=socket(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0),c=socket(AF_UNIX,SOCK_STREAM,0),d=socket(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK,0);
    {long b=R(bind(s,(struct sockaddr*)&a,al));long r=R(connect(c,(struct sockaddr*)&a,al));long again=R(bind(d,(struct sockaddr*)&a,al));
     add(t,"names bind=%ld connect-before-listen=%s bind-again=%s",b,en((int)-r),en((int)-again));}
    add(t,"names listen-unbound=%s",en(-(int)R(listen(d,1))));
    {long l=R(listen(s,0));long r=R(connect(d,(struct sockaddr*)&a,al));int e=socket(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK,0);long full=R(connect(e,(struct sockaddr*)&a,al));close(e);
     add(t,"names listen=%ld connect=%ld backlog-full=%s",l,r,en((int)-full));}
    {int q=socket(AF_UNIX,SOCK_SEQPACKET,0);add(t,"names other-type=%s",en(-(int)R(connect(q,(struct sockaddr*)&a,al))));close(q);}
    {int conn=accept(s,NULL,NULL);struct timeval tv={0,60000};setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof tv);setsockopt(conn,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof tv);
     char b[4];int64_t from=now_ms();long r=R(recv(conn,b,1,0));long r2=R(accept(s,NULL,NULL));int64_t took=now_ms()-from;
     add(t,"names timeouts recv=%s accept=%s waited=%d",en((int)-r),en((int)-r2),took>=110 && took<5000);
     tv.tv_usec=0;setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof tv);tv.tv_usec=20000;setsockopt(conn,SOL_SOCKET,SO_SNDTIMEO,&tv,sizeof tv);
     static char block[65536];long w=0;for(int i=0;i<64 && w>=0;++i)w=R(send(conn,block,sizeof block,MSG_NOSIGNAL));
     add(t,"names send-timeout=%s",en((int)-w));close(conn);}
    {struct sockaddr_un mine;socklen_t ml=unix_name(&mine,"@androdos-fixture-client");long b=R(bind(c,(struct sockaddr*)&mine,ml));long r=R(connect(c,(struct sockaddr*)&a,al));
     struct sockaddr_un from;socklen_t fl=sizeof from;int conn=accept(s,(struct sockaddr*)&from,&fl);
     add(t,"names client-name bind=%ld connect=%ld accept=%d same=%d",b,r,conn>=0,fl==ml && memcmp(&from,&mine,fl)==0);
     struct sockaddr_un got;socklen_t gl=sizeof got;getsockname(conn,(struct sockaddr*)&got,&gl);add(t,"names server-name same=%d",gl==al && memcmp(&got,&a,gl)==0);close(conn);}
    add(t,"names shutdown-listener=%ld accept=%s",R(shutdown(s,SHUT_RDWR)),en(-(int)R(accept(s,NULL,NULL))));
    close(s);close(c);close(d);
    {int u=socket(AF_UNIX,SOCK_STREAM,0);add(t,"names shutdown-unconnected=%ld",R(shutdown(u,SHUT_RDWR)));close(u);}
    // A path: a socket file.
    char path[600];snprintf(path,sizeof path,"%s/sock",dir);unlink(path);unix_name(&p,path);const socklen_t pl=(socklen_t)sizeof p;
    s=socket(AF_UNIX,SOCK_STREAM,0);c=socket(AF_UNIX,SOCK_STREAM,0);
    {long b=R(bind(s,(struct sockaddr*)&p,pl));struct stat st;memset(&st,0,sizeof st);long g=R(stat(path,&st));long o=R(open(path,O_RDONLY));long again=R(bind(c,(struct sockaddr*)&p,pl));
     add(t,"path bind=%ld stat=%ld socket=%d size=%ld open=%s bind-again=%s",b,g,S_ISSOCK(st.st_mode),(long)st.st_size,en((int)-o),en((int)-again));}
    listen(s,4);
    {long r=R(connect(c,(struct sockaddr*)&p,pl));int conn=accept(s,NULL,NULL);struct sockaddr_un peer;socklen_t n=sizeof peer;getpeername(c,(struct sockaddr*)&peer,&n);
     add(t,"path connect=%ld accept=%d peer=%d",r,conn>=0,strcmp(peer.sun_path,path)==0);close(conn);close(c);}
    close(s);c=socket(AF_UNIX,SOCK_STREAM,0);s=socket(AF_UNIX,SOCK_STREAM,0);
    {long r=R(connect(c,(struct sockaddr*)&p,pl));long again=R(bind(s,(struct sockaddr*)&p,pl));long u=R(unlink(path));long gone=R(connect(c,(struct sockaddr*)&p,pl));long b=R(bind(s,(struct sockaddr*)&p,pl));
     add(t,"path after-close connect=%s bind=%s unlink=%ld connect=%s bind=%ld",en((int)-r),en((int)-again),u,en((int)-gone),b);}
    close(s);close(c);unlink(path);
    {int f=open(path,O_CREAT|O_WRONLY,0600);close(f);c=socket(AF_UNIX,SOCK_STREAM,0);add(t,"path not-a-socket=%s",en(-(int)R(connect(c,(struct sockaddr*)&p,pl))));close(c);unlink(path);}
    // Descriptors.
    int sv[2],pe[2],fds[8],count;char b[32],kinds[64];socketpair(AF_UNIX,SOCK_STREAM,0,sv);pipe(pe);
    {long w=R(send(sv[0],"ab",2,0));long x=send_fds(sv[0],"cd",&pe[1],1,SCM_RIGHTS);long y=R(send(sv[0],"ef",2,0));close(pe[1]);
     long n=receive_fds(sv[1],b,sizeof b,sizeof fds,fds,&count,MSG_CMSG_CLOEXEC,kinds);
     add(t,"rights send=%ld,%ld,%ld receive=%ld [%s] count=%d kinds=[%s]",w,x,y,n,b,count,kinds);
     if(count==1){long z=R(write(fds[0],"through",7));int cloexec=fcntl(fds[0],F_GETFD);close(fds[0]);char g[16]={0};long m=R(read(pe[0],g,sizeof g));long e=R(read(pe[0],g+8,4));add(t,"rights write=%ld cloexec=%d read=%ld [%s] end=%ld",z,cloexec,m,g,e);}
     n=receive_fds(sv[1],b,sizeof b,sizeof fds,fds,&count,0,kinds);add(t,"rights then=%ld [%s] count=%d kinds=[%s]",n,b,count,kinds);}
    close(pe[0]);pipe(pe);
    {int two[2]={pe[1],pe[1]};long x=send_fds(sv[0],"two",two,2,SCM_RIGHTS);long n=receive_fds(sv[1],b,sizeof b,CMSG_LEN(sizeof(int)),fds,&count,0,kinds);
     add(t,"rights small-buffer send=%ld receive=%ld count=%d kinds=[%s]",x,n,count,kinds);for(int i=0;i<count;++i)close(fds[i]);
     x=send_fds(sv[0],"lost",&pe[1],1,SCM_RIGHTS);close(pe[1]);memset(b,0,sizeof b);n=R(read(sv[1],b,sizeof b));char g;long e=R(read(pe[0],&g,1));add(t,"rights plain-read send=%ld read=%ld [%s] pipe-end=%ld",x,n,b,e);}
    close(pe[0]);
    {int bad=9999;long x=send_fds(sv[0],"x",&bad,1,SCM_RIGHTS);long y=send_fds(sv[0],"x",&sv[0],1,99);add(t,"rights bad-descriptor=%s bad-type=%s",en((int)-x),en((int)-y));}
    {int on=1;long o=R(setsockopt(sv[1],SOL_SOCKET,SO_PASSCRED,&on,sizeof on));long x=R(send(sv[0],"who",3,0));long n=receive_fds(sv[1],b,sizeof b,sizeof fds,fds,&count,0,kinds);
     add(t,"credentials set=%ld send=%ld receive=%ld kinds=[%s]",o,x,n,kinds);}
    close(sv[0]);close(sv[1]);
}
static void section_net(struct text* t,const char* dir) {
    tcp_round_trip(t,AF_INET);
    tcp_round_trip(t,AF_INET6);
    udp_datagrams(t);
    refused(t);
    numeric(t);
    unix_sockets(t);
    unix_names(t,dir);
}

// ---------------------------------------------------------------- readiness
struct loop_source {int eventfd,pipe_w,unix_w,rounds;};
static void* loop_feeder(void* argument) {
    struct loop_source* s=argument;
    for(int i=0;i<s->rounds;++i) {
        sleep_ms(3);
        uint64_t one=1;write(s->eventfd,&one,8);
        char c=(char)('a'+i%26);write(s->pipe_w,&c,1);
        if(i%2==0)send(s->unix_w,&c,1,0);
    }
    sleep_ms(3);close(s->pipe_w);
    return NULL;
}
static void section_poll(struct text* t,const char* dir) {
    (void)dir;
    int pipefd[2];add(t,"pipe2=%ld",R(pipe2(pipefd,O_CLOEXEC|O_NONBLOCK)));
    struct pollfd p[2]={{pipefd[0],POLLIN,0},{pipefd[1],POLLOUT,0}};
    {int pr=poll(p,2,0);add(t,"poll-empty=%d revents=%#x,%#x",pr,p[0].revents,p[1].revents);}
    char b[128];add(t,"pipe read-empty=%s",en(-(int)R(read(pipefd[0],b,sizeof b))));
    add(t,"pipe write=%ld",R(write(pipefd[1],"ready",5)));
    {int pr=poll(p,1,0);add(t,"poll-data=%d revents=%#x",pr,p[0].revents);}
    add(t,"pipe size=%d",fcntl(pipefd[0],F_GETPIPE_SZ));
    // Fill the pipe: a non-blocking writer stops at 64 KiB with EAGAIN.
    static char big[70000];size_t total=5;long r;
    while((r=R(write(pipefd[1],big,sizeof big)))>0)total+=(size_t)r;
    // (Exactly how much fits depends on the kernel's page-sized pipe buffers: at most 64 KiB.)
    {int pr=poll(p+1,1,0);add(t,"pipe full_ok=%d then=%s poll-out=%d",total>=61440 && total<=65536,en((int)-r),pr);}
    while(read(pipefd[0],big,sizeof big)>0){}
    add(t,"pipe drained poll-out=%d",poll(p+1,1,0));
    add(t,"pipe close-writer=%ld",R(close(pipefd[1])));
    {int pr=poll(p,1,0);short rv=p[0].revents;long n=R(read(pipefd[0],b,sizeof b));add(t,"poll-hup=%d revents=%#x read=%ld",pr,rv,n);}
    close(pipefd[0]);
    // A pipe whose reader is gone: EPIPE (SIGPIPE ignored for this call).
    pipe(pipefd);close(pipefd[0]);
    struct sigaction ign={0},old;ign.sa_handler=SIG_IGN;sigaction(SIGPIPE,&ign,&old);
    struct pollfd w={pipefd[1],POLLOUT,0};
    {int pr=poll(&w,1,0);long n=R(write(pipefd[1],"x",1));add(t,"pipe reader-gone poll=%d revents=%#x write=%s",pr,w.revents,en((int)-n));}
    sigaction(SIGPIPE,&old,NULL);close(pipefd[1]);
    // Timeouts: poll, ppoll and select with nothing ready wait about as long as asked.
    pipe(pipefd);
    int64_t start=now_ms();int pr=poll(p,0,60);int64_t waited=now_ms()-start;
    add(t,"poll-timeout=%d waited_ok=%d",pr,waited>=50 && waited<5000);
    struct pollfd q={pipefd[0],POLLIN,0};struct timespec ts={0,40000000};
    start=now_ms();pr=ppoll(&q,1,&ts,NULL);waited=now_ms()-start;
    add(t,"ppoll-timeout=%d waited_ok=%d",pr,waited>=30 && waited<5000);
    fd_set rd,wr;FD_ZERO(&rd);FD_ZERO(&wr);FD_SET(pipefd[0],&rd);FD_SET(pipefd[1],&wr);struct timeval tv={0,30000};
    int sr=select((pipefd[0]>pipefd[1]?pipefd[0]:pipefd[1])+1,&rd,&wr,NULL,&tv);
    add(t,"select=%d read=%d write=%d",sr,FD_ISSET(pipefd[0],&rd)!=0,FD_ISSET(pipefd[1],&wr)!=0);
    write(pipefd[1],"s",1);FD_ZERO(&rd);FD_SET(pipefd[0],&rd);tv.tv_sec=1;tv.tv_usec=0;
    sr=select(pipefd[0]+1,&rd,NULL,NULL,&tv);add(t,"select-data=%d read=%d",sr,FD_ISSET(pipefd[0],&rd)!=0);
    struct pollfd bad={1000,POLLIN,0};{int pr=poll(&bad,1,0);add(t,"poll-nval=%d revents=%#x",pr,bad.revents);}
    close(pipefd[0]);close(pipefd[1]);
    // eventfd: counter and semaphore modes.
    int e=eventfd(3,EFD_NONBLOCK|EFD_CLOEXEC);uint64_t v=0;
    {long n=R(read(e,&v,8));add(t,"eventfd read=%ld value=%" PRIu64,n,v);}
    add(t,"eventfd empty=%s",en(-(int)R(read(e,&v,8))));
    v=5;write(e,&v,8);v=7;write(e,&v,8);v=0;{long n=R(read(e,&v,8));add(t,"eventfd sum=%ld value=%" PRIu64,n,v);}
    add(t,"eventfd short=%s",en(-(int)R(read(e,b,4))));
    close(e);
    e=eventfd(2,EFD_SEMAPHORE|EFD_NONBLOCK);
    long s1=R(read(e,&v,8));uint64_t v1=v;long s2=R(read(e,&v,8));uint64_t v2=v;
    add(t,"eventfd semaphore=%ld:%" PRIu64 ",%ld:%" PRIu64 " then=%s",s1,v1,s2,v2,en(-(int)R(read(e,&v,8))));
    close(e);
    // epoll: errors, level and edge triggering, one-shot, and a native event loop.
    int ep=epoll_create1(EPOLL_CLOEXEC);
    add(t,"epoll create=%d cloexec=%d",ep>=0,(fcntl(ep,F_GETFD)&FD_CLOEXEC)!=0);
    pipe2(pipefd,O_NONBLOCK);
    struct epoll_event ev={0};ev.events=EPOLLIN;ev.data.u64=11;
    {long a1=R(epoll_ctl(ep,EPOLL_CTL_ADD,pipefd[0],&ev));long a2=R(epoll_ctl(ep,EPOLL_CTL_ADD,pipefd[0],&ev));add(t,"epoll add=%ld again=%s",a1,en((int)-a2));}
    add(t,"epoll del-missing=%s",en(-(int)R(epoll_ctl(ep,EPOLL_CTL_DEL,pipefd[1],NULL))));
    add(t,"epoll self=%s",en(-(int)R(epoll_ctl(ep,EPOLL_CTL_ADD,ep,&ev))));
    char path[512];snprintf(path,sizeof path,"%s/sys-epoll-file.txt",dir);int file=open(path,O_CREAT|O_RDWR|O_TRUNC,0600);
    add(t,"epoll regular-file=%s",en(-(int)R(epoll_ctl(ep,EPOLL_CTL_ADD,file,&ev))));close(file);unlink(path);
    struct epoll_event out[8];
    add(t,"epoll empty=%d",epoll_wait(ep,out,8,0));
    start=now_ms();pr=epoll_wait(ep,out,8,50);waited=now_ms()-start;add(t,"epoll timeout=%d waited_ok=%d",pr,waited>=40 && waited<5000);
    write(pipefd[1],"1",1);
    int n=epoll_wait(ep,out,8,1000);add(t,"epoll level=%d events=%#x data=%" PRIu64,n,n>0?out[0].events:0,n>0?out[0].data.u64:0);
    add(t,"epoll level-again=%d",epoll_wait(ep,out,8,0));
    ev.events=EPOLLIN|EPOLLET;ev.data.u64=12;add(t,"epoll mod-et=%ld",R(epoll_ctl(ep,EPOLL_CTL_MOD,pipefd[0],&ev)));
    add(t,"epoll et-first=%d",epoll_wait(ep,out,8,0));
    add(t,"epoll et-unchanged=%d",epoll_wait(ep,out,8,0));
    write(pipefd[1],"2",1);add(t,"epoll et-new-data=%d",epoll_wait(ep,out,8,0));
    while(read(pipefd[0],b,sizeof b)>0){}
    add(t,"epoll et-drained=%d",epoll_wait(ep,out,8,0));
    ev.events=EPOLLIN|EPOLLONESHOT;ev.data.u64=13;epoll_ctl(ep,EPOLL_CTL_MOD,pipefd[0],&ev);write(pipefd[1],"3",1);
    int o1=epoll_wait(ep,out,8,0),o2=epoll_wait(ep,out,8,0);epoll_ctl(ep,EPOLL_CTL_MOD,pipefd[0],&ev);int o3=epoll_wait(ep,out,8,0);
    add(t,"epoll oneshot=%d,%d,%d",o1,o2,o3);
    add(t,"epoll del=%ld",R(epoll_ctl(ep,EPOLL_CTL_DEL,pipefd[0],NULL)));
    close(pipefd[0]);close(pipefd[1]);
    // The event loop: an eventfd, a pipe and an AF_UNIX socket fed by another thread; the loop
    // handles every event until the pipe's writer closes.
    struct loop_source src;int us[2];socketpair(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK,0,us);pipe2(pipefd,O_NONBLOCK);
    src.eventfd=eventfd(0,EFD_NONBLOCK);src.pipe_w=pipefd[1];src.unix_w=us[0];src.rounds=40;
    struct epoll_event e1={EPOLLIN,{.u64=1}},e2={EPOLLIN|EPOLLRDHUP,{.u64=2}},e3={EPOLLIN|EPOLLET,{.u64=3}};
    epoll_ctl(ep,EPOLL_CTL_ADD,src.eventfd,&e1);epoll_ctl(ep,EPOLL_CTL_ADD,pipefd[0],&e2);epoll_ctl(ep,EPOLL_CTL_ADD,us[1],&e3);
    pthread_t feeder;pthread_create(&feeder,NULL,loop_feeder,&src);
    uint64_t counted=0;size_t pipe_bytes=0,unix_bytes=0;int hup=0,wakeups=0,timeouts=0;char order[64]={0};size_t ol=0;
    start=now_ms();
    while(!hup && now_ms()-start<20000) {
        n=epoll_wait(ep,out,8,2000);
        if(n==0){++timeouts;continue;}
        ++wakeups;
        for(int i=0;i<n;++i) {
            if(out[i].data.u64==1){uint64_t c;if(read(src.eventfd,&c,8)==8)counted+=c;}
            else if(out[i].data.u64==2) {
                ssize_t k;while((k=read(pipefd[0],b,sizeof b))>0){for(ssize_t j=0;j<k && ol<sizeof order-1;++j)order[ol++]=b[j];pipe_bytes+=(size_t)k;}
                if(k==0)hup=1;
            } else {ssize_t k;while((k=recv(us[1],b,sizeof b,0))>0)unix_bytes+=(size_t)k;}
        }
    }
    pthread_join(feeder,NULL);
    add(t,"loop eventfd=%" PRIu64 " pipe=%zu unix=%zu hup=%d timeouts=%d woke=%d order=%s",counted,pipe_bytes,unix_bytes,hup,timeouts,wakeups>0,order);
    close(src.eventfd);close(pipefd[0]);close(us[0]);close(us[1]);close(ep);
    // A TCP socket in epoll with a pipe: readiness across kinds.
    int server=socket(AF_INET,SOCK_STREAM,0);struct sockaddr_in a={0};a.sin_family=AF_INET;a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    bind(server,(struct sockaddr*)&a,sizeof a);listen(server,4);socklen_t al=sizeof a;getsockname(server,(struct sockaddr*)&a,&al);
    ep=epoll_create1(0);pipe(pipefd);
    struct epoll_event es={EPOLLIN,{.u64=21}},epi={EPOLLIN,{.u64=22}};epoll_ctl(ep,EPOLL_CTL_ADD,server,&es);epoll_ctl(ep,EPOLL_CTL_ADD,pipefd[0],&epi);
    int client=socket(AF_INET,SOCK_STREAM,0);connect(client,(struct sockaddr*)&a,sizeof a);
    n=epoll_wait(ep,out,8,5000);add(t,"mixed listener=%d data=%" PRIu64,n,n>0?out[0].data.u64:0);
    int conn=accept(server,NULL,NULL);struct epoll_event ec={EPOLLIN|EPOLLRDHUP,{.u64=23}};epoll_ctl(ep,EPOLL_CTL_ADD,conn,&ec);
    write(pipefd[1],"p",1);send(client,"t",1,0);
    int seen21=0,seen22=0,seen23=0;start=now_ms();
    while((!seen22 || !seen23) && now_ms()-start<5000){n=epoll_wait(ep,out,8,1000);for(int i=0;i<n;++i){if(out[i].data.u64==22){seen22=1;read(pipefd[0],b,1);}if(out[i].data.u64==23){seen23=1;recv(conn,b,1,0);}if(out[i].data.u64==21)seen21=1;}}
    add(t,"mixed pipe=%d tcp=%d listener-again=%d",seen22,seen23,seen21);
    close(client);start=now_ms();int rdhup=0;
    while(!rdhup && now_ms()-start<5000){n=epoll_wait(ep,out,8,1000);for(int i=0;i<n;++i)if(out[i].data.u64==23 && (out[i].events&EPOLLRDHUP))rdhup=1;}
    add(t,"mixed tcp-rdhup=%d",rdhup);
    close(conn);close(server);close(pipefd[0]);close(pipefd[1]);close(ep);
}

// ---------------------------------------------------------------- record locks
static int lock(int fd,int cmd,short type,off_t start,off_t len){struct flock l={0};l.l_type=type;l.l_whence=SEEK_SET;l.l_start=start;l.l_len=len;return (int)R(fcntl(fd,cmd,&l));}
static const char* type_name(short type){return type==F_RDLCK?"RD":type==F_WRLCK?"WR":type==F_UNLCK?"UN":"?";}
static void getlk(struct text* t,const char* what,int fd,int cmd,short type,off_t start,off_t len) {
    struct flock l={0};l.l_type=type;l.l_whence=SEEK_SET;l.l_start=start;l.l_len=len;
    long r=R(fcntl(fd,cmd,&l));
    if(r<0){add(t,"%s getlk=%s",what,en((int)-r));return;}
    if(l.l_type==F_UNLCK)add(t,"%s getlk=UN",what);
    else add(t,"%s getlk=%s start=%lld len=%lld pid=%s",what,type_name(l.l_type),(long long)l.l_start,(long long)l.l_len,l.l_pid==getpid()?"self":l.l_pid==-1?"-1":"other");
}
struct contender {char path[512];int acquired;int64_t waited;int tried;volatile int* released;};
static void* lock_contender(void* argument) {
    struct contender* c=argument;int fd=open(c->path,O_RDWR);
    c->tried=lock(fd,F_OFD_SETLK,F_WRLCK,200,100);
    int64_t start=now_ms();
    c->acquired=lock(fd,F_OFD_SETLKW,F_WRLCK,200,100)==0 && *c->released;
    c->waited=now_ms()-start;
    lock(fd,F_OFD_SETLK,F_UNLCK,200,100);close(fd);return NULL;
}
static void section_locks(struct text* t,const char* dir) {
    char path[512];snprintf(path,sizeof path,"%s/sys-locks.bin",dir);
    int a=open(path,O_CREAT|O_RDWR|O_TRUNC,0600),b=open(path,O_RDWR),c=open(path,O_RDWR),ro=open(path,O_RDONLY);
    write(a,"0123456789abcdef",16);
    // POSIX locks belong to the process: its own descriptors never conflict with each other.
    {int l1=lock(a,F_SETLK,F_WRLCK,0,100);int l2=lock(b,F_SETLK,F_WRLCK,50,100);add(t,"posix setlk a=%d b=%d",l1,l2);}
    getlk(t,"posix from-b",b,F_GETLK,F_WRLCK,0,10);
    // An OFD lock is another owner: it conflicts with the process's POSIX lock, and sees it.
    add(t,"ofd vs posix=%s",en(-lock(c,F_OFD_SETLK,F_RDLCK,0,10)));
    getlk(t,"ofd sees",c,F_OFD_GETLK,F_WRLCK,0,10);
    // I/O is never refused because of a lock (advisory locks).
    char buffer[8]={0};{long r1=R(pread(c,buffer,4,0));long w1=R(pwrite(c,"XY",2,0));add(t,"io under lock read=%ld write=%ld",r1,w1);}
    // Closing any descriptor of the file releases all the process's POSIX locks on it.
    add(t,"close-b=%d",close(b));
    add(t,"ofd after close=%d",lock(c,F_OFD_SETLK,F_RDLCK,0,10));
    add(t,"posix now conflicts=%s",en(-lock(a,F_SETLK,F_WRLCK,0,10)));
    getlk(t,"posix sees ofd",a,F_GETLK,F_WRLCK,0,100);
    getlk(t,"posix read-vs-read",a,F_GETLK,F_RDLCK,0,100);
    add(t,"ofd unlock=%d",lock(c,F_OFD_SETLK,F_UNLCK,0,0));
    // Splitting and merging ranges (one owner), seen from another owner.
    int d=open(path,O_RDWR);
    {int l1=lock(c,F_OFD_SETLK,F_RDLCK,0,100);int l2=lock(c,F_OFD_SETLK,F_UNLCK,40,20);add(t,"split rd=%d hole=%d",l1,l2);}
    getlk(t,"split in-hole",d,F_OFD_GETLK,F_WRLCK,45,5);
    getlk(t,"split left",d,F_OFD_GETLK,F_WRLCK,10,10);
    getlk(t,"split right",d,F_OFD_GETLK,F_WRLCK,70,100);
    add(t,"upgrade wr=%d",lock(c,F_OFD_SETLK,F_WRLCK,0,40));
    getlk(t,"upgraded",d,F_OFD_GETLK,F_RDLCK,0,10);
    {int l1=lock(c,F_OFD_SETLK,F_RDLCK,0,40);int l2=lock(d,F_OFD_SETLK,F_RDLCK,0,10);int l3=lock(d,F_OFD_SETLK,F_WRLCK,0,10);
     add(t,"downgrade rd=%d other-rd=%d other-wr=%s",l1,l2,en(-l3));}
    lock(c,F_OFD_SETLK,F_UNLCK,0,0);lock(d,F_OFD_SETLK,F_UNLCK,0,0);
    // To the end of the file and beyond (l_len 0), SEEK_END, and errors.
    add(t,"to-eof=%d",lock(c,F_OFD_SETLK,F_WRLCK,1000,0));
    getlk(t,"far",d,F_OFD_GETLK,F_RDLCK,1LL<<40,1);
    struct flock l={0};l.l_type=F_WRLCK;l.l_whence=SEEK_END;l.l_start=-6;l.l_len=6;
    add(t,"seek-end=%s",en(-(int)R(fcntl(d,F_OFD_SETLK,&l))));
    getlk(t,"seek-end seen",ro,F_OFD_GETLK,F_RDLCK,10,6);
    lock(c,F_OFD_SETLK,F_UNLCK,0,0);lock(d,F_OFD_SETLK,F_UNLCK,0,0);
    {int e1=lock(ro,F_SETLK,F_WRLCK,0,1);int e2=lock(ro,F_SETLK,F_RDLCK,0,1);int e3=lock(a,F_SETLK,7,0,1);
     struct flock q={0};q.l_type=F_RDLCK;q.l_pid=1;long e4=R(fcntl(c,F_OFD_SETLK,&q));
     struct flock n={0};n.l_type=F_RDLCK;n.l_start=5;n.l_len=-10;long e5=R(fcntl(c,F_OFD_SETLK,&n));
     add(t,"errors wr-on-rdonly=%s rd-on-rdonly=%d bad-type=%s",en(-e1),e2,en(-e3));
     add(t,"errors ofd-pid=%s negative=%s",en((int)-e4),en((int)-e5));}
    lock(ro,F_SETLK,F_UNLCK,0,0);
    add(t,"badf=%s",en(-lock(-1,F_SETLK,F_RDLCK,0,1)));
    // Two threads contend: the second waits in F_OFD_SETLKW until the first releases.
    volatile int released=0;struct contender k;memset(&k,0,sizeof k);snprintf(k.path,sizeof k.path,"%s",path);k.released=&released;
    add(t,"contend hold=%d",lock(c,F_OFD_SETLK,F_WRLCK,200,100));
    pthread_t th;pthread_create(&th,NULL,lock_contender,&k);
    sleep_ms(150);released=1;lock(c,F_OFD_SETLK,F_UNLCK,200,100);
    pthread_join(th,NULL);
    add(t,"contend tried=%s acquired_after_release=%d waited_ok=%d",en(-k.tried),k.acquired,k.waited>=100);
    close(a);close(c);close(d);close(ro);unlink(path);
}

// ---------------------------------------------------------------- SQLite (WAL)
// The unix VFS with the database name used as given (no getcwd-based full path), so the
// suite runs the same from any files directory; everything else is SQLite's own unix VFS
// (open, pread/pwrite, fsync, fcntl locks, the -shm file mapped MAP_SHARED).
static sqlite3_vfs verbatim;static sqlite3_vfs* unix_vfs;
static int verbatim_full(sqlite3_vfs* v,const char* name,int n,char* out){(void)v;if((int)strlen(name)>=n)return SQLITE_CANTOPEN;strcpy(out,name);return SQLITE_OK;}
static int exec(sqlite3* db,const char* sql){return sqlite3_exec(db,sql,NULL,NULL,NULL);}
static long long scalar(sqlite3* db,const char* sql){sqlite3_stmt* s;long long v=-1;if(sqlite3_prepare_v2(db,sql,-1,&s,NULL)==SQLITE_OK){if(sqlite3_step(s)==SQLITE_ROW)v=sqlite3_column_int64(s,0);sqlite3_finalize(s);}return v;}
static void text_of(sqlite3* db,const char* sql,char* out,size_t n){sqlite3_stmt* s;out[0]=0;if(sqlite3_prepare_v2(db,sql,-1,&s,NULL)==SQLITE_OK){if(sqlite3_step(s)==SQLITE_ROW)snprintf(out,n,"%s",(const char*)sqlite3_column_text(s,0));sqlite3_finalize(s);}}
struct writer {const char* path;int id,rows,ok;};
static void remove_database(const char* path) {
    static const char* const suffixes[]={"","-wal","-shm","-journal"};char side[600];
    for(size_t i=0;i<sizeof suffixes/sizeof suffixes[0];++i){snprintf(side,sizeof side,"%s%s",path,suffixes[i]);unlink(side);}
}
static void* sqlite_writer(void* argument) {
    struct writer* w=argument;sqlite3* db=NULL;
    if(sqlite3_open_v2(w->path,&db,SQLITE_OPEN_READWRITE|SQLITE_OPEN_FULLMUTEX,"androdos-verbatim")!=SQLITE_OK)return NULL;
    sqlite3_busy_timeout(db,20000);int ok=1;
    for(int i=0;i<w->rows;++i) {
        char sql[128];snprintf(sql,sizeof sql,"INSERT INTO t(writer,v) VALUES(%d,%d)",w->id,i);
        if(exec(db,"BEGIN IMMEDIATE")!=SQLITE_OK || exec(db,sql)!=SQLITE_OK || exec(db,"COMMIT")!=SQLITE_OK){ok=0;exec(db,"ROLLBACK");}
    }
    w->ok=ok;sqlite3_close(db);return NULL;
}
static void section_sqlite(struct text* t,const char* dir) {
    if(!unix_vfs) {
        unix_vfs=sqlite3_vfs_find("unix");
        if(unix_vfs){verbatim=*unix_vfs;verbatim.zName="androdos-verbatim";verbatim.xFullPathname=verbatim_full;sqlite3_vfs_register(&verbatim,0);}
    }
    add(t,"sqlite version=%s threadsafe=%d vfs=%d",sqlite3_libversion(),sqlite3_threadsafe(),unix_vfs!=NULL);
    char path[512],side[600];snprintf(path,sizeof path,"%s/sys-wal.db",dir);
    remove_database(path);
    sqlite3* db=NULL;
    int rc=sqlite3_open_v2(path,&db,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE|SQLITE_OPEN_FULLMUTEX,"androdos-verbatim");
    add(t,"sqlite open=%d",rc);
    if(rc!=SQLITE_OK){add(t,"sqlite error=%s",db?sqlite3_errmsg(db):"none");sqlite3_close(db);return;}
    char mode[32];text_of(db,"PRAGMA journal_mode=WAL",mode,sizeof mode);add(t,"sqlite journal_mode=%s",mode);
    add(t,"sqlite create=%d",exec(db,"CREATE TABLE t(id INTEGER PRIMARY KEY, writer INTEGER, v INTEGER); CREATE INDEX tv ON t(v)"));
    exec(db,"BEGIN");for(int i=0;i<500;++i){char sql[96];snprintf(sql,sizeof sql,"INSERT INTO t(writer,v) VALUES(0,%d)",i*i%977);exec(db,sql);}
    add(t,"sqlite commit=%d",exec(db,"COMMIT"));
    struct stat st;snprintf(side,sizeof side,"%s-wal",path);int wal=stat(side,&st)==0 && st.st_size>0;
    snprintf(side,sizeof side,"%s-shm",path);int shm=stat(side,&st)==0 && st.st_size>=32768;
    add(t,"sqlite wal_file=%d shm_file=%d",wal,shm);
    // A reader keeps its snapshot while the writer commits (WAL).
    sqlite3* reader=NULL;sqlite3_open_v2(path,&reader,SQLITE_OPEN_READWRITE|SQLITE_OPEN_FULLMUTEX,"androdos-verbatim");
    exec(reader,"BEGIN");long long before=scalar(reader,"SELECT count(*) FROM t");
    exec(db,"INSERT INTO t(writer,v) VALUES(0,1000)");
    long long during=scalar(reader,"SELECT count(*) FROM t");exec(reader,"COMMIT");long long after=scalar(reader,"SELECT count(*) FROM t");
    add(t,"sqlite snapshot before=%lld during=%lld after=%lld",before,during,after);
    // Two writer threads, each with its own connection, through SQLite's locks.
    struct writer w1={path,1,60,0},w2={path,2,60,0};pthread_t t1,t2;
    pthread_create(&t1,NULL,sqlite_writer,&w1);pthread_create(&t2,NULL,sqlite_writer,&w2);pthread_join(t1,NULL);pthread_join(t2,NULL);
    {long long r1=scalar(db,"SELECT count(*) FROM t WHERE writer=1"),r2=scalar(db,"SELECT count(*) FROM t WHERE writer=2");add(t,"sqlite writers ok=%d,%d rows=%lld,%lld",w1.ok,w2.ok,r1,r2);}
    {long long sum=scalar(db,"SELECT sum(v) FROM t"),count=scalar(db,"SELECT count(*) FROM t");add(t,"sqlite sum=%lld count=%lld",sum,count);}
    sqlite3_close(reader);
    char ck[64];text_of(db,"PRAGMA wal_checkpoint(TRUNCATE)",ck,sizeof ck);add(t,"sqlite checkpoint=%s",ck);
    char ic[64];text_of(db,"PRAGMA integrity_check",ic,sizeof ic);add(t,"sqlite integrity=%s",ic);
    add(t,"sqlite close=%d",sqlite3_close(db));
    // Reopened: the data is there.
    db=NULL;sqlite3_open_v2(path,&db,SQLITE_OPEN_READWRITE,"androdos-verbatim");
    {long long count=scalar(db,"SELECT count(*) FROM t"),max=scalar(db,"SELECT max(v) FROM t");add(t,"sqlite reopen count=%lld max=%lld",count,max);}
    sqlite3_close(db);
    remove_database(path);
}

// ---------------------------------------------------------------- signals
static sigjmp_buf jump;static volatile int caught_sig,caught_code,caught_trapno,caught_err_write,caught_in_text,caught_handler_masked,caught_on_altstack;
static volatile uintptr_t caught_addr,caught_cr2,caught_rip;static volatile int user_count,user_code,user_pid_self;
static char* alt_low;static size_t alt_size;
#if defined(__aarch64__)
// The same report from arm64's sigcontext: the fault address, ESR_EL1's write bit (esr_context) and
// pc; the x86 trap numbers of these faults stand in for a field arm64 does not have.
#define CONTEXT_PC(uc) ((uc)->uc_mcontext.pc)
#define CONTEXT_KEPT(uc) ((uc)->uc_mcontext.regs[19])
#define ILLEGAL_BYTES 4
static int context_write(ucontext_t* uc) {
    const uint8_t* at=(const uint8_t*)uc->uc_mcontext.__reserved;
    for(;;){const struct _aarch64_ctx* c=(const void*)at;if(!c->magic)return -1;if(c->magic==ESR_MAGIC)return (((const struct esr_context*)c)->esr>>6)&1;at+=c->size;}
}
static void read_context(int sig,ucontext_t* uc){caught_trapno=sig==SIGILL?6:14;caught_err_write=sig==SIGILL?0:context_write(uc);caught_cr2=uc->uc_mcontext.fault_address;caught_rip=uc->uc_mcontext.pc;}
#elif defined(__arm__)
// 32-bit ARM's sigcontext: the fault address, the write bit of the fault status and pc.
#define CONTEXT_PC(uc) ((uc)->uc_mcontext.arm_pc)
#define CONTEXT_KEPT(uc) ((uc)->uc_mcontext.arm_r4)
#define ILLEGAL_BYTES 4
static void read_context(int sig,ucontext_t* uc) {
    caught_trapno=sig==SIGILL?6:14;caught_err_write=sig==SIGILL?0:(uc->uc_mcontext.error_code>>11)&1;
    caught_cr2=uc->uc_mcontext.fault_address;caught_rip=uc->uc_mcontext.arm_pc;
}
#else
#define CONTEXT_PC(uc) ((uc)->uc_mcontext.gregs[REG_RIP])
#define CONTEXT_KEPT(uc) ((uc)->uc_mcontext.gregs[REG_RBX])
#define ILLEGAL_BYTES 2
static void read_context(int sig,ucontext_t* uc) {
    (void)sig;caught_trapno=(int)uc->uc_mcontext.gregs[REG_TRAPNO];caught_err_write=(uc->uc_mcontext.gregs[REG_ERR]&2)!=0;
    caught_cr2=(uintptr_t)uc->uc_mcontext.gregs[REG_CR2];caught_rip=(uintptr_t)uc->uc_mcontext.gregs[REG_RIP];
}
#endif
static void on_fault(int sig,siginfo_t* info,void* raw) {
    ucontext_t* uc=raw;
    caught_sig=sig;caught_code=info->si_code;caught_addr=(uintptr_t)info->si_addr;
    read_context(sig,uc);
    Dl_info di;memset(&di,0,sizeof di);caught_in_text=dladdr((void*)caught_rip,&di) && di.dli_sname && !strncmp(di.dli_sname,"fault_",6);
    sigset_t now;sigprocmask(SIG_SETMASK,NULL,&now);caught_handler_masked=sigismember(&now,sig)==1;
    char here;caught_on_altstack=alt_low && &here>=alt_low && &here<alt_low+alt_size;
    siglongjmp(jump,1);
}
// The faulting code, in functions of their own (dladdr must name them from the ucontext's rip).
__attribute__((noinline,visibility("default"))) void fault_write(volatile int* p){*p=1;}
__attribute__((noinline,visibility("default"))) int fault_read(volatile int* p){return *p;}
__attribute__((noinline,visibility("default"))) int fault_divide(volatile int a,volatile int b){return a/b;}
__attribute__((noinline,visibility("default"))) void fault_illegal(void) {
#if defined(__aarch64__)
    __asm__ volatile(".inst 0");  // udf #0; __builtin_trap() is BRK, a SIGTRAP
#elif defined(__arm__)
    __asm__ volatile("udf #0");
#else
    __builtin_trap();
#endif
}
static void report(struct text* t,const char* what,int got) {
    add(t,"%s caught=%d sig=%d code=%d trapno=%d in_text=%d masked_in_handler=%d",what,got,got?caught_sig:0,got?caught_code:0,got?caught_trapno:0,got?caught_in_text:0,got?caught_handler_masked:0);
}
static volatile int resumed_after_trap;
static void on_ill_resume(int sig,siginfo_t* info,void* raw) {
    (void)sig;ucontext_t* uc=raw;
    caught_code=info->si_code;caught_addr=(uintptr_t)info->si_addr;caught_rip=(uintptr_t)CONTEXT_PC(uc);
    const unsigned char* insn=(const unsigned char*)CONTEXT_PC(uc);
#if defined(__arm__)
    if(uc->uc_mcontext.arm_cpsr&0x20){if(insn[0]==0 && insn[1]==0xde)CONTEXT_PC(uc)+=2;}  // the same in Thumb and in ARM code
    else if(insn[0]==0xf0 && insn[1]==0 && insn[2]==0xf0 && insn[3]==0xe7)CONTEXT_PC(uc)+=4;
#else
    if(ILLEGAL_BYTES==4?insn[0]+insn[1]+insn[2]+insn[3]==0:insn[0]==0x0f && insn[1]==0x0b)CONTEXT_PC(uc)+=ILLEGAL_BYTES;  // skip ud2 and return: rt_sigreturn resumes there
#endif
    CONTEXT_KEPT(uc)=0x5151;
}
__attribute__((noinline)) static long ud2_then_rbx(void) {
#if defined(__aarch64__)
    long kept;__asm__ volatile("mov x19, #7\n\t.inst 0\n\tmov %0, x19":"=r"(kept)::"x19","memory");
    return kept;
#elif defined(__arm__)
    long kept;__asm__ volatile("mov r4, #7\n\tudf #0\n\tmov %0, r4":"=r"(kept)::"r4","memory");
    return kept;
#else
    long rbx;__asm__ volatile("movq $7, %%rbx\n\tud2\n\tmovq %%rbx, %0":"=r"(rbx)::"rbx","memory");
    return rbx;
#endif
}
static void on_user(int sig,siginfo_t* info,void* raw){(void)raw;(void)sig;++user_count;user_code=info->si_code;user_pid_self=info->si_pid==getpid();}
static void section_signals(struct text* t,const char* dir) {
    struct sigaction sa,old_segv,old_bus,old_fpe,old_ill;memset(&sa,0,sizeof sa);sa.sa_sigaction=on_fault;sa.sa_flags=SA_SIGINFO;sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV,&sa,&old_segv);sigaction(SIGBUS,&sa,&old_bus);sigaction(SIGFPE,&sa,&old_fpe);sigaction(SIGILL,&sa,&old_ill);
    int got;
    // SIGSEGV: an unmapped address (SEGV_MAPERR) and a read-only page (SEGV_ACCERR).
    got=sigsetjmp(jump,1);if(!got)fault_write((volatile int*)16);
    report(t,"segv-unmapped",got);add(t,"segv-unmapped addr=%#lx cr2=%#lx err_write=%d",(unsigned long)caught_addr,(unsigned long)caught_cr2,caught_err_write);
    sigset_t now;sigprocmask(SIG_SETMASK,NULL,&now);add(t,"after siglongjmp segv_blocked=%d",sigismember(&now,SIGSEGV));
    char* page=mmap(NULL,4096,PROT_READ,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    got=sigsetjmp(jump,1);if(!got)fault_write((volatile int*)(page+64));
    report(t,"segv-readonly",got);add(t,"segv-readonly addr_ok=%d err_write=%d",caught_addr==(uintptr_t)(page+64),caught_err_write);
    mprotect(page,4096,PROT_NONE);
    got=sigsetjmp(jump,1);if(!got)fault_read((volatile int*)(page+8));
    report(t,"segv-protnone-read",got);add(t,"segv-protnone-read addr_ok=%d err_write=%d",caught_addr==(uintptr_t)(page+8),caught_err_write);
    munmap(page,4096);
    // SIGBUS: a file mapping's page past the end of the file.
    char path[512];snprintf(path,sizeof path,"%s/sys-bus.bin",dir);int fd=open(path,O_CREAT|O_RDWR|O_TRUNC,0600);write(fd,"short file",10);
    char* map=mmap(NULL,8192,PROT_READ,MAP_SHARED,fd,0);
    add(t,"bus mmap=%d in_file=[%.10s] tail_zero=%d",map!=MAP_FAILED,map!=MAP_FAILED?map:"",map!=MAP_FAILED && map[100]==0 && map[4095]==0);
    got=sigsetjmp(jump,1);if(!got && map!=MAP_FAILED)fault_read((volatile int*)(map+4096+16));
    report(t,"bus-beyond-eof",got);add(t,"bus-beyond-eof addr_ok=%d",map!=MAP_FAILED && caught_addr==(uintptr_t)(map+4096+16));
    if(map!=MAP_FAILED)munmap(map,8192);close(fd);unlink(path);
#if defined(__aarch64__) || defined(__arm__)
    // arm division has no trap: x/0 is 0 and INT_MIN/-1 is INT_MIN.
    add(t,"fpe-none zero=%d overflow=%d",fault_divide(1,0),fault_divide(INT_MIN,-1));
#else
    // SIGFPE: integer division by zero and INT_MIN / -1 (both #DE: FPE_INTDIV, si_addr the instruction).
    got=sigsetjmp(jump,1);if(!got)fault_divide(1,0);
    report(t,"fpe-zero",got);add(t,"fpe-zero addr_is_rip=%d",caught_addr==caught_rip);
    got=sigsetjmp(jump,1);if(!got)fault_divide(INT_MIN,-1);
    report(t,"fpe-overflow",got);
#endif
    // SIGILL: ud2 (ILL_ILLOPN).
    got=sigsetjmp(jump,1);if(!got)fault_illegal();
    report(t,"ill",got);add(t,"ill addr_is_rip=%d",caught_addr==caught_rip);
    // A handler that returns: it moves the ucontext past ud2 and changes rbx; rt_sigreturn
    // resumes the code with that context.
    struct sigaction resume={0};resume.sa_sigaction=on_ill_resume;resume.sa_flags=SA_SIGINFO;sigaction(SIGILL,&resume,NULL);
    long rbx=ud2_then_rbx();add(t,"ill-resume rbx=%#lx code=%d",rbx,caught_code);
    (void)resumed_after_trap;
    // SA_RESETHAND and SA_NODEFER.
    sa.sa_flags=SA_SIGINFO|SA_RESETHAND|SA_NODEFER;sigaction(SIGSEGV,&sa,NULL);
    got=sigsetjmp(jump,1);if(!got)fault_write((volatile int*)24);
    struct sigaction now_act;sigaction(SIGSEGV,NULL,&now_act);
    add(t,"resethand caught=%d nodefer_unmasked=%d reset_to_default=%d",got,!caught_handler_masked,now_act.sa_handler==SIG_DFL);
    // sigaltstack and SA_ONSTACK, for a stack overflow too.
    alt_size=65536;alt_low=mmap(NULL,alt_size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    stack_t ss={0},old_ss;ss.ss_sp=alt_low;ss.ss_size=alt_size;add(t,"sigaltstack=%ld",R(sigaltstack(&ss,&old_ss)));
    sa.sa_flags=SA_SIGINFO|SA_ONSTACK;sigaction(SIGSEGV,&sa,NULL);
    got=sigsetjmp(jump,1);if(!got)fault_write((volatile int*)32);
    add(t,"onstack caught=%d on_altstack=%d",got,caught_on_altstack);
    stack_t cur;sigaltstack(NULL,&cur);add(t,"sigaltstack after flags=%d",cur.ss_flags);
    ss.ss_flags=SS_DISABLE;sigaltstack(&ss,NULL);munmap(alt_low,alt_size);alt_low=NULL;
    sigaction(SIGSEGV,&old_segv,NULL);sigaction(SIGBUS,&old_bus,NULL);sigaction(SIGFPE,&old_fpe,NULL);sigaction(SIGILL,&old_ill,NULL);
    // Signals to the calling thread: raise, pthread_kill, kill; blocked then unblocked; SIGPIPE.
    struct sigaction us={0},old_usr1,old_usr2,old_pipe;us.sa_sigaction=on_user;us.sa_flags=SA_SIGINFO;
    sigaction(SIGUSR1,&us,&old_usr1);sigaction(SIGUSR2,&us,&old_usr2);
    user_count=0;{int r=raise(SIGUSR1);add(t,"raise=%d count=%d code=%d pid_self=%d",r,user_count,user_code,user_pid_self);}
    {int r=pthread_kill(pthread_self(),SIGUSR2);add(t,"pthread_kill=%d count=%d code=%d",r,user_count,user_code);}
    {long r=R(kill(getpid(),SIGUSR1));add(t,"kill=%ld count=%d code=%d",r,user_count,user_code);}
    sigset_t block;sigemptyset(&block);sigaddset(&block,SIGUSR1);sigprocmask(SIG_BLOCK,&block,NULL);
    raise(SIGUSR1);sigset_t pending;sigpending(&pending);int while_blocked=user_count;
    sigprocmask(SIG_UNBLOCK,&block,NULL);
    add(t,"blocked count_while_blocked=%d pending=%d count_after_unblock=%d",while_blocked,sigismember(&pending,SIGUSR1),user_count);
    struct sigaction ign={0};ign.sa_handler=SIG_IGN;sigaction(SIGUSR1,&ign,NULL);{int r=raise(SIGUSR1);add(t,"ignored raise=%d count=%d",r,user_count);}
    sigaction(SIGPIPE,&us,&old_pipe);int pfd[2];pipe(pfd);close(pfd[0]);
    long w=R(write(pfd[1],"x",1));add(t,"sigpipe write=%s count=%d",en((int)-w),user_count);close(pfd[1]);
    int sv[2];socketpair(AF_UNIX,SOCK_STREAM,0,sv);close(sv[1]);
    w=R(send(sv[0],"x",1,MSG_NOSIGNAL));add(t,"nosignal send=%s count=%d",en((int)-w),user_count);close(sv[0]);
    sigaction(SIGUSR1,&old_usr1,NULL);sigaction(SIGUSR2,&old_usr2,NULL);sigaction(SIGPIPE,&old_pipe,NULL);
}

// The suite: each section's text and its hash.
static char* run_suite(const char* dir,char** full) {
    struct text all={0};char* result=malloc(2048);result[0]=0;
    struct {const char* name;void (*run)(struct text*,const char*);} sections[]={
        {"net",section_net},{"poll",section_poll},{"locks",section_locks},{"sqlite",section_sqlite},{"signals",section_signals}};
    for(size_t i=0;i<sizeof sections/sizeof sections[0];++i) {
        struct text t={0};sections[i].run(&t,dir);
        char entry[64];snprintf(entry,sizeof entry,"%s%s=%016" PRIx64,i?" ":"",sections[i].name,t.data?fnv(t.data,t.length):0);strcat(result,entry);
        add(&all,"== %s",sections[i].name);if(t.data)append(&all,t.data,t.length);free(t.data);
    }
    *full=all.data;return result;
}
__attribute__((visibility("default"))) char* fixture_sys_text(const char* dir,char** result) {
    char* full=NULL;*result=run_suite(dir,&full);return full;
}
// The network as an app sees it (not hashed): Android's connectivity check host through
// getaddrinfo (netd's DNS proxy on Android; the host's resolver on Windows) and an HTTP request
// over TCP. Without network access the lookup fails, as the Java path's does.
__attribute__((visibility("default"))) char* fixture_sys_internet(void) {
    char* out=malloc(512);out[0]=0;
    struct addrinfo hints={0},*r=NULL;hints.ai_socktype=SOCK_STREAM;
    int e=getaddrinfo("connectivitycheck.gstatic.com","80",&hints,&r);
    if(e){snprintf(out,512,"dns-error=%d",e);return out;}
    int count=0;for(struct addrinfo* a=r;a;a=a->ai_next)++count;
    int s=socket(r->ai_family,SOCK_STREAM,0);
    struct timeval tv={20,0};setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof tv);setsockopt(s,SOL_SOCKET,SO_SNDTIMEO,&tv,sizeof tv);
    if(connect(s,r->ai_addr,r->ai_addrlen)!=0){snprintf(out,512,"dns=%d connect-error=%s",count,en(errno));close(s);freeaddrinfo(r);return out;}
    const char request[]="GET /generate_204 HTTP/1.1\r\nHost: connectivitycheck.gstatic.com\r\nConnection: close\r\n\r\n";
    send(s,request,sizeof request-1,MSG_NOSIGNAL);
    char line[256]={0};size_t n=0;while(n<sizeof line-1){char c;if(recv(s,&c,1,0)!=1)break;if(c=='\r'||c=='\n')break;line[n++]=c;}
    snprintf(out,512,"dns=%d tcp=%s",count,line);
    close(s);freeaddrinfo(r);return out;
}

JNIEXPORT jstring JNICALL
Java_com_androdos_resourcefixture_ResourceActivity_nativeSys(JNIEnv* env,jclass type,jstring directory) {
    (void)type;
    const char* dir=(*env)->GetStringUTFChars(env,directory,NULL);if(!dir)return NULL;
    char* full=NULL;char* result=run_suite(dir,&full);
    char path[600];snprintf(path,sizeof path,"%s/native-sys-full.txt",dir);
    int fd=open(path,O_CREAT|O_TRUNC|O_WRONLY,0600);if(fd>=0){if(full)write(fd,full,strlen(full));close(fd);}
    (*env)->ReleaseStringUTFChars(env,directory,dir);
    jstring out=(*env)->NewStringUTF(env,result);free(result);free(full);return out;
}
JNIEXPORT jstring JNICALL
Java_com_androdos_resourcefixture_ResourceActivity_nativeNet(JNIEnv* env,jclass type) {
    (void)type;char* r=fixture_sys_internet();jstring out=(*env)->NewStringUTF(env,r);free(r);return out;
}
