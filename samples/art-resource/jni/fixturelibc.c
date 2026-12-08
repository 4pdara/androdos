// SPDX-License-Identifier: Apache-2.0
// A4 fixture (art/windows/NDK-HOST.md, "Original libc.so"): a broad, real
// slice of the C library, run through the original bionic libc.so. Every
// section writes what it computes into a text (no addresses, times, process
// ids or paths: only what must be the same on any correct Android 16 x86_64
// C library); the result is each section's FNV-1a hash. CI runs the same code
// under Google's linker64 and libc.so on Linux (scripts/bionic-libc-compare.py)
// and pins the result; the Windows product run requires it exactly.
#define _GNU_SOURCE
#include <jni.h>
#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <float.h>
#include <inttypes.h>
#include <langinfo.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>

struct text {char* data;size_t length,capacity;};
static void add(struct text* t,const char* format,...) {
    char line[1024];va_list ap;va_start(ap,format);int n=vsnprintf(line,sizeof line,format,ap);va_end(ap);
    if(n<0)return;
    if((size_t)n>=sizeof line)n=sizeof line-1;
    if(t->length+n+2>t->capacity){size_t c=t->capacity?t->capacity*2:4096;while(c<t->length+n+2)c*=2;t->data=realloc(t->data,c);t->capacity=c;}
    memcpy(t->data+t->length,line,n);t->length+=n;t->data[t->length++]='\n';t->data[t->length]=0;
}
static void append(struct text* t,const char* data,size_t n) {
    if(t->length+n+1>t->capacity){size_t c=t->capacity?t->capacity*2:4096;while(c<t->length+n+1)c*=2;t->data=realloc(t->data,c);t->capacity=c;}
    memcpy(t->data+t->length,data,n);t->length+=n;t->data[t->length]=0;
}
static uint64_t fnv(const char* s,size_t n){uint64_t h=1469598103934665603ULL;for(size_t i=0;i<n;++i){h^=(unsigned char)s[i];h*=1099511628211ULL;}return h;}
static uint32_t rng_state;
static uint32_t rng(void){rng_state^=rng_state<<13;rng_state^=rng_state>>17;rng_state^=rng_state<<5;return rng_state;}

// ---------------------------------------------------------------- stdio formatting
static void section_printf(struct text* t,const char* dir) {
    add(t,"[%d] [%i] [%u] [%x] [%X] [%o] [%c] [%s]",-42,2147483647,4294967295U,0xdeadbeefU,0xcafeU,0777,'A',"text");
    add(t,"[%5d] [%-5d] [%05d] [%+d] [% d] [%.3d] [%*d] [%-*d]",42,42,42,42,42,7,6,9,6,9);
    add(t,"[%lld] [%llu] [%llx] [%hhd] [%hd] [%zu] [%zd] [%jd] [%td]",LLONG_MIN,ULLONG_MAX,0x123456789abcdefULL,(signed char)-129,(short)70000,(size_t)SIZE_MAX,(ssize_t)-5,(intmax_t)INTMAX_MAX,(ptrdiff_t)-77);
    add(t,"[%f] [%.0f] [%.10f] [%e] [%.3E] [%g] [%G] [%a] [%A]",3.14159265358979,2.5,1.0/3,123456.789,1e-300,0.0001234,1e21,1.0,-0.375);
    add(t,"[%f] [%f] [%f] [%e] [%g] [%a]",INFINITY,-INFINITY,NAN,-0.0,DBL_MAX,DBL_TRUE_MIN);
    add(t,"[%Lf] [%.20Le] [%La] [%Lg]",1.0L/3,3.0L/7,2.5L,LDBL_MAX);
    add(t,"[%10.4s] [%-10s|] [%.0s] [%%] [%5c]","abcdefgh","left","none",'z');
    add(t,"[%ls] [%lc]",L"שלום",(wint_t)0x05d0);
    char buffer[16];int n=snprintf(buffer,sizeof buffer,"%s","a string longer than the buffer");
    add(t,"truncated=%d [%s]",n,buffer);
    char* allocated=NULL;n=asprintf(&allocated,"%08.3f|%x|%s",-3.5,255,"asprintf");add(t,"asprintf=%d [%s]",n,allocated);free(allocated);
    int a=0,b=0;char word[32];float f=0;double d=0;unsigned x=0;
    n=sscanf("17 -4 word 2.5 1e-3 ff","%d %d %31s %f %lf %x",&a,&b,word,&f,&d,&x);
    add(t,"sscanf=%d %d %d %s %a %a %x",n,a,b,word,(double)f,d,x);
    // A stream over memory and one over a file in the app's directory.
    char* memory=NULL;size_t size=0;FILE* m=open_memstream(&memory,&size);
    for(int i=0;i<50;++i)fprintf(m,"%d:%x;",i,i*i);
    fclose(m);add(t,"memstream=%zu %016" PRIx64,size,fnv(memory,size));free(memory);
    char path[512];snprintf(path,sizeof path,"%s/libc-stdio.txt",dir);
    FILE* file=fopen(path,"w+");
    if(file) {
        for(int i=0;i<200;++i)fprintf(file,"line %03d %s\n",i,i%2?"odd":"even");
        fflush(file);long end=ftell(file);rewind(file);
        char line[64];int lines=0;unsigned long sum=0;
        while(fgets(line,sizeof line,file)){++lines;sum+=strlen(line);}
        fseek(file,9*13,SEEK_SET);char* got=fgets(line,sizeof line,file);
        add(t,"file end=%ld lines=%d bytes=%lu line9=%s",end,lines,sum,got?line:"(none)");
        fclose(file);unlink(path);
    } else add(t,"fopen failed errno=%d",errno);
}

// ---------------------------------------------------------------- strings
static void section_strings(struct text* t,const char* dir) {
    (void)dir;
    char a[64]="Hello",b[64];
    strcpy(b,a);strcat(b,", world");add(t,"strcat=[%s] len=%zu",b,strlen(b));
    add(t,"strcmp=%d %d %d strncmp=%d",strcmp("abc","abd")<0,strcmp("b","a")>0,strcmp("x","x"),strncmp("abcdef","abcxyz",3));
    add(t,"strchr=%s strrchr=%s strstr=%s",strchr(b,'o'),strrchr(b,'o'),strstr(b,"wor"));
    add(t,"strspn=%zu strcspn=%zu strpbrk=%s",strspn("aaabbbccc","ab"),strcspn("hello world"," "),strpbrk("hello world","ow"));
    add(t,"strcasecmp=%d strncasecmp=%d",strcasecmp("HeLLo","hello"),strncasecmp("ABCD","abcz",3));
    char tok[]="one,two;;three, four";char* save=NULL;int count=0;
    for(char* p=strtok_r(tok,",; ",&save);p;p=strtok_r(NULL,",; ",&save)){add(t,"token %d [%s]",count++,p);}
    char sep[]="a=b=c";char* s=sep;add(t,"strsep=%s",strsep(&s,"="));add(t,"rest=%s",s);
    char* dup=strndup("duplicate me",9);add(t,"strndup=[%s]",dup);free(dup);
    char small[8];add(t,"strlcpy=%zu [%s]",strlcpy(small,"overflowing",sizeof small),small);
    add(t,"strlcat=%zu [%s]",strlcat(small,"++",sizeof small),small);
    char st[32];char* end=stpcpy(st,"stp");end=stpcpy(end,"cpy");add(t,"stpcpy=[%s] %td",st,end-st);
    unsigned char big[70000],other[70000];
    for(size_t i=0;i<sizeof big;++i)big[i]=(unsigned char)(i*7+3);
    memcpy(other,big,sizeof big);memmove(big+1,big,sizeof big-1);memset(big+1000,0x5a,3000);
    add(t,"mem=%016" PRIx64 " cmp=%d chr=%td rchr=%td",fnv((char*)big,sizeof big),memcmp(big,other,sizeof big)!=0,
        (unsigned char*)memchr(big,0x5a,sizeof big)-big,(unsigned char*)memrchr(big,0x5a,sizeof big)-big);
    add(t,"memmem=%td",(char*)memmem("needle in a haystack",20,"hay",3)-"needle in a haystack");
    for(int e=1;e<=40;++e)add(t,"strerror(%d)=%s",e,strerror(e));
    add(t,"strerror(9999)=%s",strerror(9999));
    for(int sig=1;sig<=31;++sig)add(t,"strsignal(%d)=%s",sig,strsignal(sig));
    char buf[16];const char* r=strerror_r(EINVAL,buf,sizeof buf);add(t,"strerror_r=[%s]",r);
}

// ---------------------------------------------------------------- locale C.UTF-8
static void section_locale(struct text* t,const char* dir) {
    (void)dir;
    const char* l=setlocale(LC_ALL,"C.UTF-8");add(t,"setlocale=%s codeset=%s mb_cur_max=%zu",l?l:"(null)",nl_langinfo(CODESET),MB_CUR_MAX);
    const char* hebrew="\xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d \xce\xb1\xce\xb2\xce\xb3 caf\xc3\xa9 \xe4\xb8\xad\xe6\x96\x87 \xf0\x9f\x98\x80";
    wchar_t wide[64];size_t n=mbstowcs(wide,hebrew,64);add(t,"mbstowcs=%zu",n);
    for(size_t i=0;i<n;++i)add(t,"U+%04X upper=%04X lower=%04X alpha=%d digit=%d space=%d punct=%d print=%d width=%d",(unsigned)wide[i],(unsigned)towupper(wide[i]),
        (unsigned)towlower(wide[i]),!!iswalpha(wide[i]),!!iswdigit(wide[i]),!!iswspace(wide[i]),!!iswpunct(wide[i]),!!iswprint(wide[i]),wcwidth(wide[i]));
    char back[128];size_t m=wcstombs(back,wide,sizeof back);add(t,"wcstombs=%zu same=%d",m,strcmp(back,hebrew)==0);
    mbstate_t state;memset(&state,0,sizeof state);wchar_t one;
    add(t,"mbrtowc=%zu U+%04X",mbrtowc(&one,"\xe2\x82\xac",3,&state),(unsigned)one);
    char out[8];memset(&state,0,sizeof state);add(t,"wcrtomb=%zu",wcrtomb(out,0x1F600,&state));
    {ssize_t bad=(ssize_t)mbstowcs(wide,"\xff\xfe",64);int e=errno;add(t,"bad=%zd errno=%d",bad,e);}
    add(t,"wcslen=%zu wcscmp=%d wcschr=%td",wcslen(L"wide string"),wcscmp(L"abc",L"abd")<0,wcschr(L"wide",L'd')-L"wide");
    wchar_t wbuf[64];swprintf(wbuf,64,L"%d-%ls-%.2f",12,L"אב",1.5);char narrow[128];wcstombs(narrow,wbuf,sizeof narrow);add(t,"swprintf=[%s]",narrow);
    struct lconv* lc=localeconv();add(t,"decimal_point=[%s] thousands=[%s]",lc->decimal_point,lc->thousands_sep);
    add(t,"toupper=%c tolower=%c isalpha=%d isxdigit=%d",toupper('q'),tolower('Q'),!!isalpha('z'),!!isxdigit('G'));
    add(t,"strcoll=%d",strcoll("apple","banana")<0);
    for(unsigned c=0x41;c<0x2000;c+=97)add(t,"cp %04X a=%d u=%d l=%d w=%d up=%04X",c,!!iswalpha(c),!!iswupper(c),!!iswlower(c),wcwidth(c),(unsigned)towupper(c));
}

// ---------------------------------------------------------------- malloc
static void section_malloc(struct text* t,const char* dir) {
    (void)dir;
    rng_state=2463534242U;
    enum {N=4000};static unsigned char* blocks[N];static size_t sizes[N];
    int ok=1;size_t total=0;
    for(int round=0;round<4;++round) {
        for(int i=0;i<N;++i) {
            uint32_t r=rng();size_t size=r%7==0?(r%(1<<16)):(r%512)+1;
            if(blocks[i]){for(size_t k=0;k<sizes[i];k+=97)if(blocks[i][k]!=(unsigned char)(i+k))ok=0;free(blocks[i]);}
            blocks[i]=malloc(size);sizes[i]=size;total+=size;
            if(!blocks[i]){ok=0;continue;}
            if(malloc_usable_size(blocks[i])<size || ((uintptr_t)blocks[i]&15))ok=0;
            for(size_t k=0;k<size;k+=97)blocks[i][k]=(unsigned char)(i+k);
        }
        for(int i=0;i<N;i+=3){size_t ns=sizes[i]*2+1;unsigned char* p=realloc(blocks[i],ns);
            if(!p){ok=0;continue;}for(size_t k=0;k<sizes[i];k+=97)if(p[k]!=(unsigned char)(i+k))ok=0;
            for(size_t k=(sizes[i]+96)/97*97;k<ns;k+=97)p[k]=(unsigned char)(i+k);blocks[i]=p;sizes[i]=ns;}
    }
    for(int i=0;i<N;++i){free(blocks[i]);blocks[i]=NULL;}
    int zero=1;for(int i=0;i<64;++i){unsigned char* z=calloc(1000+i,3);for(int k=0;k<(1000+i)*3;++k)if(z[k])zero=0;free(z);}
    int aligned=1;for(size_t a=16;a<=65536;a*=4){void* p=NULL;if(posix_memalign(&p,a,1000)||((uintptr_t)p%a))aligned=0;free(p);
        p=aligned_alloc(a,a*2);if(!p||((uintptr_t)p%a))aligned=0;free(p);p=memalign(a,77);if(!p||((uintptr_t)p%a))aligned=0;free(p);}
    // Through a volatile pointer: the compiler may not assume the allocation succeeds.
    void* (*volatile allocate)(size_t)=malloc;errno=0;void* huge=allocate((size_t)1<<62);int huge_errno=errno;free(huge);
    add(t,"malloc ok=%d total=%zu calloc_zero=%d aligned=%d huge=%s errno=%d",ok,total,zero,aligned,huge?"allocated":"null",huge_errno);
    add(t,"realloc0=%s",realloc(NULL,0)?"pointer":"null");
}

// ---------------------------------------------------------------- pthreads
struct shared {pthread_mutex_t lock;pthread_cond_t ready,taken;int counter,item,have,consumed;long sum;};
static void* incrementer(void* p){struct shared* s=p;for(int i=0;i<20000;++i){pthread_mutex_lock(&s->lock);++s->counter;pthread_mutex_unlock(&s->lock);}return (void*)(intptr_t)7;}
static void* producer(void* p) {
    struct shared* s=p;
    for(int i=1;i<=2000;++i){pthread_mutex_lock(&s->lock);while(s->have)pthread_cond_wait(&s->taken,&s->lock);s->item=i;s->have=1;pthread_cond_signal(&s->ready);pthread_mutex_unlock(&s->lock);}
    return NULL;
}
static pthread_key_t key;static int destructed;static pthread_once_t once=PTHREAD_ONCE_INIT;static int once_runs;
static void destroy(void* v){__atomic_add_fetch(&destructed,(int)(intptr_t)v,__ATOMIC_SEQ_CST);}
static void run_once(void){++once_runs;}
static pthread_barrier_t barrier;static sem_t semaphore;static pthread_rwlock_t rwlock=PTHREAD_RWLOCK_INITIALIZER;static int readers_saw;
static void* keyed(void* p){pthread_once(&once,run_once);pthread_setspecific(key,p);pthread_barrier_wait(&barrier);
    pthread_rwlock_rdlock(&rwlock);__atomic_add_fetch(&readers_saw,1,__ATOMIC_SEQ_CST);pthread_rwlock_unlock(&rwlock);sem_post(&semaphore);return NULL;}
static void* named(void* p){(void)p;pthread_setname_np(pthread_self(),"fixture-named");char name[32]="";pthread_getname_np(pthread_self(),name,sizeof name);
    return strcmp(name,"fixture-named")==0?(void*)1:(void*)0;}
static void* detached(void* p){sem_post((sem_t*)p);return NULL;}
static void section_threads(struct text* t,const char* dir) {
    (void)dir;
    destructed=0;readers_saw=0;  // the suite may run more than once in a process
    struct shared s;memset(&s,0,sizeof s);pthread_mutex_init(&s.lock,NULL);pthread_cond_init(&s.ready,NULL);pthread_cond_init(&s.taken,NULL);
    pthread_t threads[4];void* results[4];
    for(int i=0;i<4;++i)pthread_create(&threads[i],NULL,incrementer,&s);
    for(int i=0;i<4;++i)pthread_join(threads[i],&results[i]);
    add(t,"mutex counter=%d results=%ld%ld%ld%ld",s.counter,(long)(intptr_t)results[0],(long)(intptr_t)results[1],(long)(intptr_t)results[2],(long)(intptr_t)results[3]);
    pthread_t p;pthread_create(&p,NULL,producer,&s);
    for(int i=0;i<2000;++i){pthread_mutex_lock(&s.lock);while(!s.have)pthread_cond_wait(&s.ready,&s.lock);s.sum+=s.item;++s.consumed;s.have=0;pthread_cond_signal(&s.taken);pthread_mutex_unlock(&s.lock);}
    pthread_join(p,NULL);add(t,"cond consumed=%d sum=%ld",s.consumed,s.sum);
    pthread_key_create(&key,destroy);pthread_barrier_init(&barrier,NULL,5);sem_init(&semaphore,0,0);
    pthread_t k[5];for(int i=0;i<5;++i)pthread_create(&k[i],NULL,keyed,(void*)(intptr_t)(i+1));
    for(int i=0;i<5;++i)sem_wait(&semaphore);
    for(int i=0;i<5;++i)pthread_join(k[i],NULL);
    add(t,"key destructed=%d once=%d readers=%d",destructed,once_runs,readers_saw);
    pthread_key_delete(key);pthread_barrier_destroy(&barrier);
    pthread_rwlock_wrlock(&rwlock);int busy=pthread_rwlock_tryrdlock(&rwlock);pthread_rwlock_unlock(&rwlock);add(t,"rwlock busy=%d",busy==EBUSY);
    pthread_t self=pthread_self();add(t,"equal=%d",pthread_equal(self,pthread_self())!=0);
    pthread_t nt;void* named_ok=NULL;pthread_create(&nt,NULL,named,NULL);pthread_join(nt,&named_ok);add(t,"named=%ld",(long)(intptr_t)named_ok);
    pthread_attr_t attr;pthread_attr_init(&attr);pthread_attr_setdetachstate(&attr,PTHREAD_CREATE_DETACHED);pthread_attr_setstacksize(&attr,256*1024);
    size_t stack=0;pthread_attr_getstacksize(&attr,&stack);pthread_t dt;int rc=pthread_create(&dt,&attr,detached,&semaphore);sem_wait(&semaphore);
    add(t,"detached rc=%d stack=%zu",rc,stack);pthread_attr_destroy(&attr);
    pthread_mutexattr_t ma;pthread_mutexattr_init(&ma);pthread_mutexattr_settype(&ma,PTHREAD_MUTEX_RECURSIVE);pthread_mutex_t rm;pthread_mutex_init(&rm,&ma);
    pthread_mutex_lock(&rm);int again=pthread_mutex_lock(&rm);pthread_mutex_unlock(&rm);pthread_mutex_unlock(&rm);
    pthread_mutexattr_settype(&ma,PTHREAD_MUTEX_ERRORCHECK);pthread_mutex_t em;pthread_mutex_init(&em,&ma);pthread_mutex_lock(&em);int deadlock=pthread_mutex_lock(&em);pthread_mutex_unlock(&em);
    add(t,"recursive=%d errorcheck=%d",again,deadlock==EDEADLK);
    struct timespec until;clock_gettime(CLOCK_REALTIME,&until);until.tv_nsec+=20000000;if(until.tv_nsec>=1000000000){until.tv_sec++;until.tv_nsec-=1000000000;}
    pthread_mutex_lock(&s.lock);int timed=pthread_cond_timedwait(&s.ready,&s.lock,&until);pthread_mutex_unlock(&s.lock);add(t,"timedwait=%d",timed==ETIMEDOUT);
}

// ---------------------------------------------------------------- time
static void section_time(struct text* t,const char* dir) {
    (void)dir;
    struct timespec a,b,r;clock_gettime(CLOCK_MONOTONIC,&a);struct timespec pause={0,3000000};nanosleep(&pause,NULL);clock_gettime(CLOCK_MONOTONIC,&b);
    long long elapsed=(b.tv_sec-a.tv_sec)*1000000000LL+(b.tv_nsec-a.tv_nsec);
    add(t,"monotonic_increasing=%d slept_enough=%d",elapsed>0,elapsed>=3000000);
    clock_gettime(CLOCK_REALTIME,&r);add(t,"realtime_after_2025=%d",r.tv_sec>1735689600);
    clock_getres(CLOCK_MONOTONIC,&r);add(t,"res_ok=%d",r.tv_sec==0 && r.tv_nsec>0 && r.tv_nsec<=10000000);
    struct timespec c1,c2;clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&c1);volatile double x=0;for(int i=0;i<3000000;++i)x+=i*0.5;clock_gettime(CLOCK_PROCESS_CPUTIME_ID,&c2);
    add(t,"cputime_ok=%d",(c2.tv_sec>c1.tv_sec) || (c2.tv_sec==c1.tv_sec && c2.tv_nsec>=c1.tv_nsec));
    const time_t fixed[]={0,951782400,1700000000,2147483647,4102444800};
    for(size_t i=0;i<sizeof fixed/sizeof fixed[0];++i) {
        struct tm tm;gmtime_r(&fixed[i],&tm);char text[128];strftime(text,sizeof text,"%Y-%m-%d %H:%M:%S %a %b %j %U %w %Z %z %s",&tm);
        add(t,"gmtime %lld -> %s back=%lld",(long long)fixed[i],text,(long long)timegm(&tm));
    }
    struct tm parsed;memset(&parsed,0,sizeof parsed);const char* rest=strptime("2026-12-08 13:45:07","%Y-%m-%d %H:%M:%S",&parsed);
    add(t,"strptime rest=%d year=%d yday=%d timegm=%lld",rest&&!*rest,parsed.tm_year,parsed.tm_yday,(long long)timegm(&parsed));
    char text[64];struct tm tm2={.tm_year=124,.tm_mon=1,.tm_mday=29,.tm_hour=23,.tm_min=59,.tm_sec=60};
    add(t,"normalized=%lld",(long long)timegm(&tm2));strftime(text,sizeof text,"%F %T",&tm2);add(t,"after=%s",text);
    struct timeval tv;add(t,"gettimeofday=%d",gettimeofday(&tv,NULL)==0 && tv.tv_sec>1735689600);
    add(t,"time_ok=%d",time(NULL)>1735689600);
}

// ---------------------------------------------------------------- files in the app's storage
static int compare_names(const void* a,const void* b){return strcmp(*(char* const*)a,*(char* const*)b);}
static void section_files(struct text* t,const char* dir) {
    char base[512],path[600],other[600];snprintf(base,sizeof base,"%s/libc-files",dir);
    // A previous run's leftovers.
    for(int i=0;i<8;++i){snprintf(path,sizeof path,"%s/f%d",base,i);unlink(path);}
    snprintf(path,sizeof path,"%s/renamed",base);unlink(path);rmdir(base);
    {int made=mkdir(base,0700);int again=mkdir(base,0700)==-1 && errno==EEXIST;add(t,"mkdir=%d exists=%d",made,again);}
    for(int i=0;i<8;++i) {
        snprintf(path,sizeof path,"%s/f%d",base,i);
        int fd=open(path,O_CREAT|O_TRUNC|O_RDWR|O_CLOEXEC,0600);
        char data[3000];for(size_t k=0;k<sizeof data;++k)data[k]=(char)('a'+(k+i)%26);
        ssize_t w=write(fd,data,(size_t)1000*(i%3+1));
        off_t end=lseek(fd,0,SEEK_END);char five[6]={0};ssize_t pr=pread(fd,five,5,10);
        ssize_t pw=pwrite(fd,"XYZ",3,0);off_t pos=lseek(fd,0,SEEK_CUR);
        struct stat st;fstat(fd,&st);
        int fl=fcntl(fd,F_GETFD);int dupfd=dup(fd);char first[4]={0};lseek(dupfd,0,SEEK_SET);ssize_t dr=read(fd,first,3);
        add(t,"file %d fd_small=%d write=%zd end=%lld pread=%zd [%s] pwrite=%zd pos=%lld size=%lld reg=%d cloexec=%d dup_shares=%zd [%s]",i,fd>=3 && fd<64,w,(long long)end,pr,five,pw,
            (long long)pos,(long long)st.st_size,S_ISREG(st.st_mode),(fl&FD_CLOEXEC)!=0,dr,first);
        close(dupfd);close(fd);
    }
    snprintf(path,sizeof path,"%s/f7",base);snprintf(other,sizeof other,"%s/renamed",base);
    {int renamed=rename(path,other);int there=access(other,F_OK);int gone=access(path,F_OK)==-1 && errno==ENOENT;add(t,"rename=%d access=%d gone=%d",renamed,there,gone);}
    snprintf(path,sizeof path,"%s/f6",base);add(t,"truncate=%d",truncate(path,123));
    struct stat st;stat(path,&st);add(t,"truncated size=%lld",(long long)st.st_size);
    int fd=open(path,O_RDONLY);{ssize_t w=write(fd,"x",1);int e=errno;add(t,"write_on_readonly=%zd errno=%d",w,e);}close(fd);
    {int m=open("/data/no/such/file",O_RDONLY);int e=errno;add(t,"missing open=%d errno=%d",m,e);}
    add(t,"stat dir=%d",stat(base,&st)==0 && S_ISDIR(st.st_mode));
    DIR* d=opendir(base);char* names[32];int count=0;struct dirent* e;
    while(d && (e=readdir(d)) && count<32)names[count++]=strdup(e->d_name);
    if(d)closedir(d);
    qsort(names,count,sizeof names[0],compare_names);
    char listing[512]="";for(int i=0;i<count;++i){strcat(listing,names[i]);strcat(listing," ");free(names[i]);}
    add(t,"readdir=%d [%s]",count,listing);
    FILE* f=fopen(other,"a");
    if(f){fprintf(f,"appended");fclose(f);stat(other,&st);add(t,"appended size=%lld",(long long)st.st_size);}
    else{int e=errno;add(t,"append fopen failed errno=%d",e);}
    int pipefd[2];add(t,"pipe=%d",pipe(pipefd));write(pipefd[1],"through a pipe",14);char got[32]={0};ssize_t pn=read(pipefd[0],got,sizeof got-1);close(pipefd[0]);close(pipefd[1]);
    add(t,"pipe read=%zd [%s]",pn,got);
    {int r=rmdir(base);int e=errno;add(t,"rmdir_nonempty=%d errno=%d",r,e);}
    for(int i=0;i<7;++i){snprintf(path,sizeof path,"%s/f%d",base,i);unlink(path);}
    unlink(other);add(t,"rmdir=%d",rmdir(base));
    char cwd[64];add(t,"getcwd=%s",getcwd(cwd,sizeof cwd));
}

// ---------------------------------------------------------------- sorting and searching
static int compare_ints(const void* a,const void* b){int x=*(const int*)a,y=*(const int*)b;return x<y?-1:x>y;}
static void section_sort(struct text* t,const char* dir) {
    (void)dir;
    rng_state=88172645U;static int values[5000];
    for(int i=0;i<5000;++i)values[i]=(int)(rng()%100000)-50000;
    qsort(values,5000,sizeof values[0],compare_ints);
    int sorted=1;for(int i=1;i<5000;++i)if(values[i-1]>values[i])sorted=0;
    add(t,"qsort sorted=%d hash=%016" PRIx64 " min=%d max=%d median=%d",sorted,fnv((const char*)values,sizeof values),values[0],values[4999],values[2500]);
    int hits=0;for(int probe=-50000;probe<50000;probe+=37)if(bsearch(&probe,values,5000,sizeof values[0],compare_ints))++hits;
    add(t,"bsearch hits=%d",hits);
    const char* words[]={"pear","apple","fig","banana","cherry","date","elderberry","grape"};
    const char* copy[8];memcpy(copy,words,sizeof words);qsort(copy,8,sizeof copy[0],compare_names);
    add(t,"words %s %s %s %s %s %s %s %s",copy[0],copy[1],copy[2],copy[3],copy[4],copy[5],copy[6],copy[7]);
    long long numbers[100];for(int i=0;i<100;++i)numbers[i]=(long long)rng()*rng();
    add(t,"llabs=%lld div=%d/%d ldiv=%ld/%ld",llabs(-1234567890123LL),div(-17,5).quot,div(-17,5).rem,ldiv(1000001,7).quot,ldiv(1000001,7).rem);
    (void)numbers;
}

// ---------------------------------------------------------------- number parsing
static void section_strtod(struct text* t,const char* dir) {
    (void)dir;
    const char* inputs[]={"0","-0.0","3.14159","1e10","1e-320","4.9e-324","1e400","-1e400","0x1.8p3","0x1p-1074","inf","-INFINITY","nan","nan(123)",
        "  +12.5e+2xyz","1.7976931348623157e308","2.2250738585072014e-308","123abc",".5","5.","1e","0x","  ","9999999999999999999999"};
    for(size_t i=0;i<sizeof inputs/sizeof inputs[0];++i) {
        char* end;errno=0;double d=strtod(inputs[i],&end);int e1=errno;errno=0;float f=strtof(inputs[i],NULL);int e2=errno;
        errno=0;long double ld=strtold(inputs[i],NULL);
        add(t,"strtod(%s)=%a end=%td errno=%d strtof=%a errno=%d strtold=%La",inputs[i],d,end-inputs[i],e1,(double)f,e2,ld);
    }
    const char* ints[]={"0","-123","0x7fffffffffffffff","9223372036854775808","-9223372036854775809","0777","0b101","  42zz","+0x1F","18446744073709551615","18446744073709551616"};
    for(size_t i=0;i<sizeof ints/sizeof ints[0];++i) {
        char* end;errno=0;long l=strtol(ints[i],&end,0);int e1=errno;errno=0;unsigned long ul=strtoul(ints[i],NULL,0);int e2=errno;
        errno=0;long long ll=strtoll(ints[i],NULL,10);int e3=errno;
        add(t,"strtol(%s)=%ld end=%td errno=%d strtoul=%lu errno=%d strtoll10=%lld errno=%d",ints[i],l,end-ints[i],e1,ul,e2,ll,e3);
    }
    add(t,"atof=%a atoi=%d atol=%ld strtoimax=%jd",atof("2.5e-3"),atoi("  -77x"),atol("123456789012"),strtoimax("-99",NULL,10));
    char text[64];for(double v=1e-5;v<1e15;v*=13.7){snprintf(text,sizeof text,"%.17g",v);add(t,"roundtrip %s %d",text,strtod(text,NULL)==v);}
}

// ---------------------------------------------------------------- randomness, environment, dl
static void section_misc(struct text* t,const char* dir) {
    (void)dir;
    unsigned char a[32],b[32];ssize_t n1=getrandom(a,sizeof a,0),n2=getrandom(b,sizeof b,GRND_NONBLOCK);
    add(t,"getrandom=%zd/%zd differ=%d",n1,n2,memcmp(a,b,sizeof a)!=0);
    uint32_t r1=arc4random(),r2=arc4random();unsigned char c[64];arc4random_buf(c,sizeof c);add(t,"arc4random differ=%d uniform_ok=%d",r1!=r2,arc4random_uniform(10)<10);
    setenv("ANDRODOS_FIXTURE","value=1",1);add(t,"getenv=%s",getenv("ANDRODOS_FIXTURE"));unsetenv("ANDRODOS_FIXTURE");add(t,"unset=%s",getenv("ANDRODOS_FIXTURE")?"still":"gone");
    void* printf_address=dlsym(RTLD_DEFAULT,"printf");add(t,"dlsym(printf)=%s",printf_address?"found":"missing");
    void* self=dlsym(RTLD_DEFAULT,"fixture_libc_text");Dl_info info;memset(&info,0,sizeof info);
    add(t,"dladdr=%d sname=%s",self?dladdr(self,&info):-1,info.dli_sname?info.dli_sname:"(null)");
    add(t,"dlopen(missing)=%s",dlopen("libandrodos-missing.so",RTLD_NOW)?"loaded":"null");
    add(t,"pagesize=%ld getpid_ok=%d gettid_ok=%d",sysconf(_SC_PAGESIZE),getpid()>0,gettid()>0);
    add(t,"page_size=%zu",(size_t)getpagesize());
}

// The suite: each section's text and its hash.
static char* run_suite(const char* dir,char** full) {
    struct text all={0};char* result=malloc(2048);result[0]=0;
    struct {const char* name;void (*run)(struct text*,const char*);} sections[]={
        {"printf",section_printf},{"strings",section_strings},
        {"locale",section_locale},{"malloc",section_malloc},
        {"threads",section_threads},{"time",section_time},
        {"files",section_files},{"sort",section_sort},
        {"strtod",section_strtod},{"misc",section_misc}};
    for(size_t i=0;i<sizeof sections/sizeof sections[0];++i) {
        struct text t={0};sections[i].run(&t,dir);
        char entry[64];snprintf(entry,sizeof entry,"%s%s=%016" PRIx64,i?" ":"",sections[i].name,t.data?fnv(t.data,t.length):0);strcat(result,entry);
        add(&all,"== %s",sections[i].name);if(t.data)append(&all,t.data,t.length);free(t.data);
    }
    *full=all.data;return result;
}
// For the Linux comparison runner (and debugging): the result, and the full text.
__attribute__((visibility("default"))) char* fixture_libc_text(const char* dir,char** result) {
    char* full=NULL;*result=run_suite(dir,&full);return full;
}

JNIEXPORT jstring JNICALL
Java_com_androdos_resourcefixture_ResourceActivity_nativeLibc(JNIEnv* env,jclass type,jstring directory) {
    (void)type;
    const char* dir=(*env)->GetStringUTFChars(env,directory,NULL);if(!dir)return NULL;
    char* full=NULL;char* result=run_suite(dir,&full);
    char path[600];snprintf(path,sizeof path,"%s/native-libc-full.txt",dir);
    int fd=open(path,O_CREAT|O_TRUNC|O_WRONLY,0600);if(fd>=0){if(full)write(fd,full,strlen(full));close(fd);}
    (*env)->ReleaseStringUTFChars(env,directory,dir);
    jstring out=(*env)->NewStringUTF(env,result);free(result);free(full);return out;
}
