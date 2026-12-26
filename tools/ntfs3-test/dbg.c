/* dbg - isolate syscall behaviour: mmap anon, open/read, direct. */
typedef unsigned long u64;
typedef long i64;
typedef unsigned char u8;

static inline long sys6(long n, long a, long b, long c, long d, long e, long f)
{
	register long x8 __asm__("x8") = n;
	register long x0 __asm__("x0") = a;
	register long x1 __asm__("x1") = b;
	register long x2 __asm__("x2") = c;
	register long x3 __asm__("x3") = d;
	register long x4 __asm__("x4") = e;
	register long x5 __asm__("x5") = f;
	__asm__ volatile("svc #0"
			 : "+r"(x0)
			 : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5)
			 : "memory");
	return x0;
}

static long slen(const char *s)
{
	long n = 0;
	while (s[n])
		n++;
	return n;
}
static void puts_(const char *s)
{
	sys6(64, 1, (long)s, slen(s), 0, 0, 0);
}
static void putn(u64 v)
{
	char b[24];
	int i = 24;
	if (!v)
		b[--i] = '0';
	while (v) {
		b[--i] = '0' + (u8)(v % 10);
		v /= 10;
	}
	sys6(64, 1, (long)(b + i), 24 - i, 0, 0, 0);
}
static void puthex(long v)
{
	char b[20];
	int i = 20;
	const char *d = "0123456789abcdef";
	u64 u = (u64)v;
	if (!u)
		b[--i] = '0';
	while (u) {
		b[--i] = d[u & 15];
		u >>= 4;
	}
	sys6(64, 1, (long)"0x", 2, 0, 0, 0);
	sys6(64, 1, (long)(b + i), 20 - i, 0, 0, 0);
}

void start_c(long *sp);
void start_c(long *sp)
{
	long rc;
	void *p;
	char *buf;

	puts_("== mmap anon, fd=-1 ==\n");
	p = (void *)sys6(222, 0, 65536, 3 /*RW*/, 0x22 /*PRIVATE|ANON*/, -1, 0);
	puts_("rc=");
	puthex((long)p);
	puts_("\n");

	puts_("== mmap anon, MAP_SHARED|MAP_ANON, fd=-1 ==\n");
	p = (void *)sys6(222, 0, 65536, 3, 0x21 /*SHARED|ANON*/, -1, 0);
	puts_("rc=");
	puthex((long)p);
	puts_("\n");

	puts_("== mmap anon, MAP_SHARED|MAP_ANON, fd=0 ==\n");
	p = (void *)sys6(222, 0, 65536, 3, 0x21, 0, 0);
	puts_("rc=");
	puthex((long)p);
	puts_("\n");

	puts_("== open /data/local/tmp/selftest/m.bin ==\n");
	rc = sys6(56, -100, (long)"/data/local/tmp/selftest/m.bin", 0 /*RDONLY*/,
		  0, 0, 0);
	puts_("fd=");
	putn((u64)rc);
	puts_("\n");

	puts_("== read 4096 from it ==\n");
	buf = (char *)sys6(222, 0, 8192, 3, 0x22, -1, 0);
	if ((long)buf < 0) {
		puts_("buf mmap fail\n");
	} else {
		long n = sys6(63, rc, (long)buf, 4096, 0, 0, 0);
		puts_("read_rc=");
		putn((u64)n);
		puts_(" b0=");
		puthex((u8)buf[0]);
		puts_(" b1=");
		puthex((u8)buf[1]);
		puts_("\n");
	}

	puts_("== open with O_DIRECT ==\n");
	rc = sys6(56, -100, (long)"/data/local/tmp/selftest/d.bin",
		  02 | 0100000 /*O_DIRECT*/, 0, 0, 0);
	puts_("direct_fd=");
	putn((u64)rc);
	if (rc < 0) {
		puts_(" errno=");
		putn((u64)(-rc));
	}
	puts_("\n");

	sys6(93, 0, 0, 0, 0, 0, 0);
	for (;;)
		;
}

__asm__(".global _start\n"
	"_start:\n"
	"\tmov x0, sp\n"
	"\tb start_c\n");
