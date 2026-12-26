#define O_WRONLY 1
#define O_CREAT 0100
#define O_TRUNC 01000
static long sc6(long n,long a,long b,long c,long d,long e,long f){
    register long x0 __asm__("x0")=a; register long x1 __asm__("x1")=b;
    register long x2 __asm__("x2")=c; register long x3 __asm__("x3")=d;
    register long x4 __asm__("x4")=e; register long x5 __asm__("x5")=f;
    register long x8 __asm__("x8")=n;
    __asm__ volatile("svc #0":"+r"(x0):"r"(x1),"r"(x2),"r"(x3),"r"(x4),"r"(x5),"r"(x8):"memory");
    return x0;
}
static long sc3(long n,long a,long b,long c){return sc6(n,a,b,c,0,0,0);}
static int slen(const char*s){int n=0;while(s[n])n++;return n;}
static void P(const char*s){sc3(64,1,(long)s,slen(s));}
static void PD(long v){char b[24];int n=0;char t[24];int m=0;
 if(v<0){P("-");v=-v;} if(!v)t[m++]='0';
 while(v){t[m++]='0'+(v%10);v/=10;} while(m)b[n++]=t[--m];
 b[n++]='\n'; sc3(64,1,(long)b,n);}
static char buf[4*1024*1024];
static void myfill(char*b,unsigned n,char c){for(unsigned i=0;i<n;i++)b[i]=c;}
void _start(void){
    long *sp; __asm__ volatile("mov %0, sp":"=r"(sp));
    long argc=sp[0]; char **argv=(char**)&sp[1];
    if(argc<2){P("need path\n"); sc3(93,2,0,0);}
    myfill(buf,sizeof(buf),'A');   /* compressible */
    int fd=(int)sc6(56,-100,(long)argv[2],O_WRONLY|O_CREAT|O_TRUNC,0644,0,0);
    P("open fd="); PD(fd);
    if(fd<0) sc3(93,1,0,0);
    if(argv[1][0]=='1'){
        P("=== single write(4MB) ===\n");
        long r=sc6(64,fd,(long)buf,sizeof(buf),0,0,0);
        P("write returned "); PD(r);
    } else {
        P("=== loop write(64K x64) ===\n");
        long total=0;
        for(int i=0;i<64;i++){
            long r=sc6(64,fd,(long)buf,65536,0,0,0);
            if(i<3||r!=65536){ P("  iter"); PD(i); P("  ret"); PD(r); }
            if(r<=0) break;
            total+=r;
        }
        P("total="); PD(total);
    }
    sc3(57,fd,0,0);
    sc3(93,0,0,0);
}
