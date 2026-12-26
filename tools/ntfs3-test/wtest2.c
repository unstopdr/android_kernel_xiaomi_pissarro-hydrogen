#define O_RDONLY 0
#define O_WRONLY 1
#define O_CREAT 0100
#define O_TRUNC 01000
#define SEEK_END 2
#define AT_FDCWD -100

static long sc6(long n, long a, long b, long c, long d, long e, long f)
{
	register long x0 __asm__("x0") = a;
	register long x1 __asm__("x1") = b;
	register long x2 __asm__("x2") = c;
	register long x3 __asm__("x3") = d;
	register long x4 __asm__("x4") = e;
	register long x5 __asm__("x5") = f;
	register long x8 __asm__("x8") = n;
	__asm__ volatile("svc #0" : "+r"(x0)
			 : "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5), "r"(x8)
			 : "memory");
	return x0;
}
static long sc3(long n, long a, long b, long c) { return sc6(n, a, b, c, 0, 0, 0); }

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void P(const char *s) { sc3(64, 1, (long)s, slen(s)); }
static void PD(long v)
{
	char b[28]; int n = 0; char t[28]; int m = 0;
	if (v < 0) { P("-"); v = -v; }
	if (!v) t[m++] = '0';
	while (v) { t[m++] = '0' + (v % 10); v /= 10; }
	while (m) b[n++] = t[--m];
	b[n++] = '\n';
	sc3(64, 1, (long)b, n);
}
static void PH(unsigned long v)
{
	char b[20]; int i;
	b[0] = '0'; b[1] = 'x';
	for (i = 0; i < 8; i++) {
		int d = (v >> ((7 - i) * 4)) & 0xf;
		b[2 + i] = d < 10 ? '0' + d : 'a' + d - 10;
	}
	b[10] = '\n';
	sc3(64, 1, (long)b, 11);
}

#define SZ (4 * 1024 * 1024)
static char buf[SZ];
static void myfill(char *b, unsigned n, char c) { unsigned i; for (i = 0; i < n; i++) b[i] = c; }

void start_c(long *sp);
__asm__(".global _start\n_start:\n\tmov x0, sp\n\tb start_c\n");
void start_c(long *sp)
{
	long argc; char **argv;
	argc = sp[0]; argv = (char **)&sp[1];
	if (argc < 3) { P("usage: wtest2 <1|2|r> <path>\n"); sc3(93, 2, 0, 0); }

	char mode = argv[1][0];

	if (mode == 'r') {
		long fd = sc6(56, AT_FDCWD, (long)argv[2], O_RDONLY, 0, 0, 0);
		if (fd < 0) { P("open_read_fail "); PD(fd); sc3(93, 1, 0, 0); }
		long sz = sc3(62, fd, 0, SEEK_END);	/* lseek */
		P("size="); PD(sz);
		sc3(62, fd, 0, 0);
		long total = 0, nread;
		myfill(buf, SZ, 0);
		while (total < SZ && (nread = sc3(63, fd, (long)(buf + total), SZ - total)) > 0)
			total += nread;
		P("read_total="); PD(total);
		long a = 0, z = 0, other = 0, i;
		for (i = 0; i < total; i++) {
			if (buf[i] == 'A') a++;
			else if (buf[i] == 0) z++;
			else other++;
		}
		P("count_A="); PD(a);
		P("count_zero="); PD(z);
		P("count_other="); PD(other);
		P("first8=");
		{ char h[24]; int k; for (k = 0; k < 8; k++) {
			unsigned char c = (unsigned char)buf[k];
			h[k*2] = "0123456789abcdef"[c >> 4];
			h[k*2+1] = "0123456789abcdef"[c & 15]; }
		  h[16] = '\n'; sc3(64, 1, (long)h, 17); }
		P(a == total && total == SZ ? "RESULT=ALL_A_OK\n" : "RESULT=MISMATCH\n");
		sc3(57, fd, 0, 0);
		sc3(93, 0, 0, 0);
	}

	if (mode == '1' || mode == '2') {
		myfill(buf, SZ, 'A');
		long fd = sc6(56, AT_FDCWD, (long)argv[2],
			      O_WRONLY | O_CREAT | O_TRUNC, 0644, 0, 0);
		if (fd < 0) { P("open_fail "); PD(fd); sc3(93, 1, 0, 0); }
		if (mode == '1') {
			long r = sc6(64, fd, (long)buf, SZ, 0, 0, 0);
			P("write_single_ret="); PD(r);
		} else {
			long tot = 0; int i;
			for (i = 0; i < 64; i++) {
				long r = sc6(64, fd, (long)buf, 65536, 0, 0, 0);
				P("iter"); PD(i);
				P("  ret="); PD(r);
				if (r <= 0) break;
				tot += r;
			}
			P("loop_total="); PD(tot);
		}
		sc3(57, fd, 0, 0);
		sc3(93, 0, 0, 0);
	}
	P("bad mode\n");
	sc3(93, 2, 0, 0);
}
