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
static unsigned long parse(const char *s)
{
	unsigned long v = 0;
	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
		s += 2;
		while (*s) {
			int d; char c = *s++;
			if (c >= '0' && c <= '9') d = c - '0';
			else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
			else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
			else break;
			v = v * 16 + d;
		}
		return v;
	}
	while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
	return v;
}

#define MAXSZ (8 * 1024 * 1024)
static char buf[MAXSZ];
static void myfill(char *b, unsigned n, char c) { unsigned i; for (i = 0; i < n; i++) b[i] = c; }

void start_c(long *sp);

__asm__(".global _start\n_start:\n\tmov x0, sp\n\tb start_c\n");

void start_c(long *sp)
{
	long argc = sp[0];
	char **argv = (char **)&sp[1];
	char mode;

	if (argc < 3) { P("usage: wt3 <W|F> <path> [bytes]\n"); sc3(93, 2, 0, 0); }
	mode = argv[1][0];

	if (mode == 'W') {
		long want = (argc >= 4) ? (long)parse(argv[3]) : 65536;
		long fd, r, tot = 0;
		if (want > MAXSZ) want = MAXSZ;
		myfill(buf, (unsigned)want, 'A');
		fd = sc6(56, AT_FDCWD, (long)argv[2],
			 O_WRONLY | O_CREAT | O_TRUNC, 0644, 0, 0);
		if (fd < 0) { P("open_fail="); PD(fd); sc3(93, 1, 0, 0); }
		P("want="); PD(want);
		/* one single write */
		r = sc6(64, fd, (long)buf, want, 0, 0, 0);
		P("write_ret="); PD(r);
		tot = (r > 0) ? r : 0;
		P("total="); PD(tot);
		sc3(57, fd, 0, 0);
		/* fsync via new fd? use fsync syscall 82 */
		sc3(93, 0, 0, 0);
	}

	if (mode == 'F') {
		long fd, sz, total = 0, nread;
		fd = sc6(56, AT_FDCWD, (long)argv[2], O_RDONLY, 0, 0, 0);
		if (fd < 0) { P("open_fail="); PD(fd); sc3(93, 1, 0, 0); }
		sz = sc3(62, fd, 0, SEEK_END);
		P("size="); PD(sz);
		sc3(62, fd, 0, 0);
		if (sz > MAXSZ) sz = MAXSZ;
		myfill(buf, MAXSZ, 0);
		while (total < sz && (nread = sc3(63, fd, (long)(buf + total), sz - total)) > 0)
			total += nread;
		P("read="); PD(total);
		{
			long fr = 65536, nf = (total + fr - 1) / fr, i;
			long goodA = 0, badFrames = 0;
			P("frames="); PD(nf);
			for (i = 0; i < nf; i++) {
				long off = i * fr, len = total - off, k;
				long na = 0, nz = 0, no = 0;
				if (len > fr) len = fr;
				for (k = 0; k < len; k++) {
					unsigned char c = (unsigned char)buf[off + k];
					if (c == 'A') na++;
					else if (c == 0) nz++;
					else no++;
				}
				if (na == len) { goodA++; }
				else {
					badFrames++;
					P("  frame"); PD(i);
					P("   len="); PD(len);
					P("   A="); PD(na);
					P("   zero="); PD(nz);
					P("   other="); PD(no);
				}
			}
			P("allA_frames="); PD(goodA);
			P("bad_frames="); PD(badFrames);
		}
		sc3(57, fd, 0, 0);
		sc3(93, 0, 0, 0);
	}
	P("bad mode\n");
	sc3(93, 2, 0, 0);
}
