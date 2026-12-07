// Runs Android's libz.so over fixed deterministic inputs and prints every
// result (return codes, sizes, SHA-256 of produced bytes, checksums, messages)
// one per line.  scripts/bionic-libz-compare.py runs it under Google's own
// linker64 and libc.so, once with Google's libz.so and once with the
// source-built one, and requires the same output.  Usage: libz-compare <dir>
// (an empty directory for the gzip files).  Built against the zlib.h of the
// pinned source (ZLIB_CONST, as libz.so is built).
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <zlib.h>

// The *64 entry points libz.so exports; zlib.h declares them only with
// _LFS64_LARGEFILE, which bionic does not define (z_off64_t is z_off_t, 64-bit here).
gzFile gzopen64(const char*,const char*);
z_off_t gzseek64(gzFile,z_off_t,int);
z_off_t gztell64(gzFile);
z_off_t gzoffset64(gzFile);
uLong adler32_combine64(uLong,uLong,z_off_t);
uLong crc32_combine64(uLong,uLong,z_off_t);
uLong crc32_combine_gen64(z_off_t);

// ---------------------------------------------------------------- SHA-256
typedef struct {uint32_t h[8];uint64_t n;unsigned char b[64];size_t used;} Sha;
static const uint32_t K[64]={0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,
    0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,
    0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,
    0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,
    0xf40e3585,0x106aa070,0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,
    0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
#define ROR(x,n) (((x)>>(n))|((x)<<(32-(n))))
static void sha_block(Sha* s,const unsigned char* p) {
    uint32_t w[64],a,b,c,d,e,f,g,h;
    for(int i=0;i<16;i++)w[i]=(uint32_t)p[4*i]<<24|(uint32_t)p[4*i+1]<<16|(uint32_t)p[4*i+2]<<8|p[4*i+3];
    for(int i=16;i<64;i++)w[i]=w[i-16]+(ROR(w[i-15],7)^ROR(w[i-15],18)^(w[i-15]>>3))+w[i-7]+(ROR(w[i-2],17)^ROR(w[i-2],19)^(w[i-2]>>10));
    a=s->h[0];b=s->h[1];c=s->h[2];d=s->h[3];e=s->h[4];f=s->h[5];g=s->h[6];h=s->h[7];
    for(int i=0;i<64;i++) {
        uint32_t t1=h+(ROR(e,6)^ROR(e,11)^ROR(e,25))+((e&f)^(~e&g))+K[i]+w[i],t2=(ROR(a,2)^ROR(a,13)^ROR(a,22))+((a&b)^(a&c)^(b&c));
        h=g;g=f;f=e;e=d+t1;d=c;c=b;b=a;a=t1+t2;
    }
    s->h[0]+=a;s->h[1]+=b;s->h[2]+=c;s->h[3]+=d;s->h[4]+=e;s->h[5]+=f;s->h[6]+=g;s->h[7]+=h;
}
static void sha_init(Sha* s) {
    static const uint32_t iv[8]={0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    memcpy(s->h,iv,sizeof iv);s->n=0;s->used=0;
}
static void sha_add(Sha* s,const void* data,size_t n) {
    const unsigned char* p=data;s->n+=n;
    while(n) {size_t k=64-s->used;if(k>n)k=n;memcpy(s->b+s->used,p,k);s->used+=k;p+=k;n-=k;if(s->used==64){sha_block(s,s->b);s->used=0;}}
}
static const char* sha_hex(Sha* s) {
    static char ring[8][65];static int turn;char* out=ring[turn++&7];  // several digests per printf
    uint64_t bits=s->n*8;unsigned char pad=0x80,zero=0,len[8];
    for(int i=0;i<8;i++)len[i]=(unsigned char)(bits>>(56-8*i));
    sha_add(s,&pad,1);while(s->used!=56)sha_add(s,&zero,1);sha_add(s,len,8);
    for(int i=0;i<8;i++)snprintf(out+8*i,9,"%08x",s->h[i]);
    return out;
}
static const char* digest(const void* data,size_t n){Sha s;sha_init(&s);sha_add(&s,data,n);return sha_hex(&s);}

// ---------------------------------------------------------------- inputs
typedef struct {const char* name;unsigned char* data;size_t size;} Input;
static uint64_t rng=0x9e3779b97f4a7c15ULL;
static uint64_t next(void){rng^=rng<<13;rng^=rng>>7;rng^=rng<<17;return rng;}
static void text(unsigned char* out,size_t size) {
    static const char* words[]={"the","zlib","compression","library","deflate","inflate","stream","window","huffman","android","windows",
        "שלום","data","of","and","a","to","in","is","that","for","it","as","was","with","be","by","on","not","he","this","are","or",
        "his","from","at","which","but","have","an","had","they","you","were","their","one","all","we","can","her","has","there","been"};
    size_t at=0;
    while(at<size) {
        const char* w=words[next()%(sizeof words/sizeof words[0])];size_t n=strlen(w);
        for(size_t i=0;i<n && at<size;i++)out[at++]=(unsigned char)w[i];
        if(at<size)out[at++]=(next()%11==0)?'\n':(next()%7==0)?',':' ';
    }
}
static Input make(const char* name,size_t size,int kind) {
    Input in={name,malloc(size?size:1),size};
    if(kind==0)memset(in.data,0,size);
    else if(kind==1)text(in.data,size);
    else if(kind==2)for(size_t i=0;i<size;i++)in.data[i]=(unsigned char)(next()>>32);
    else {  // mixed ~1 MB: text, random, runs, repeats, binary ramps
        size_t at=0;
        while(at<size) {
            size_t n=1+next()%20000;if(n>size-at)n=size-at;
            switch(next()%5) {
            case 0:text(in.data+at,n);break;
            case 1:for(size_t i=0;i<n;i++)in.data[at+i]=(unsigned char)(next()>>40);break;
            case 2:memset(in.data+at,(int)(next()&0xff),n);break;
            case 3:for(size_t i=0;i<n;i++)in.data[at+i]=at>=300?in.data[at+i-300+(i%300)]:(unsigned char)i;break;
            default:for(size_t i=0;i<n;i++)in.data[at+i]=(unsigned char)(i*7+(i>>8));break;
            }
            at+=n;
        }
    }
    return in;
}

// ---------------------------------------------------------------- deflate/inflate
static unsigned char* deflate_all(const Input* in,int level,int method,int wbits,int mem,int strategy,size_t* outlen,int* rc,uLong* bound) {
    z_stream z;memset(&z,0,sizeof z);
    *rc=deflateInit2(&z,level,method,wbits,mem,strategy);if(*rc!=Z_OK){*outlen=0;*bound=0;return NULL;}
    *bound=deflateBound(&z,in->size);
    unsigned char* out=malloc(*bound+64);
    z.next_in=in->data;z.avail_in=(uInt)in->size;z.next_out=out;z.avail_out=(uInt)(*bound+64);
    *rc=deflate(&z,Z_FINISH);*outlen=z.total_out;
    int end=deflateEnd(&z);if(*rc==Z_STREAM_END)*rc=end;
    return out;
}
static void inflate_check(const char* label,const Input* in,const unsigned char* comp,size_t n,int wbits,size_t in_chunk,size_t out_chunk) {
    z_stream z;memset(&z,0,sizeof z);
    int rc=inflateInit2(&z,wbits);if(rc!=Z_OK){printf("%s inflate init=%d\n",label,rc);return;}
    unsigned char* out=malloc(in->size+1);size_t at=0,fed=0;Sha s;sha_init(&s);
    unsigned char* buf=malloc(out_chunk);
    for(;;) {
        if(!z.avail_in && fed<n){z.next_in=comp+fed;z.avail_in=(uInt)((n-fed)<in_chunk?(n-fed):in_chunk);fed+=z.avail_in;}
        z.next_out=buf;z.avail_out=(uInt)out_chunk;
        rc=inflate(&z,Z_NO_FLUSH);
        size_t got=out_chunk-z.avail_out;sha_add(&s,buf,got);
        if(at+got<=in->size)memcpy(out+at,buf,got);at+=got;
        if(rc!=Z_OK)break;
        if(!got && !z.avail_in && fed>=n)break;
    }
    printf("%s inflate in=%zu out=%zu rc=%d total_in=%lu total_out=%lu adler=%08lx data_type=%d same=%d sha=%s msg=%s\n",label,in_chunk,out_chunk,rc,
           z.total_in,z.total_out,z.adler,z.data_type,at==in->size && !memcmp(out,in->data,in->size),sha_hex(&s),z.msg?z.msg:"-");
    printf("%s inflateEnd=%d\n",label,inflateEnd(&z));
    free(out);free(buf);
}

static void streaming_deflate(const Input* in,int level) {
    z_stream z;memset(&z,0,sizeof z);
    char label[96];snprintf(label,sizeof label,"stream %s l=%d",in->name,level);
    int rc=deflateInit2(&z,level,Z_DEFLATED,15,8,Z_DEFAULT_STRATEGY);
    size_t cap=deflateBound(&z,in->size)*2+4096,pos=0;unsigned char* out=malloc(cap);size_t at=0;
    int step=0;Sha calls;sha_init(&calls);
    while(rc==Z_OK || rc==Z_BUF_ERROR) {
        size_t n=pos<in->size?(in->size-pos<1000?in->size-pos:1000):0;
        z.next_in=in->data+pos;z.avail_in=(uInt)n;pos+=n;
        int flush=pos>=in->size?Z_FINISH:(step%40==39)?Z_SYNC_FLUSH:(step%97==96)?Z_FULL_FLUSH:(step%53==52)?Z_PARTIAL_FLUSH:(step%71==70)?Z_BLOCK:Z_NO_FLUSH;
        if(step==150){int p=deflateParams(&z,9-level,level==5?Z_FILTERED:Z_RLE);sha_add(&calls,&p,sizeof p);at=z.total_out;}  // it may flush output
        if(step==300){unsigned pending=0;int bits=0;int p=deflatePending(&z,&pending,&bits);sha_add(&calls,&p,sizeof p);sha_add(&calls,&pending,sizeof pending);sha_add(&calls,&bits,sizeof bits);}
        do {
            z.next_out=out+at;z.avail_out=(uInt)((cap-at)<37?(cap-at):37);
            rc=deflate(&z,flush);at=z.total_out;sha_add(&calls,&rc,sizeof rc);
        } while(z.avail_out==0 && at<cap);
        step++;
        if(flush==Z_FINISH && rc==Z_STREAM_END)break;
    }
    printf("%s rc=%d len=%zu adler=%08lx sha=%s calls=%s end=%d\n",label,rc,at,z.adler,digest(out,at),sha_hex(&calls),deflateEnd(&z));
    inflate_check(label,in,out,at,15,1,4096);
    inflate_check(label,in,out,at,15,4096,61);
    free(out);
}

static void dictionary_cases(const Input* text_in) {
    // A preset dictionary (zlib wrapper), deflateCopy, deflateReset, deflatePrime and deflateTune.
    const unsigned char* dict=text_in->data;const uInt dict_len=32768;
    Input part={"text-tail",text_in->data+dict_len,text_in->size-dict_len>100000?100000:text_in->size-dict_len};
    for(int level=1;level<=9;level+=4) {
        z_stream z,copy;memset(&z,0,sizeof z);memset(&copy,0,sizeof copy);
        int rc=deflateInit(&z,level),rd=deflateSetDictionary(&z,dict,dict_len);
        unsigned char got[32768];uInt got_len=sizeof got;int rg=deflateGetDictionary(&z,got,&got_len);
        int rt=deflateTune(&z,8,16,64,128);
        size_t cap=deflateBound(&z,part.size)+1024;unsigned char* out=malloc(cap);unsigned char* out2=malloc(cap);
        z.next_in=part.data;z.avail_in=(uInt)(part.size/2);z.next_out=out;z.avail_out=(uInt)cap;
        int r1=deflate(&z,Z_NO_FLUSH);int rc_copy=deflateCopy(&copy,&z);
        z.avail_in=(uInt)(part.size-part.size/2);int r2=deflate(&z,Z_FINISH);
        copy.next_out=out2+(copy.next_out-out);copy.avail_out=(uInt)(cap-(copy.next_out-out2));memcpy(out2,out,(size_t)(copy.next_out-out2));
        copy.avail_in=(uInt)(part.size-part.size/2);int r3=deflate(&copy,Z_FINISH);
        printf("dict l=%d init=%d set=%d get=%d getlen=%u getsha=%s tune=%d r1=%d copy=%d r2=%d r3=%d len=%lu sha=%s copylen=%lu copysha=%s adler=%08lx\n",level,rc,rd,rg,got_len,
               digest(got,got_len),rt,r1,rc_copy,r2,r3,z.total_out,digest(out,z.total_out),copy.total_out,digest(out2,copy.total_out),z.adler);
        // Inflate: Z_NEED_DICT, then the dictionary.
        z_stream i;memset(&i,0,sizeof i);unsigned char* back=malloc(part.size+16);
        inflateInit(&i);i.next_in=out;i.avail_in=(uInt)z.total_out;i.next_out=back;i.avail_out=(uInt)part.size+16;
        int a=inflate(&i,Z_NO_FLUSH);int b=inflateSetDictionary(&i,dict,dict_len);
        unsigned char idict[32768];uInt idict_len=sizeof idict;int c=inflateGetDictionary(&i,idict,&idict_len);
        int d=inflate(&i,Z_FINISH);
        long mark=inflateMark(&i);int ie=inflateEnd(&i);
        printf("dict l=%d inflate need=%d set=%d get=%d getlen=%u fin=%d out=%lu same=%d mark=%ld end=%d\n",level,a,b,c,idict_len,d,i.total_out,
               i.total_out==part.size && !memcmp(back,part.data,part.size),mark,ie);
        // deflateReset and deflatePrime: raw deflate after three priming bits.
        deflateEnd(&copy);int rk=deflateResetKeep(&z);int rr=deflateReset(&z);printf("dict l=%d resetkeep=%d\n",level,rk);
        int rp=deflatePrime(&z,3,5);z.next_in=part.data;z.avail_in=1000;z.next_out=out;z.avail_out=(uInt)cap;int rf=deflate(&z,Z_FINISH);
        printf("dict l=%d reset=%d prime=%d fin=%d len=%lu sha=%s end=%d\n",level,rr,rp,rf,z.total_out,digest(out,z.total_out),deflateEnd(&z));
        free(out);free(out2);free(back);
    }
}

static void gzip_header_cases(const Input* in) {
    // deflateSetHeader / inflateGetHeader (gzip wrapper with name, comment, extra, time).
    z_stream z;memset(&z,0,sizeof z);deflateInit2(&z,6,Z_DEFLATED,31,8,Z_DEFAULT_STRATEGY);
    gz_header h;memset(&h,0,sizeof h);
    h.text=1;h.time=1234567890;h.os=3;h.extra=(Bytef*)"EXTRA-FIELD";h.extra_len=11;h.name=(Bytef*)"name.txt";h.comment=(Bytef*)"a comment";h.hcrc=1;
    int rh=deflateSetHeader(&z,&h);size_t cap=deflateBound(&z,in->size)+256;unsigned char* out=malloc(cap);
    z.next_in=in->data;z.avail_in=(uInt)in->size;z.next_out=out;z.avail_out=(uInt)cap;int rc=deflate(&z,Z_FINISH);
    printf("gzheader set=%d rc=%d len=%lu sha=%s crc=%08lx end=%d\n",rh,rc,z.total_out,digest(out,z.total_out),z.adler,deflateEnd(&z));
    z_stream i;memset(&i,0,sizeof i);inflateInit2(&i,47);
    gz_header g;memset(&g,0,sizeof g);unsigned char extra[64],name[64],comment[64];
    g.extra=extra;g.extra_max=sizeof extra;g.name=name;g.name_max=sizeof name;g.comment=comment;g.comm_max=sizeof comment;
    int rg=inflateGetHeader(&i,&g);unsigned char* back=malloc(in->size+1);
    i.next_in=out;i.avail_in=(uInt)z.total_out;i.next_out=back;i.avail_out=(uInt)in->size+1;int ri=inflate(&i,Z_FINISH);
    printf("gzheader get=%d inflate=%d done=%d text=%d time=%lu os=%d xlen=%u name=%s comment=%s hcrc=%d same=%d end=%d\n",rg,ri,g.done,g.text,g.time,g.os,g.extra_len,
           name,comment,g.hcrc,i.total_out==in->size && !memcmp(back,in->data,in->size),inflateEnd(&i));
    // inflateValidate(0) skips the check; corrupt the trailer and compare both.
    out[z.total_out-5]^=0x55;
    for(int check=1;check>=0;check--) {
        memset(&i,0,sizeof i);inflateInit2(&i,31);int rv=inflateValidate(&i,check);
        i.next_in=out;i.avail_in=(uInt)z.total_out;i.next_out=back;i.avail_out=(uInt)in->size+1;int r=inflate(&i,Z_FINISH);
        printf("gzheader validate=%d rv=%d rc=%d msg=%s end=%d\n",check,rv,r,i.msg?i.msg:"-",inflateEnd(&i));
    }
    free(out);free(back);
}

static void corrupt_cases(const Input* in) {
    // Damaged zlib streams: return codes and the exact messages.
    size_t n;int rc;uLong bound;unsigned char* comp=deflate_all(in,6,Z_DEFLATED,15,8,Z_DEFAULT_STRATEGY,&n,&rc,&bound);
    unsigned char* back=malloc(in->size+64);
    for(int k=0;k<40;k++) {
        unsigned char* bad=malloc(n);memcpy(bad,comp,n);size_t where=(size_t)(k==0?0:k==1?1:k==2?n-1:k==3?n-4:(next()%n));bad[where]^=(unsigned char)(1u<<(k%8));
        z_stream i;memset(&i,0,sizeof i);inflateInit(&i);i.next_in=bad;i.avail_in=(uInt)n;i.next_out=back;i.avail_out=(uInt)in->size+64;
        int r=inflate(&i,Z_FINISH);int sync=Z_OK;
        if(r==Z_DATA_ERROR){sync=inflateSync(&i);}
        int point=inflateSyncPoint(&i);
        printf("corrupt %d at=%zu rc=%d msg=%s out=%lu sync=%d syncpoint=%d",k,where,r,i.msg?i.msg:"-",i.total_out,sync,point);printf(" end=%d\n",inflateEnd(&i));
        free(bad);
    }
    // Truncated stream, inflateCopy, inflateReset2, inflatePrime and inflateUndermine.
    z_stream i,j;memset(&i,0,sizeof i);memset(&j,0,sizeof j);inflateInit(&i);
    i.next_in=comp;i.avail_in=(uInt)(n/2);i.next_out=back;i.avail_out=(uInt)in->size+64;int r1=inflate(&i,Z_NO_FLUSH);
    int rcpy=inflateCopy(&j,&i);i.avail_in=(uInt)(n-n/2);int r2=inflate(&i,Z_FINISH);
    unsigned char* back2=malloc(in->size+64);size_t done=(size_t)(j.next_out-back);memcpy(back2,back,done);j.next_out=back2+done;
    j.avail_in=(uInt)(n-n/2-1);int r3=inflate(&j,Z_FINISH);
    unsigned long codes=inflateCodesUsed(&i);
    printf("inflate half=%d copy=%d rest=%d out=%lu truncated=%d out2=%lu msg=%s codes=%lu\n",r1,rcpy,r2,i.total_out,r3,j.total_out,j.msg?j.msg:"-",codes);
    int rs=inflateReset(&i),rk=inflateResetKeep(&i),rs2=inflateReset2(&i,-15),rpr=inflatePrime(&i,3,5),ru=inflateUndermine(&i,1),e1=inflateEnd(&i),e2=inflateEnd(&j);
    printf("inflate reset=%d keep=%d reset2=%d prime=%d undermine=%d end=%d end2=%d\n",rs,rk,rs2,rpr,ru,e1,e2);
    free(comp);free(back);free(back2);
}

static unsigned back_in(void* desc,z_const unsigned char** buf){Input* in=desc;*buf=in->data;return (unsigned)in->size;}
static int back_out(void* desc,unsigned char* buf,unsigned len){sha_add((Sha*)desc,buf,len);return 0;}
static void inflate_back_cases(const Input* in) {
    // inflateBack over raw deflate streams (window bits 15).
    for(int level=0;level<=9;level+=3) {
        size_t n;int rc;uLong bound;unsigned char* comp=deflate_all(in,level,Z_DEFLATED,-15,8,Z_DEFAULT_STRATEGY,&n,&rc,&bound);
        z_stream z;memset(&z,0,sizeof z);unsigned char* window=malloc(32768);int ri=inflateBackInit(&z,15,window);
        Input c={"raw",comp,n};Sha s;sha_init(&s);int r=inflateBack(&z,back_in,&c,back_out,&s);
        printf("inflateBack l=%d init=%d rc=%d sha=%s msg=%s end=%d\n",level,ri,r,sha_hex(&s),z.msg?z.msg:"-",inflateBackEnd(&z));
        free(comp);free(window);
    }
}

static void utility_cases(Input* inputs,int count) {
    extern const char deflate_copyright[],inflate_copyright[];
    printf("zlibVersion=%s ZLIB_VERSION=%s compileflags=%08lx\n",zlibVersion(),ZLIB_VERSION,zlibCompileFlags());
    printf("copyright deflate=%s",deflate_copyright);printf("copyright inflate=%s",inflate_copyright);printf("\n");
    for(int e=-7;e<=2;e++)printf("zError %d=%s\n",e,zError(e));
    printf("crc_table sha=%s\n",digest(get_crc_table(),256*sizeof(z_crc_t)));
    static const uLong sizes[]={0,1,2,10,100,1000,16383,16384,65535,65536,100000,1048576,1048577,16777216,0x7fffffffUL};
    for(size_t k=0;k<sizeof sizes/sizeof sizes[0];k++)printf("compressBound %lu=%lu\n",sizes[k],compressBound(sizes[k]));
    for(int k=0;k<count;k++) {
        const Input* in=&inputs[k];
        printf("crc32 %s=%08lx adler32=%08lx crc32_z=%08lx adler32_z=%08lx\n",in->name,crc32(0,in->data,(uInt)in->size),adler32(1,in->data,(uInt)in->size),
               crc32_z(0,in->data,in->size),adler32_z(1,in->data,in->size));
        // Every length up to 300 at every alignment up to 16 (the SIMD paths' edges), then sparse lengths.
        Sha sc,sa;sha_init(&sc);sha_init(&sa);
        for(size_t off=0;off<16 && off<in->size;off++)
            for(size_t len=0;len<=300 && off+len<=in->size;len++) {
                uLong c=crc32(0x12345678UL*(len&1),in->data+off,(uInt)len),a=adler32(len?(uLong)len:1,in->data+off,(uInt)len);sha_add(&sc,&c,sizeof c);sha_add(&sa,&a,sizeof a);
            }
        for(size_t len=301;len<in->size;len=len*3/2+17) {
            uLong c=crc32(0,in->data+(len%13),(uInt)(len-(len%13))),a=adler32(1,in->data+(len%13),(uInt)(len-(len%13)));sha_add(&sc,&c,sizeof c);sha_add(&sa,&a,sizeof a);
        }
        printf("crc32-grid %s=%s\n",in->name,sha_hex(&sc));printf("adler32-grid %s=%s\n",in->name,sha_hex(&sa));
        // Combining: every split point class.
        for(size_t split=0;split<=in->size;split+=in->size/7+1) {
            uLong c1=crc32(0,in->data,(uInt)split),c2=crc32(0,in->data+split,(uInt)(in->size-split));
            uLong a1=adler32(1,in->data,(uInt)split),a2=adler32(1,in->data+split,(uInt)(in->size-split));
            uLong op=crc32_combine_gen((z_off_t)(in->size-split));
            printf("combine %s split=%zu crc=%08lx crc64=%08lx crcop=%08lx gen64=%08lx adler=%08lx adler64=%08lx\n",in->name,split,crc32_combine(c1,c2,(z_off_t)(in->size-split)),
                   crc32_combine64(c1,c2,(z_off_t)(in->size-split)),crc32_combine_op(c1,c2,op),crc32_combine_gen64((z_off_t)(in->size-split)),
                   adler32_combine(a1,a2,(z_off_t)(in->size-split)),adler32_combine64(a1,a2,(z_off_t)(in->size-split)));
        }
        // compress/compress2/uncompress/uncompress2.
        uLongf len=compressBound(in->size);unsigned char* c=malloc(len);int r=compress(c,&len,in->data,in->size);
        printf("compress %s rc=%d len=%lu sha=%s\n",in->name,r,len,digest(c,len));
        for(int level=-1;level<=9;level++) {
            uLongf l2=compressBound(in->size);int r2=compress2(c,&l2,in->data,in->size,level);
            unsigned char* back=malloc(in->size+1);uLongf bl=in->size+1;int u=uncompress(back,&bl,c,l2);
            uLongf bl2=in->size/2;uLong srclen=l2;int u2=uncompress2(back,&bl2,c,&srclen);
            printf("compress2 %s l=%d rc=%d len=%lu sha=%s uncompress=%d out=%lu same=%d uncompress2-short=%d out=%lu src=%lu\n",in->name,level,r2,l2,digest(c,l2),
                   u,bl,bl==in->size && !memcmp(back,in->data,in->size),u2,bl2,srclen);
            free(back);
        }
        free(c);
    }
}

static void deflate_grid(Input* inputs,int count) {
    static const int strategies[]={Z_DEFAULT_STRATEGY,Z_FILTERED,Z_HUFFMAN_ONLY,Z_RLE,Z_FIXED};
    static const int wbits[]={15,-15,31,9,-9,25};
    for(int k=0;k<count;k++) {
        const Input* in=&inputs[k];
        for(int level=-1;level<=9;level++)for(int s=0;s<5;s++)for(int w=0;w<6;w++)for(int mem=1;mem<=9;mem+=(level==6 && s==0)?1:8) {
            if(in->size>500000 && (w>=3 || mem!=9))continue;     // the large input: zlib, raw and gzip wrappers, memLevel 9 only
            if(in->size>500000 && mem==9 && level!=6 && s!=0 && w!=0)continue;
            size_t n;int rc;uLong bound;
            unsigned char* comp=deflate_all(in,level,Z_DEFLATED,wbits[w],mem,strategies[s],&n,&rc,&bound);
            char label[96];snprintf(label,sizeof label,"deflate %s l=%d s=%d w=%d m=%d",in->name,level,strategies[s],wbits[w],mem);
            printf("%s rc=%d len=%zu bound=%lu sha=%s\n",label,rc,n,bound,comp?digest(comp,n):"-");
            if(comp) {
                int iw=wbits[w]==9?15:wbits[w]==-9?-15:wbits[w]==25?47:wbits[w];  // a larger window also inflates; 47 detects the wrapper
                inflate_check(label,in,comp,n,iw,in->size+16,in->size+16);
                if(in->size<500000 && level%3==0 && w<3)inflate_check(label,in,comp,n,iw,17,61);
            }
            free(comp);
        }
    }
}

static void gz_cases(const char* dir,const Input* text_in,const Input* mixed) {
    char path[4096],path2[4096],path3[4096];snprintf(path,sizeof path,"%s/test.gz",dir);snprintf(path2,sizeof path2,"%s/plain.txt",dir);snprintf(path3,sizeof path3,"%s/missing/none.gz",dir);
    // Write: gzbuffer, gzwrite, gzprintf, gzputs, gzputc, gzsetparams, gzflush, gzfwrite.
    gzFile f=gzopen(path,"wb6");
    int rb=gzbuffer(f,8192);int w1=gzwrite(f,text_in->data,(unsigned)text_in->size);
    int p1=gzprintf(f,"%d %s %08x %5.2f|%-6s|\n",-42,"printf",0xdeadbeefu,3.25,"left");int p2=gzputs(f,"a line of text\n");int p3=gzputc(f,'Z');
    int sp=gzsetparams(f,9,Z_FILTERED);int w2=gzwrite(f,mixed->data,(unsigned)mixed->size);int fl=gzflush(f,Z_SYNC_FLUSH);
    z_size_t fw=gzfwrite(text_in->data,7,1000,f);long tell=(long)gztell(f);long off=(long)gzoffset(f);
    int errnum=0;const char* em=gzerror(f,&errnum);
    int cl=gzclose(f);
    printf("gzwrite buffer=%d write=%d printf=%d puts=%d putc=%d setparams=%d write2=%d flush=%d fwrite=%zu tell=%ld offset=%ld error=%d:%s close=%d\n",rb,w1,p1,p2,p3,sp,w2,fl,(size_t)fw,tell,off,errnum,em,cl);
    // Append (a second gzip member) with gzopen64 and gzclose_w.
    f=gzopen64(path,"ab1");int w3=gzwrite(f,"appended member\n",16);printf("gzappend write=%d close_w=%d\n",w3,gzclose_w(f));
    // The file's exact bytes.
    FILE* raw=fopen(path,"rb");static unsigned char file[4<<20];size_t flen=fread(file,1,sizeof file,raw);fclose(raw);
    printf("gzfile len=%zu sha=%s\n",flen,digest(file,flen));
    // Read back: gzdirect, gzread, gzgets, gzgetc, gzungetc, gzseek, gztell, gzrewind, gzeof, gzfread, gzclearerr.
    f=gzopen(path,"rb");Sha s;sha_init(&s);static unsigned char buf[65536];
    printf("gzread direct=%d buffer=%d\n",gzdirect(f),gzbuffer(f,4096));
    int r=gzread(f,buf,1000);sha_add(&s,buf,r>0?(size_t)r:0);char line[200];char* g=gzgets(f,line,sizeof line);
    int c1=gzgetc(f);int ug=gzungetc('Q',f);int c2=gzgetc_(f);
    printf("gzread first=%d line=%s getc=%d ungetc=%d getc2=%d tell=%ld\n",r,g?line:"(null)",c1,ug,c2,(long)gztell(f));
    long sk=(long)gzseek(f,200000,SEEK_SET);r=gzread(f,buf,5000);printf("gzseek forward=%ld read=%d sha=%s tell=%ld\n",sk,r,digest(buf,r>0?(size_t)r:0),(long)gztell(f));
    sk=(long)gzseek(f,-3000,SEEK_CUR);r=gzread(f,buf,100);printf("gzseek back=%ld read=%d sha=%s\n",sk,r,digest(buf,r>0?(size_t)r:0));
    sk=(long)gzseek64(f,12345,SEEK_SET);printf("gzseek64=%ld tell64=%ld\n",sk,(long)gztell64(f));
    printf("gzrewind=%d tell=%ld offset64=%ld\n",gzrewind(f),(long)gztell(f),(long)gzoffset64(f));
    sha_init(&s);size_t total=0;
    for(;;){z_size_t got=gzfread(buf,1,sizeof buf,f);if(!got)break;sha_add(&s,buf,got);total+=got;}
    printf("gzfread total=%zu sha=%s eof=%d getc=%d\n",total,sha_hex(&s),gzeof(f),gzgetc(f));
    gzclearerr(f);em=gzerror(f,&errnum);printf("gzclearerr eof=%d error=%d:%s close_r=%d\n",gzeof(f),errnum,em,gzclose_r(f));
    // gzdopen on an open descriptor, and a plain (not gzip) file read transparently.
    int fd=open(path,O_RDONLY);f=gzdopen(fd,"rb");r=gzread(f,buf,sizeof buf);printf("gzdopen read=%d sha=%s close=%d\n",r,digest(buf,r>0?(size_t)r:0),gzclose(f));
    f=gzopen(path2,"wT");printf("gzwrite transparent=%d close=%d\n",gzwrite(f,"not compressed\n",15),gzclose(f));
    f=gzopen(path2,"rb");r=gzread(f,buf,sizeof buf);printf("gzread plain direct=%d read=%d sha=%s close=%d\n",gzdirect(f),r,digest(buf,r>0?(size_t)r:0),gzclose(f));
    // Damaged gzip file: the error text.
    file[flen/2]^=0xff;raw=fopen(path,"wb");fwrite(file,1,flen,raw);fclose(raw);
    f=gzopen(path,"rb");total=0;for(;;){r=gzread(f,buf,sizeof buf);if(r<=0)break;total+=(size_t)r;}
    em=gzerror(f,&errnum);printf("gzread damaged last=%d total=%zu error=%d:%s close=%d\n",r,total,errnum,em,gzclose(f));
    // Missing file and bad modes.
    errno=0;f=gzopen(path3,"rb");printf("gzopen missing=%s errno=%d mode=%s\n",f?"opened":"null",errno,gzopen(path,"")?"opened":"null");
    printf("gzvprintf on closed path covered by gzprintf; gzclose(NULL)=%d\n",gzclose(NULL));
}

int main(int argc,char** argv) {
    if(argc!=2)return 2;
    Dl_info info;if(!dladdr((void*)&deflate,&info) || !info.dli_fname)return 3;
    printf("LIBZ %s\n",info.dli_fname);
    Input inputs[]={make("zeros",300000,0),make("text",200000,1),make("random",100000,2),make("mixed",(1<<20)+123,3),make("small-text",1000,1),make("tiny",3,1),make("empty",0,0)};
    const int count=(int)(sizeof inputs/sizeof inputs[0]);
    for(int k=0;k<count;k++)printf("input %s size=%zu sha=%s\n",inputs[k].name,inputs[k].size,digest(inputs[k].data,inputs[k].size));
    utility_cases(inputs,count);
    deflate_grid(inputs,count);
    for(int level=1;level<=9;level+=4){streaming_deflate(&inputs[1],level);streaming_deflate(&inputs[3],level);}
    dictionary_cases(&inputs[1]);
    gzip_header_cases(&inputs[1]);
    corrupt_cases(&inputs[1]);
    inflate_back_cases(&inputs[3]);
    gz_cases(argv[1],&inputs[1],&inputs[3]);
    printf("END\n");
    return 0;
}
