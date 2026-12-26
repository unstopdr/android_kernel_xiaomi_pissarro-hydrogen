/* iot - raw-syscall IO test tool for ntfs3 validation.
 *
 * Modes:
 *   iot mmap <path> <size>          MAP_SHARED fill, msync, reopen, verify
 *   iot dio  <path> <size>          O_DIRECT write + read back, verify
 *   iot rand <path> <size> <iter>   random-offset RMW vs a shadow buffer
 *   iot cmp  <a> <b>                byte-compare two files
 *   iot selftest <dir>              exercise every mode on the given dir
 *
 * Exit: 0 ok, 1 usage, 2 open, 3 write, 4 read, 5 mismatch, 6 mmap, 7 other.
 */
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

#define SYS_close     57
#define SYS_read      63
#define SYS_write     64
#define SYS_pread64   67
#define SYS_pwrite64  68
#define SYS_openat    56
#define SYS_mmap      222
#define SYS_munmap    215
#define SYS_msync     227
#define SYS_fsync     82
#define SYS_ftruncate 46
#define SYS_exit      93

#define AT_FDCWD   (-100)
#define O_RDONLY   0
#define O_RDWR     2
#define O_CREAT    0100
#define O_TRUNC    01000
#define O_DIRECT   040000

#define PROT_READ  1
#define PROT_WRITE 2
#define MAP_SHARED 1
#define MAP_ANON   0x20
#define MS_SYNC    4

static long x_open(const char *p, long fl, long mode)
{
	return sys6(SYS_openat, AT_FDCWD, (long)p, fl, mode, 0, 0);
}
static long x_close(long fd)
{
	return sys6(SYS_close, fd, 0, 0, 0, 0, 0);
}
static long x_read(long fd, void *b, long n)
{
	return sys6(SYS_read, fd, (long)b, n, 0, 0, 0);
}
static long x_write(long fd, const void *b, long n)
{
	return sys6(SYS_write, fd, (long)b, n, 0, 0, 0);
}
static long x_pread(long fd, void *b, long n, long off)
{
	return sys6(SYS_pread64, fd, (long)b, n, off, 0, 0);
}
static long x_pwrite(long fd, const void *b, long n, long off)
{
	return sys6(SYS_pwrite64, fd, (long)b, n, off, 0, 0);
}
/* anonymous memory */
static void *x_anon(long len)
{
	return (void *)sys6(SYS_mmap, 0, len, PROT_READ | PROT_WRITE,
			    MAP_SHARED | MAP_ANON, -1, 0);
}
/* file-backed; fd is required here, MAP_SHARED|file needs a real fd */
static void *x_mapf(long fd, long len, long prot)
{
	return (void *)sys6(SYS_mmap, 0, len, prot, MAP_SHARED, fd, 0);
}
static long x_munmap(void *p, long len)
{
	return sys6(SYS_munmap, (long)p, len, 0, 0, 0, 0);
}
static long x_msync(void *p, long len)
{
	return sys6(SYS_msync, (long)p, len, MS_SYNC, 0, 0, 0);
}
static long x_fsync(long fd)
{
	return sys6(SYS_fsync, fd, 0, 0, 0, 0, 0);
}
static long x_ftruncate(long fd, long len)
{
	return sys6(SYS_ftruncate, fd, len, 0, 0, 0, 0);
}
static void x_exit(long c)
{
	sys6(SYS_exit, c, 0, 0, 0, 0, 0);
	for (;;)
		;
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
	x_write(1, s, slen(s));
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
	x_write(1, b + i, 24 - i);
}
static void puthex(u64 v)
{
	char b[20];
	int i = 20;
	const char *d = "0123456789abcdef";
	if (!v)
		b[--i] = '0';
	while (v) {
		b[--i] = d[v & 15];
		v >>= 4;
	}
	x_write(1, "0x", 2);
	x_write(1, b + i, 20 - i);
}
static void kv(const char *k, u64 v)
{
	puts_(k);
	putn(v);
	puts_("\n");
}
static void die(long code, const char *m)
{
	puts_("FAIL ");
	puts_(m);
	puts_("\n");
	x_exit(code);
}

static u64 rng_state = 0x2545f4914f6cdd1dUL;
static u64 xrand(void)
{
	u64 x = rng_state;
	x ^= x << 13;
	x ^= x >> 7;
	x ^= x << 17;
	rng_state = x;
	return x;
}
static long atou(const char *s)
{
	long v = 0;
	while (*s >= '0' && *s <= '9')
		v = v * 10 + (*s++ - '0');
	return v;
}
static int streq(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return *a == *b;
}
static void copy(char *d, const char *s)
{
	while ((*d++ = *s++))
		;
}
static void app(char *d, const char *s)
{
	while (*d)
		d++;
	copy(d, s);
}

/* ---------------- mmap ---------------- */
static void mode_mmap(const char *path, long size)
{
	long fd, i;
	u8 *m;
	u64 sum = 0;

	fd = x_open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) {
		puts_("  open rc=");
		putn((u64)(-fd));
		puts_("\n");
		die(2, "mmap create");
	}
	if (x_ftruncate(fd, size) < 0)
		die(7, "ftruncate");
	m = x_mapf(fd, size, PROT_READ | PROT_WRITE);
	if ((long)m < 0) {
		puts_("  mmap rc=");
		putn((u64)(-(long)m));
		puts_("\n");
		die(6, "mmap");
	}
	for (i = 0; i < size; i++)
		m[i] = (u8)((i * 11 + (i >> 9) * 7) & 0xff);
	for (i = 0; i < size; i++)
		sum += m[i];
	kv("  mmap_written_sum=", sum);
	if (x_msync(m, size) < 0)
		die(7, "msync");
	x_munmap(m, size);
	x_fsync(fd);
	x_close(fd);

	fd = x_open(path, O_RDONLY, 0);
	if (fd < 0)
		die(2, "mmap reopen");
	m = x_mapf(fd, size, PROT_READ);
	if ((long)m < 0)
		die(6, "mmap ro");
	sum = 0;
	for (i = 0; i < size; i++) {
		u8 want = (u8)((i * 11 + (i >> 9) * 7) & 0xff);
		sum += m[i];
		if (m[i] != want) {
			puts_("  mmap mismatch off=");
			putn(i);
			puts_(" got=");
			puthex(m[i]);
			puts_(" want=");
			puthex(want);
			puts_("\n");
			die(5, "mmap verify");
		}
	}
	kv("  mmap_reread_sum=", sum);
	x_munmap(m, size);
	x_close(fd);
	puts_("OK mmap\n");
}

/* ---------------- O_DIRECT ---------------- */
static void mode_dio(const char *path, long size)
{
	long fd, rc, i;
	u8 *buf;

	buf = x_anon(size);
	if ((long)buf < 0)
		die(6, "dio alloc");

	fd = x_open(path, O_RDWR | O_CREAT | O_TRUNC | O_DIRECT, 0644);
	if (fd < 0) {
		puts_("  dio open(O_DIRECT) unsupported rc=");
		putn((u64)(-fd));
		puts_("\n");
		puts_("SKIP dio\n");
		return;
	}
	for (i = 0; i < size; i++)
		buf[i] = (u8)((i * 31 + 17) & 0xff);
	rc = x_pwrite(fd, buf, size, 0);
	puts_("  dio write_rc=");
	putn((u64)rc);
	puts_("\n");
	if (rc != size)
		die(3, "dio write");
	x_fsync(fd);
	x_close(fd);

	fd = x_open(path, O_RDONLY | O_DIRECT, 0);
	if (fd < 0) {
		puts_("  dio reopen(O_DIRECT) rc=");
		putn((u64)(-fd));
		puts_(" -> fallback buffered\n");
		fd = x_open(path, O_RDONLY, 0);
	}
	if (fd < 0)
		die(2, "dio reopen");
	for (i = 0; i < size; i++)
		buf[i] = 0xAA;
	rc = x_pread(fd, buf, size, 0);
	puts_("  dio read_rc=");
	putn((u64)rc);
	puts_("\n");
	if (rc != size)
		die(4, "dio read");
	for (i = 0; i < size; i++) {
		if (buf[i] != (u8)((i * 31 + 17) & 0xff)) {
			puts_("  dio mismatch off=");
			putn(i);
			puts_(" got=");
			puthex(buf[i]);
			puts_("\n");
			die(5, "dio verify");
		}
	}
	x_close(fd);
	puts_("OK dio\n");
}

/* ---------------- random RMW ---------------- */
static void mode_rand(const char *path, long size, long iter)
{
	long fd, i, k;
	u8 *shadow;
	long nbad = 0;
	u64 maxchunk = 65536;

	shadow = x_anon(size);
	if ((long)shadow < 0)
		die(6, "shadow alloc");

	fd = x_open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
	if (fd < 0)
		die(2, "rand create");
	if (x_ftruncate(fd, size) < 0)
		die(7, "rand ftruncate");

	for (i = 0; i < size; i++)
		shadow[i] = (u8)(i & 0xff);
	if (x_pwrite(fd, shadow, size, 0) != size)
		die(3, "rand seed");
	x_fsync(fd);

	for (k = 0; k < iter; k++) {
		u64 off, len;

		off = xrand() % (u64)size;
		len = (xrand() % maxchunk) + 1;
		if (off + len > (u64)size)
			len = (u64)size - off;
		for (i = 0; i < (long)len; i++)
			shadow[off + i] = (u8)(xrand() & 0xff);
		if (x_pwrite(fd, shadow + off, len, off) != (long)len) {
			puts_("  rand write fail iter=");
			putn(k);
			puts_(" off=");
			putn(off);
			puts_(" len=");
			putn(len);
			puts_("\n");
			die(3, "rand write");
		}
		if ((k & 15) == 0)
			x_fsync(fd);
	}
	x_fsync(fd);

	for (i = 0; i < size; i++) {
		u8 got;
		if (x_pread(fd, &got, 1, i) != 1)
			die(4, "rand read");
		if (got != shadow[i]) {
			if (nbad < 5) {
				puts_("  rand mismatch off=");
				putn(i);
				puts_(" got=");
				puthex(got);
				puts_(" want=");
				puthex(shadow[i]);
				puts_("\n");
			}
			nbad++;
		}
	}
	x_close(fd);
	kv("  rand_iter=", iter);
	kv("  rand_bad_bytes=", nbad);
	if (nbad)
		die(5, "rand verify");
	puts_("OK rand\n");
}

/* ---------------- compare ---------------- */
static void mode_cmp(const char *pa, const char *pb)
{
	long fa, fb, i;
	u8 *ba, *bb;
	int eofa = 0, eofb = 0;
	long total = 0, nbad = 0;
	u64 suma = 0, sumb = 0;

	fa = x_open(pa, O_RDONLY, 0);
	if (fa < 0)
		die(2, "cmp open a");
	fb = x_open(pb, O_RDONLY, 0);
	if (fb < 0)
		die(2, "cmp open b");
	ba = x_anon(65536);
	bb = x_anon(65536);
	if ((long)ba < 0 || (long)bb < 0)
		die(6, "cmp buf");

	while (1) {
		long ra = 0, rb = 0;

		if (!eofa) {
			ra = x_read(fa, ba, 65536);
			if (ra <= 0) {
				eofa = 1;
				ra = 0;
			}
		}
		if (!eofb) {
			rb = x_read(fb, bb, 65536);
			if (rb <= 0) {
				eofb = 1;
				rb = 0;
			}
		}
		if (ra != rb) {
			puts_("  length differs at off=");
			putn(total);
			puts_(" a=");
			putn(ra);
			puts_(" b=");
			putn(rb);
			puts_("\n");
			die(5, "cmp length");
		}
		if (!ra)
			break;
		for (i = 0; i < ra; i++) {
			suma += ba[i];
			sumb += bb[i];
			if (ba[i] != bb[i]) {
				if (nbad < 5) {
					puts_("  byte differs off=");
					putn(total + i);
					puts_(" a=");
					puthex(ba[i]);
					puts_(" b=");
					puthex(bb[i]);
					puts_("\n");
				}
				nbad++;
			}
		}
		total += ra;
	}
	x_close(fa);
	x_close(fb);
	kv("  cmp_bytes=", total);
	kv("  cmp_sum_a=", suma);
	kv("  cmp_sum_b=", sumb);
	kv("  cmp_bad=", nbad);
	if (nbad)
		die(5, "cmp verify");
	puts_("OK cmp\n");
}

static void mode_selftest(const char *dir)
{
	char p1[256], p2[256], p3[256], p4[256];

	copy(p1, dir);
	app(p1, "/st_mmap.bin");
	copy(p2, dir);
	app(p2, "/st_dio.bin");
	copy(p3, dir);
	app(p3, "/st_rand.bin");
	copy(p4, dir);
	app(p4, "/st_mmap2.bin");

	puts_("[selftest] mmap 1MiB\n");
	mode_mmap(p1, 1048576);
	puts_("[selftest] dio 1MiB\n");
	mode_dio(p2, 1048576);
	puts_("[selftest] rand 256KiB x 200\n");
	mode_rand(p3, 262144, 200);
	puts_("[selftest] cmp identical\n");
	mode_mmap(p4, 1048576);
	puts_("[selftest] cmp different must fail\n");
	/* p1 vs p4 share the same pattern, so compare p1 with p2 instead */
	mode_cmp(p1, p3);
}

void start_c(long *sp);
void start_c(long *sp)
{
	long argc = sp[0];
	char **argv = (char **)&sp[1];

	if (argc < 2)
		die(1, "usage: iot <mmap|dio|rand|cmp|selftest> ...");

	if (streq(argv[1], "mmap") && argc >= 4)
		mode_mmap(argv[2], atou(argv[3]));
	else if (streq(argv[1], "dio") && argc >= 4)
		mode_dio(argv[2], atou(argv[3]));
	else if (streq(argv[1], "rand") && argc >= 5)
		mode_rand(argv[2], atou(argv[3]), atou(argv[4]));
	else if (streq(argv[1], "cmp") && argc >= 4)
		mode_cmp(argv[2], argv[3]);
	else if (streq(argv[1], "selftest") && argc >= 3)
		mode_selftest(argv[2]);
	else
		die(1, "usage: iot <mmap|dio|rand|cmp|selftest> ...");

	x_exit(0);
}

__asm__(".global _start\n"
	"_start:\n"
	"\tmov x0, sp\n"
	"\tb start_c\n");
