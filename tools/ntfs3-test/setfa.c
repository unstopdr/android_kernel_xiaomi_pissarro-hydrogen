/* no libc headers: raw syscalls */
#define SYS_setxattr 5
#define SYS_getxattr 8
static long sc(long n, long a, long b, long c, long d, long e){
    register long x0 __asm__("x0")=a;
    register long x1 __asm__("x1")=b;
    register long x2 __asm__("x2")=c;
    register long x3 __asm__("x3")=d;
    register long x4 __asm__("x4")=e;
    register long x8 __asm__("x8")=n;
    __asm__ volatile("svc #0":"+r"(x0):"r"(x1),"r"(x2),"r"(x3),"r"(x4),"r"(x8):"memory");
    return x0;
}
static int slen(const char *s){int n=0;while(s[n])n++;return n;}
static void puts_(const char *s){ sc(64, 1, (long)s, slen(s), 0,0); }
static void puthex(unsigned long v){
    char b[19]; int i; b[0]='0'; b[1]='x';
    for(i=0;i<16;i++){ int d=(v>>((15-i)*4))&0xf; b[2+i]= d<10 ? '0'+d : 'a'+d-10; }
    b[18]='\n'; sc(64,1,(long)b,19,0,0);
}
static void putdec(long v){
    char b[24]; int n=0; if(v<0){b[n++]='-';v=-v;}
    char t[24]; int m=0; if(v==0)t[m++]='0';
    while(v){t[m++]='0'+(v%10); v/=10;}
    while(m) b[n++]=t[--m];
    b[n++]='\n'; sc(64,1,(long)b,n,0,0);
}
static unsigned long parse(const char *s){
    unsigned long v=0;
    if(s[0]=='0'&&(s[1]=='x'||s[1]=='X')){ s+=2; while(*s){ int d; char c=*s++;
        if(c>='0'&&c<='9')d=c-'0'; else if(c>='a'&&c<='f')d=c-'a'+10; else if(c>='A'&&c<='F')d=c-'A'+10; else break;
        v=v*16+d; } return v; }
    while(*s>='0'&&*s<='9') v=v*10+(*s++-'0');
    return v;
}
void _start(void){
    long *sp; __asm__ volatile("mov %0, sp":"=r"(sp));
    long argc = sp[0]; char **argv = (char**)&sp[1];
    const char *name = "system.ntfs_attrib";
    if(argc<3){ puts_("usage: setfa get <p> | set <p> <v>\n"); sc(93,2,0,0,0,0); }
    if(argv[1][0]=='g'){
        unsigned char buf[64];
        long n = sc(SYS_getxattr, (long)argv[2], (long)name, (long)buf, 64, 0);
        if(n<0){ puts_("getxattr failed rc="); putdec(n); sc(93,1,0,0,0,0); }
        puts_("attr len="); putdec(n);
        for(long i=0;i<n;i++){ }
        if(n>=4){ unsigned v=buf[0]|(buf[1]<<8)|(buf[2]<<16)|((unsigned)buf[3]<<24);
            puts_("value="); puthex(v); }
        sc(93,0,0,0,0,0);
    } else {
        unsigned v = (unsigned)parse(argv[3]);
        unsigned char b[4]={v&0xff,(v>>8)&0xff,(v>>16)&0xff,(v>>24)&0xff};
        long r = sc(SYS_setxattr, (long)argv[2], (long)name, (long)b, 4, 0);
        if(r<0){ puts_("setxattr failed rc="); putdec(r); sc(93,1,0,0,0,0); }
        puts_("OK set 0x"); puthex(v);
        sc(93,0,0,0,0,0);
    }
}
