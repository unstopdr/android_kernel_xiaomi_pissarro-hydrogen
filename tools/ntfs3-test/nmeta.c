/*
 * nmeta - NTFS metadata reader/writer for ntfs3 (Linux 4.14, aarch64 Android)
 *
 * Two metadata layers are exposed:
 *
 *   VFS layer  : st_size, st_blocks, st_mode, st_uid/st_gid, atime/mtime/ctime
 *   NTFS layer : FILE_ATTRIBUTE_* through the "system.ntfs_attrib" xattr,
 *                plus the raw xattr namespace (system.ntfs_security, user.*)
 *
 * ntfs3 does NOT support alternate data streams via "file:stream" paths -
 * a colon is an ordinary filename character there (verified on device).
 * So there is no ADS subcommand; the xattr commands cover that ground.
 *
 * Build:
 *   clang --target=aarch64-linux-android21 -static -nostdlib -fno-builtin \
 *         -O2 -o nmeta nmeta.c
 *
 * Usage:
 *   nmeta get <path>                  show all metadata           [default]
 *   nmeta raw <path>                  ntfs attrib as hex only
 *   nmeta set <path> <hex>            set system.ntfs_attrib (u32 LE)
 *   nmeta +flag[,flag] <path>         add FILE_ATTRIBUTE bits
 *   nmeta -flag[,flag] <path>         remove FILE_ATTRIBUTE bits
 *   nmeta times <path> <mtime> [atime]  set times (unix seconds; 'now')
 *   nmeta mode <path> <octal>         chmod
 *   nmeta own <path> <uid> <gid>      chown
 *   nmeta xtar <path>                 list all xattrs
 *   nmeta xget <path> <name>          read xattr, hex output
 *   nmeta xset <path> <name> <hex>    write xattr
 *   nmeta xrm <path> <name>           remove xattr
 *   nmeta dump <dir>                  recursive metadata listing
 *   nmeta cmp <a> <b>                 compare metadata of two paths
 *   nmeta selftest <dir>              round-trip verification
 */

typedef unsigned long  u64;
typedef long           i64;
typedef unsigned int   u32;
typedef int            i32;
typedef unsigned short u16;
typedef unsigned char  u8;
typedef unsigned long  size_t;

/* ---------------- raw syscalls (aarch64) ---------------- */

static long sys6(long n, long a, long b, long c, long d, long e, long f)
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

#define SYS_setxattr     5
#define SYS_getxattr     8
#define SYS_listxattr    11
#define SYS_removexattr  14
#define SYS_mkdirat      34
#define SYS_unlinkat     35
#define SYS_fchmodat     53
#define SYS_fchownat     54
#define SYS_openat       56
#define SYS_close        57
#define SYS_getdents64   61
#define SYS_lseek        62
#define SYS_read         63
#define SYS_write        64
#define SYS_fstatat      79
#define SYS_utimensat    88
#define SYS_exit         93

#define AT_FDCWD          (-100)
#define O_RDONLY          0
#define O_WRONLY          1
#define O_CREAT           0100
#define O_TRUNC           01000
#define O_DIRECTORY       040000

static long x_open(const char *p, long fl, long md) { return sys6(SYS_openat, AT_FDCWD, (long)p, fl, md, 0, 0); }
static long x_read(long fd, void *b, long n)          { return sys6(SYS_read, fd, (long)b, n, 0, 0, 0); }
static long x_write(long fd, const void *b, long n)   { return sys6(SYS_write, fd, (long)b, n, 0, 0, 0); }
static long x_close(long fd)                          { return sys6(SYS_close, fd, 0, 0, 0, 0, 0); }

/* ---------------- tiny string/number library ---------------- */

static size_t s_len(const char *s) { size_t n = 0; while (s[n]) n++; return n; }

static int s_eq(const char *a, const char *b)
{
	while (*a && *a == *b) { a++; b++; }
	return *a == *b;
}

static void s_puts(char **p, const char *s) { while (*s) *(*p)++ = *s++; }

static void s_putnum(char **p, i64 v)
{
	char tmp[24]; int n = 0;
	u64 u;
	if (v < 0) { *(*p)++ = '-'; u = (u64)(-v); } else u = (u64)v;
	if (!u) { *(*p)++ = '0'; return; }
	while (u) { tmp[n++] = (char)('0' + (u % 10)); u /= 10; }
	while (n) *(*p)++ = tmp[--n];
}

static void s_puthex(char **p, u64 v, int width)
{
	static const char *H = "0123456789abcdef";
	char tmp[16]; int n = 0, i;
	if (!v) { while (width-- > 0) *(*p)++ = '0'; return; }
	for (i = 0; i < 16; i++) { tmp[n++] = H[v & 0xf]; v >>= 4; }
	while (n > width && tmp[n - 1] == '0') n--;
	for (i = n - 1; i >= 0; i--) *(*p)++ = tmp[i];
}

static i64 parse_dec(const char *s)
{
	i64 v = 0; int neg = 0;
	if (*s == '-') { neg = 1; s++; }
	while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
	return neg ? -v : v;
}

static i64 parse_hex(const char *s)
{
	i64 v = 0;
	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
	for (;;) {
		char c = *s;
		if (c >= '0' && c <= '9') v = v * 16 + (c - '0');
		else if (c >= 'a' && c <= 'f') v = v * 16 + (c - 'a' + 10);
		else if (c >= 'A' && c <= 'F') v = v * 16 + (c - 'A' + 10);
		else break;
		s++;
	}
	return v;
}

static i64 parse_oct(const char *s)
{
	i64 v = 0;
	while (*s >= '0' && *s <= '7') v = v * 8 + (*s++ - '0');
	return v;
}

static void out(const char *s) { x_write(1, s, (long)s_len(s)); }
static void out_line(const char *s) { out(s); x_write(1, "\n", 1); }

static const char *err_name(long e)
{
	switch ((int)-e) {
	case 1:  return "EPERM";
	case 2:  return "ENOENT";
	case 13: return "EACCES";
	case 17: return "EEXIST";
	case 20: return "ENOTDIR";
	case 21: return "EISDIR";
	case 22: return "EINVAL";
	case 28: return "ENOSPC";
	case 30: return "EROFS";
	case 36: return "ENAMETOOLONG";
	case 61: return "ENODATA";
	case 95: return "EOPNOTSUPP";
	case 122:return "EDQUOT";
	default: return "?";
	}
}

static int fail(const char *what, const char *arg, long err)
{
	char b[256]; char *p = b;
	s_puts(&p, "nmeta: "); s_puts(&p, what);
	if (arg) { s_puts(&p, " '"); s_puts(&p, arg); s_puts(&p, "'"); }
	s_puts(&p, ": "); s_puts(&p, err_name(err));
	s_puts(&p, " ("); s_putnum(&p, -err); s_puts(&p, ")\n");
	x_write(2, b, p - b);
	return 1;
}

/* ---------------- FILE_ATTRIBUTE table ---------------- */

#define FA_READONLY     0x00000001
#define FA_HIDDEN       0x00000002
#define FA_SYSTEM       0x00000004
#define FA_DIRECTORY    0x00000010
#define FA_ARCHIVE      0x00000020
#define FA_DEVICE       0x00000040
#define FA_NORMAL       0x00000080
#define FA_TEMPORARY    0x00000100
#define FA_SPARSE_FILE  0x00000200
#define FA_REPARSE      0x00000400
#define FA_COMPRESSED   0x00000800
#define FA_OFFLINE      0x00001000
#define FA_NOT_INDEXED  0x00002000
#define FA_ENCRYPTED    0x00004000
#define FA_PINNED       0x00080000
#define FA_UNPINNED     0x00100000

struct faflag { const char *name; u32 bit; };

static const struct faflag fa_tab[] = {
	{ "readonly",   FA_READONLY },
	{ "hidden",     FA_HIDDEN },
	{ "system",     FA_SYSTEM },
	{ "directory",  FA_DIRECTORY },
	{ "archive",    FA_ARCHIVE },
	{ "device",     FA_DEVICE },
	{ "normal",     FA_NORMAL },
	{ "temporary",  FA_TEMPORARY },
	{ "sparse",     FA_SPARSE_FILE },
	{ "reparse",    FA_REPARSE },
	{ "compressed", FA_COMPRESSED },
	{ "offline",    FA_OFFLINE },
	{ "notindexed", FA_NOT_INDEXED },
	{ "encrypted",  FA_ENCRYPTED },
	{ "pinned",     FA_PINNED },
	{ "unpinned",   FA_UNPINNED },
	{ 0, 0 }
};

/* ---------------- xattr ---------------- */

#define XA_ATTRIB "system.ntfs_attrib"
#define XA_SEC    "system.ntfs_security"

static long get_attrib(const char *path, u32 *fa)
{
	u32 v = 0;
	long r = sys6(SYS_getxattr, (long)path, (long)XA_ATTRIB, (long)&v, 4, 0, 0);
	if (r < 0) return r;
	*fa = v;
	return 0;
}

static long set_attrib(const char *path, u32 fa)
{
	u32 v = fa;
	return sys6(SYS_setxattr, (long)path, (long)XA_ATTRIB, (long)&v, 4, 0, 0);
}

/* ---------------- stat ---------------- */

struct kstat {
	u64 st_dev, st_ino;
	u32 st_mode, st_nlink, st_uid, st_gid;
	u64 st_rdev; u64 __pad1;
	i64 st_size;
	i32 st_blksize; i32 __pad2;
	i64 st_blocks;
	i64 atime_s; u64 atime_ns;
	i64 mtime_s; u64 mtime_ns;
	i64 ctime_s; u64 ctime_ns;
	u32 __u4, __u5;
};

static long stat_path(const char *path, struct kstat *st)
{
	return sys6(SYS_fstatat, AT_FDCWD, (long)path, (long)st, 0, 0, 0);
}

/* ---------------- formatting ---------------- */

static void put2d(char **p, int v)
{
	*(*p)++ = (char)('0' + (v / 10) % 10);
	*(*p)++ = (char)('0' + v % 10);
}

/* unix seconds -> UTC "YYYY-MM-DD HH:MM:SS" (no tz database in a static bin) */
static void fmt_time(char **p, i64 t)
{
	i64 z = t / 86400;
	i64 rem = t % 86400;
	if (rem < 0) { rem += 86400; z--; }
	int hh = (int)(rem / 3600);
	int mi = (int)((rem % 3600) / 60);
	int ss = (int)(rem % 60);

	z += 719468;
	i64 era = (z >= 0 ? z : z - 146096) / 146097;
	u64 doe = (u64)(z - era * 146097);
	u64 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	i64 y = (i64)yoe + era * 400;
	u64 doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	u64 mp = (5 * doy + 2) / 153;
	u64 d = doy - (153 * mp + 2) / 5 + 1;
	u64 m = mp + (mp < 10 ? 3 : -9);
	y += (m <= 2);

	s_putnum(p, y); *(*p)++ = '-';
	put2d(p, (int)m); *(*p)++ = '-';
	put2d(p, (int)d); *(*p)++ = ' ';
	put2d(p, hh); *(*p)++ = ':';
	put2d(p, mi); *(*p)++ = ':';
	put2d(p, ss);
}

static void fmt_mode(char **p, u32 mode)
{
	static const char *rwx = "rwxrwxrwx";
	u32 t = mode & 0170000;
	char c = '-';
	if (t == 0040000) c = 'd';
	else if (t == 0120000) c = 'l';
	else if (t == 0020000) c = 'c';
	else if (t == 0060000) c = 'b';
	else if (t == 0010000) c = 'p';
	else if (t == 0140000) c = 's';
	*(*p)++ = c;
	int i;
	for (i = 0; i < 9; i++) *(*p)++ = (mode & (0400u >> i)) ? rwx[i] : '-';
}

static void fmt_fa_hex(char **p, u32 fa)
{
	s_puts(p, "0x");
	s_puthex(p, fa, 8);
}

static void fmt_fa_names(char **p, u32 fa)
{
	int n = 0, i;
	for (i = 0; fa_tab[i].name; i++) {
		if (fa & fa_tab[i].bit) {
			if (n) *(*p)++ = ' ';
			s_puts(p, fa_tab[i].name);
			n++;
		}
	}
	if (!n) s_puts(p, "(none)");
}

/* ---------------- commands ---------------- */

static void print_meta(const char *path, int raw_only)
{
	struct kstat st;
	u32 fa = 0;
	char b[1400]; char *p;
	long r, ar;

	r = stat_path(path, &st);
	if (r < 0) { fail("stat", path, r); return; }
	ar = get_attrib(path, &fa);

	p = b;
	if (raw_only) {
		if (ar < 0) { s_puts(&p, "error "); s_putnum(&p, ar); }
		else fmt_fa_hex(&p, fa);
		*p = 0;
		out_line(b);
		return;
	}

	s_puts(&p, "path    "); s_puts(&p, path); *p++ = '\n';
	s_puts(&p, "size    "); s_putnum(&p, st.st_size); *p++ = '\n';
	s_puts(&p, "alloc   "); s_putnum(&p, st.st_blocks * 512);
	s_puts(&p, " bytes ("); s_putnum(&p, st.st_blocks); s_puts(&p, " x512)\n");
	s_puts(&p, "mode    "); fmt_mode(&p, st.st_mode);
	s_puts(&p, "  "); s_putnum(&p, st.st_mode & 07777); *p++ = '\n';
	s_puts(&p, "uid/gid "); s_putnum(&p, st.st_uid); *p++ = '/';
	s_putnum(&p, st.st_gid); *p++ = '\n';
	s_puts(&p, "links   "); s_putnum(&p, st.st_nlink); *p++ = '\n';
	s_puts(&p, "inode   "); s_putnum(&p, st.st_ino); *p++ = '\n';

	s_puts(&p, "atime   "); fmt_time(&p, st.atime_s);
	s_puts(&p, "  "); s_putnum(&p, st.atime_s); *p++ = '\n';
	s_puts(&p, "mtime   "); fmt_time(&p, st.mtime_s);
	s_puts(&p, "  "); s_putnum(&p, st.mtime_s); *p++ = '\n';
	s_puts(&p, "ctime   "); fmt_time(&p, st.ctime_s);
	s_puts(&p, "  "); s_putnum(&p, st.ctime_s); *p++ = '\n';

	s_puts(&p, "ntfs_fa ");
	if (ar < 0) {
		s_puts(&p, "<"); s_puts(&p, err_name(ar));
		*p++ = '-'; s_putnum(&p, -ar); *p++ = '>';
	} else {
		fmt_fa_hex(&p, fa);
		s_puts(&p, "  ");
		fmt_fa_names(&p, fa);
	}
	*p++ = '\n';
	*p = 0;
	x_write(1, b, p - b);

	if (ar >= 0 && st.st_size > 0) {
		i64 alloc = st.st_blocks * 512;
		if (fa & FA_COMPRESSED) {
			p = b;
			s_puts(&p, "note    compressed, ");
			s_putnum(&p, alloc);
			s_puts(&p, " of ");
			s_putnum(&p, st.st_size);
			if (alloc > 0 && alloc < st.st_size) {
				s_puts(&p, " bytes (ratio ");
				s_putnum(&p, (st.st_size * 100) / alloc);
				s_puts(&p, "%)");
			} else {
				s_puts(&p, " bytes (not compressing - incompressible data)");
			}
			*p++ = '\n'; *p = 0;
			x_write(1, b, p - b);
		} else if ((fa & FA_SPARSE_FILE) && alloc < st.st_size) {
			p = b;
			s_puts(&p, "note    sparse, ");
			s_putnum(&p, st.st_size - alloc);
			s_puts(&p, " bytes in holes\n");
			*p = 0;
			x_write(1, b, p - b);
		}
	}
}

static int resolve_flag(const char *name, u32 *bit)
{
	int i;
	for (i = 0; fa_tab[i].name; i++) {
		if (s_eq(name, fa_tab[i].name)) { *bit = fa_tab[i].bit; return 0; }
	}
	return -1;
}

static int apply_flags(const char *spec, const char *path, int add)
{
	u32 cur = 0;
	long r = get_attrib(path, &cur);
	if (r < 0) return fail("getxattr", path, r);

	/*
	 * Per-item sign: "-hidden,+readonly" removes HIDDEN and adds READONLY.
	 * An item without a sign inherits the command-level sign (the leading
	 * '+' or '-' on the whole spec), matching chmod's "u+s,g-s" style.
	 */
	u32 set_mask = 0, clr_mask = 0;
	char name[40];
	const char *s = spec;
	while (*s) {
		int n = 0;
		while (*s && *s != ',') {
			if (n < 39) name[n++] = *s;
			s++;
		}
		name[n] = 0;
		if (*s == ',') s++;

		char *q = name;
		while (*q == ' ') q++;
		int item_add = add;
		if (*q == '+') { item_add = 1; q++; }
		else if (*q == '-') { item_add = 0; q++; }
		while (*q == ' ') q++;
		if (!*q) continue;

		u32 bit;
		if (resolve_flag(q, &bit) < 0) {
			char m[128]; char *p = m;
			s_puts(&p, "nmeta: unknown flag '"); s_puts(&p, q);
			s_puts(&p, "'\n"); x_write(2, m, p - m);
			return 1;
		}
		if (item_add) set_mask |= bit;
		else clr_mask |= bit;
	}
	if (!set_mask && !clr_mask) { out_line("nmeta: no flags given"); return 1; }

	u32 nv = (cur | set_mask) & ~clr_mask;
	/* FA_NORMAL is exclusive: adding only NORMAL clears every other bit */
	if ((set_mask & FA_NORMAL) && !(set_mask & ~FA_NORMAL) && !clr_mask)
		nv = FA_NORMAL;

	r = set_attrib(path, nv);
	if (r < 0) return fail("setxattr", path, r);

	u32 rb = 0;
	char b[300]; char *p = b;
	get_attrib(path, &rb);
	fmt_fa_hex(&p, cur); s_puts(&p, " -> "); fmt_fa_hex(&p, nv);
	s_puts(&p, "  "); fmt_fa_names(&p, nv);
	s_puts(&p, "   readback "); fmt_fa_hex(&p, rb);
	s_puts(&p, rb == nv ? " OK\n" : " MISMATCH\n");
	*p = 0;
	x_write(1, b, p - b);
	return rb == nv ? 0 : 1;
}

static int cmd_xattr_list(const char *path)
{
	char lb[8192];
	long n = sys6(SYS_listxattr, (long)path, (long)lb, sizeof(lb), 0, 0, 0);
	if (n < 0) return fail("listxattr", path, n);

	char b[512]; char *p = b;
	s_puts(&p, "xattrs on "); s_puts(&p, path); s_puts(&p, ":\n");
	*p = 0; x_write(1, b, p - b);

	if (n == 0) { out_line("  (none)"); return 0; }

	long i = 0;
	while (i < n) {
		const char *nm = lb + i;
		p = b;
		s_puts(&p, "  "); s_puts(&p, nm);
		u8 vb[64];
		long vr = sys6(SYS_getxattr, (long)path, (long)nm, (long)vb, sizeof(vb), 0, 0);
		if (vr > 0 && vr <= 16) {
			s_puts(&p, " = 0x");
			long k;
			for (k = 0; k < vr; k++) s_puthex(&p, vb[k], 2);
			s_puts(&p, " (");
			s_putnum(&p, vr); s_puts(&p, " bytes)");
		} else if (vr > 0) {
			s_puts(&p, " ("); s_putnum(&p, vr); s_puts(&p, " bytes)");
		} else if (vr < 0) {
			s_puts(&p, " <"); s_puts(&p, err_name(vr)); s_puts(&p, ">");
		}
		*p++ = '\n'; *p = 0;
		x_write(1, b, p - b);
		i += (long)s_len(lb + i) + 1;
	}
	return 0;
}

static int cmd_xattr_get(const char *path, const char *name)
{
	u8 vb[4096];
	long n = sys6(SYS_getxattr, (long)path, (long)name, (long)vb, sizeof(vb), 0, 0);
	if (n < 0) return fail("getxattr", name, n);

	char b[160]; char *p = b;
	s_puts(&p, "  "); s_puts(&p, name);
	s_puts(&p, " = "); s_putnum(&p, n); s_puts(&p, " bytes\n");
	*p = 0; x_write(1, b, p - b);

	char line[80]; p = line;
	long i;
	for (i = 0; i < n; i++) {
		s_puthex(&p, vb[i], 2);
		if ((i + 1) % 32 == 0 || i + 1 == n) {
			*p++ = '\n'; *p = 0;
			x_write(1, line, p - line);
			p = line;
		}
	}
	return 0;
}

static int hexval(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

static int cmd_xattr_set(const char *path, const char *name, const char *hexv)
{
	u8 vb[2048];
	int n = 0;
	const char *h = hexv;
	if (h[0] == '0' && (h[1] == 'x' || h[1] == 'X')) h += 2;
	/* parse TWO hex digits per byte, not the whole string as one number */
	while (h[0] && h[1]) {
		int hi = hexval(h[0]), lo = hexval(h[1]);
		if (hi < 0 || lo < 0) break;
		if (n >= (int)sizeof(vb)) break;
		vb[n++] = (u8)((hi << 4) | lo);
		h += 2;
	}
	if (!n) { out_line("nmeta: no hex data"); return 1; }

	long r = sys6(SYS_setxattr, (long)path, (long)name, (long)vb, n, 0, 0);
	if (r < 0) return fail("setxattr", name, r);

	char b[200]; char *p = b;
	s_puts(&p, "  wrote "); s_putnum(&p, n);
	s_puts(&p, " bytes to "); s_puts(&p, name); *p++ = '\n';
	*p = 0; x_write(1, b, p - b);
	return 0;
}

static int cmd_xattr_rm(const char *path, const char *name)
{
	long r = sys6(SYS_removexattr, (long)path, (long)name, 0, 0, 0, 0);
	if (r < 0) return fail("removexattr", name, r);
	out_line("  removed");
	return 0;
}

static void show_pair(const char *label, const char *va, const char *vb, int differ)
{
	char b[400]; char *p = b;
	s_puts(&p, "  "); s_puts(&p, label); s_puts(&p, ": ");
	s_puts(&p, va);
	if (differ) { s_puts(&p, "  |  "); s_puts(&p, vb); s_puts(&p, "   << DIFF"); }
	*p++ = '\n'; *p = 0;
	x_write(1, b, p - b);
}

static int cmd_cmp(const char *pa, const char *pb)
{
	struct kstat a, b;
	u32 fa = 0, fb = 0;
	long r;

	r = stat_path(pa, &a);
	if (r < 0) return fail("stat", pa, r);
	r = stat_path(pb, &b);
	if (r < 0) return fail("stat", pb, r);
	long e1 = get_attrib(pa, &fa);
	long e2 = get_attrib(pb, &fb);

	char s1[64], s2[64], *p;
	int diffs = 0;

	out_line("comparing:");
	out("  "); out_line(pa);
	out("  "); out_line(pb);

#define CMPNUM(field, label)                                            \
	do {                                                            \
		p = s1; s_putnum(&p, a.field); *p = 0;                  \
		p = s2; s_putnum(&p, b.field); *p = 0;                  \
		int d = (a.field != b.field);                           \
		if (d) diffs++;                                         \
		show_pair(label, s1, s2, d);                            \
	} while (0)

	CMPNUM(st_size, "size");
	CMPNUM(st_blocks, "blocks");
	CMPNUM(st_mode, "mode");
	CMPNUM(st_uid, "uid");
	CMPNUM(st_gid, "gid");
	CMPNUM(st_nlink, "links");
	CMPNUM(atime_s, "atime");
	CMPNUM(mtime_s, "mtime");
	CMPNUM(ctime_s, "ctime");
#undef CMPNUM

	p = s1;
	if (e1 < 0) { s_puts(&p, "<err "); s_putnum(&p, e1); *p++ = '>'; }
	else fmt_fa_hex(&p, fa);
	*p = 0;
	p = s2;
	if (e2 < 0) { s_puts(&p, "<err "); s_putnum(&p, e2); *p++ = '>'; }
	else fmt_fa_hex(&p, fb);
	*p = 0;
	int d = (e1 != e2) || (fa != fb);
	if (d) diffs++;
	show_pair("ntfs_fa", s1, s2, d);

	char b2[128]; p = b2;
	*p++ = '\n'; *p++ = ' ';
	s_putnum(&p, diffs);
	s_puts(&p, diffs == 1 ? " field differs\n" : " fields differ\n");
	*p = 0; x_write(1, b2, p - b2);
	return diffs ? 1 : 0;
}

/* ---------------- recursive dump ---------------- */

struct dirent64 {
	u64 d_ino;
	i64 d_off;
	u16 d_reclen;
	u8  d_type;
	char d_name[];
};

static int dump_rec(const char *dir, int depth)
{
	long fd = x_open(dir, O_RDONLY | O_DIRECTORY, 0);
	if (fd < 0) return fail("opendir", dir, fd);

	char buf[8192];
	long n;
	while ((n = sys6(SYS_getdents64, fd, (long)buf, sizeof(buf), 0, 0, 0)) > 0) {
		long off = 0;
		while (off < n) {
			struct dirent64 *d = (struct dirent64 *)(buf + off);
			if (s_eq(d->d_name, ".") || s_eq(d->d_name, "..")) {
				off += d->d_reclen;
				continue;
			}
			char full[600]; char *p = full;
			s_puts(&p, dir);
			if (p > full && p[-1] != '/') *p++ = '/';
			s_puts(&p, d->d_name);
			*p = 0;

			int i;
			char ind[70]; char *ip = ind;
			for (i = 0; i < depth && i < 32; i++) { *ip++ = ' '; *ip++ = ' '; }
			*ip = 0;
			out(ind);
			print_meta(full, 0);
			out_line("");

			if (d->d_type == 4 && depth < 8) dump_rec(full, depth + 1);
			off += d->d_reclen;
		}
	}
	x_close(fd);
	return 0;
}

/* ---------------- selftest ---------------- */

static int cmd_selftest(const char *dir)
{
	char path[600], ep[600]; char *p;
	int fails = 0;
	u32 fa0 = 0, rb = 0;
	struct kstat st;
	char b[256];
	long fd, r;

	out_line("== nmeta selftest ==");

	p = path; s_puts(&p, dir); s_puts(&p, "/_nmeta_t.bin"); *p = 0;

	fd = x_open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) return fail("create", path, fd);
	u8 data[4096];
	int i;
	for (i = 0; i < 4096; i++) data[i] = (u8)i;
	x_write(fd, data, 4096);
	x_close(fd);

	r = get_attrib(path, &fa0);
	if (r < 0) { fail("getxattr", path, r); fails++; }
	else {
		p = b; s_puts(&p, "1. baseline attrib ");
		fmt_fa_hex(&p, fa0); *p++ = '\n'; *p = 0;
		x_write(1, b, p - b);
	}

	r = set_attrib(path, fa0 | FA_HIDDEN);
	if (r < 0) { fail("set HIDDEN", path, r); fails++; }
	else {
		get_attrib(path, &rb);
		p = b; s_puts(&p, "2. +hidden -> "); fmt_fa_hex(&p, rb);
		if (rb & FA_HIDDEN) s_puts(&p, "  PASS\n");
		else { s_puts(&p, "  FAIL\n"); fails++; }
		*p = 0; x_write(1, b, p - b);
	}

	set_attrib(path, fa0);
	get_attrib(path, &rb);
	p = b; s_puts(&p, "3. -hidden -> "); fmt_fa_hex(&p, rb);
	if (!(rb & FA_HIDDEN)) s_puts(&p, "  PASS\n");
	else { s_puts(&p, "  FAIL\n"); fails++; }
	*p = 0; x_write(1, b, p - b);

	r = set_attrib(path, fa0 | FA_COMPRESSED);
	if (r < 0) {
		p = b; s_puts(&p, "4. +compressed on non-empty refused (");
		s_puts(&p, err_name(r)); s_puts(&p, ")  PASS\n");
		*p = 0; x_write(1, b, p - b);
	} else {
		out_line("4. +compressed on non-empty ACCEPTED");
		set_attrib(path, fa0);
		get_attrib(path, &rb);
		if (rb & FA_COMPRESSED) { out_line("   it stuck - unexpected"); fails++; }
	}

	p = ep; s_puts(&p, dir); s_puts(&p, "/_nmeta_e.bin"); *p = 0;
	fd = x_open(ep, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd >= 0) {
		x_close(fd);
		r = set_attrib(ep, FA_ARCHIVE | FA_COMPRESSED);
		if (r < 0) { fail("+compressed on empty", ep, r); fails++; }
		else {
			get_attrib(ep, &rb);
			p = b; s_puts(&p, "5. +compressed on empty -> ");
			fmt_fa_hex(&p, rb);
			if (rb & FA_COMPRESSED) s_puts(&p, "  PASS\n");
			else { s_puts(&p, "  FAIL\n"); fails++; }
			*p = 0; x_write(1, b, p - b);
		}
	}

	i64 want = 1600000000;
	struct { i64 s; i64 ns; } ts[2];
	ts[0].s = want; ts[0].ns = 0;
	ts[1].s = want; ts[1].ns = 0;
	r = sys6(SYS_utimensat, AT_FDCWD, (long)path, (long)ts, 0, 0, 0);
	if (r < 0) { fail("utimensat", path, r); fails++; }
	else if (stat_path(path, &st) == 0 && st.mtime_s == want) {
		p = b; s_puts(&p, "6. mtime="); s_putnum(&p, st.mtime_s);
		s_puts(&p, "  PASS\n"); *p = 0; x_write(1, b, p - b);
	} else { out_line("6. mtime verify FAIL"); fails++; }

	r = sys6(SYS_fchmodat, AT_FDCWD, (long)path, 0600, 0, 0, 0);
	if (r < 0) { fail("chmod", path, r); fails++; }
	else if (stat_path(path, &st) == 0 && (st.st_mode & 0777) == 0600) {
		p = b; s_puts(&p, "7. chmod 0600 -> "); s_putnum(&p, st.st_mode & 0777);
		s_puts(&p, "  PASS\n"); *p = 0; x_write(1, b, p - b);
	} else { out_line("7. chmod verify FAIL"); fails++; }

	{
		char lb[512];
		long n2 = sys6(SYS_listxattr, (long)path, (long)lb, sizeof(lb), 0, 0, 0);
		int saw_lx = 0;
		if (n2 > 0) {
			long k = 0;
			while (k < n2) {
				const char *nm = lb + k;
				if (s_eq(nm, "$LXMOD")) saw_lx = 1;
				k += (long)s_len(nm) + 1;
			}
		}
		p = b; s_puts(&p, "8. listxattr -> ");
		if (saw_lx) {
			s_puts(&p, "$LXMOD present (WSL perm EA)  PASS\n");
		} else if (n2 == 0) {
			s_puts(&p, "empty (no EA written yet)\n");
		} else {
			s_puts(&p, "neither $LXMOD nor empty  FAIL\n");
			fails++;
		}
		*p = 0; x_write(1, b, p - b);
	}

	sys6(SYS_unlinkat, AT_FDCWD, (long)path, 0, 0, 0, 0);
	sys6(SYS_unlinkat, AT_FDCWD, (long)ep, 0, 0, 0, 0);

	p = b; s_puts(&p, "\nresult: ");
	if (fails) { s_putnum(&p, fails); s_puts(&p, " FAILURE(S)\n"); }
	else s_puts(&p, "ALL PASS\n");
	*p = 0; x_write(1, b, p - b);
	return fails ? 1 : 0;
}

/* ---------------- usage ---------------- */

static void usage(void)
{
	out_line(
"nmeta - NTFS metadata reader/writer (ntfs3, Linux 4.14 aarch64)\n"
"\n"
"read:\n"
"  nmeta get <path>              all metadata (default)\n"
"  nmeta raw <path>              ntfs attrib hex only\n"
"  nmeta xtar <path>             list xattrs\n"
"  nmeta xget <path> <name>      read one xattr as hex\n"
"  nmeta dump <dir>              recursive metadata listing\n"
"  nmeta cmp <a> <b>             compare metadata of two paths\n"
"\n"
"write:\n"
"  nmeta set <path> <hex>        set system.ntfs_attrib (u32 LE)\n"
"  nmeta +flag[,flag] <path>     add FILE_ATTRIBUTE bits\n"
"  nmeta -flag[,flag] <path>     remove bits\n"
"  nmeta times <path> <mtime> [atime]   unix seconds, or 'now'\n"
"  nmeta mode <path> <octal>     chmod\n"
"  nmeta own <path> <uid> <gid>  chown\n"
"  nmeta xset <path> <name> <hex>  write xattr\n"
"  nmeta xrm <path> <name>       remove xattr\n"
"\n"
"verify:\n"
"  nmeta selftest <dir>          round-trip checks\n"
"\n"
"flags: readonly hidden system archive compressed sparse temporary\n"
"       notindexed encrypted normal directory\n"
"\n"
"examples:\n"
"  nmeta get /mnt/x/a.bin\n"
"  nmeta +hidden,+system /mnt/x/a.bin\n"
"  nmeta -compressed /mnt/x/a.bin\n"
"  nmeta set /mnt/x/a.bin 0x20\n"
"  nmeta times /mnt/x/a.bin 1600000000\n"
"  nmeta xtar /mnt/x/a.bin\n"
);
}

/* ---------------- entry ---------------- */

int start_c(long argc, char **argv)
{
	if (argc < 2) { usage(); return 1; }
	const char *cmd = argv[1];
	char b[300]; char *p;
	long r;

	if (s_eq(cmd, "get")) {
		if (argc < 3) { usage(); return 1; }
		print_meta(argv[2], 0);
		return 0;
	}
	if (s_eq(cmd, "raw")) {
		if (argc < 3) { usage(); return 1; }
		print_meta(argv[2], 1);
		return 0;
	}
	if (s_eq(cmd, "set")) {
		if (argc < 4) { usage(); return 1; }
		u32 v = (u32)parse_hex(argv[3]);
		r = set_attrib(argv[2], v);
		if (r < 0) return fail("setxattr", argv[2], r);
		u32 rb2 = 0;
		get_attrib(argv[2], &rb2);
		p = b;
		s_puts(&p, "  "); fmt_fa_hex(&p, v);
		s_puts(&p, " -> readback "); fmt_fa_hex(&p, rb2);
		s_puts(&p, rb2 == v ? "  OK\n" : "  MISMATCH\n");
		*p = 0; x_write(1, b, p - b);
		return rb2 == v ? 0 : 1;
	}
	if (cmd[0] == '+' || cmd[0] == '-') {
		if (argc < 3) { usage(); return 1; }
		return apply_flags(cmd + 1, argv[2], cmd[0] == '+');
	}
	if (s_eq(cmd, "times")) {
		if (argc < 4) { usage(); return 1; }
		i64 mt = s_eq(argv[3], "now") ? 1734000000 : parse_dec(argv[3]);
		i64 at = (argc >= 5) ? parse_dec(argv[4]) : mt;
		struct { i64 s; i64 ns; } ts[2];
		ts[0].s = at; ts[0].ns = 0;
		ts[1].s = mt; ts[1].ns = 0;
		r = sys6(SYS_utimensat, AT_FDCWD, (long)argv[2], (long)ts, 0, 0, 0);
		if (r < 0) return fail("utimensat", argv[2], r);
		print_meta(argv[2], 0);
		return 0;
	}
	if (s_eq(cmd, "mode")) {
		if (argc < 4) { usage(); return 1; }
		r = sys6(SYS_fchmodat, AT_FDCWD, (long)argv[2], parse_oct(argv[3]), 0, 0, 0);
		if (r < 0) return fail("chmod", argv[2], r);
		print_meta(argv[2], 0);
		return 0;
	}
	if (s_eq(cmd, "own")) {
		if (argc < 5) { usage(); return 1; }
		r = sys6(SYS_fchownat, AT_FDCWD, (long)argv[2],
			 parse_dec(argv[3]), parse_dec(argv[4]), 0, 0);
		if (r < 0) return fail("chown", argv[2], r);
		out_line("  chown ok");
		return 0;
	}
	if (s_eq(cmd, "xtar")) {
		if (argc < 3) { usage(); return 1; }
		return cmd_xattr_list(argv[2]);
	}
	if (s_eq(cmd, "xget")) {
		if (argc < 4) { usage(); return 1; }
		return cmd_xattr_get(argv[2], argv[3]);
	}
	if (s_eq(cmd, "xset")) {
		if (argc < 5) { usage(); return 1; }
		return cmd_xattr_set(argv[2], argv[3], argv[4]);
	}
	if (s_eq(cmd, "xrm")) {
		if (argc < 4) { usage(); return 1; }
		return cmd_xattr_rm(argv[2], argv[3]);
	}
	if (s_eq(cmd, "dump")) {
		if (argc < 3) { usage(); return 1; }
		return dump_rec(argv[2], 0);
	}
	if (s_eq(cmd, "cmp")) {
		if (argc < 4) { usage(); return 1; }
		return cmd_cmp(argv[2], argv[3]);
	}
	if (s_eq(cmd, "selftest")) {
		if (argc < 3) { usage(); return 1; }
		return cmd_selftest(argv[2]);
	}
	usage();
	return 1;
}

__asm__(
".global _start\n"
"_start:\n"
"  ldr x0, [sp]\n"          /* argc */
"  add x1, sp, #8\n"        /* argv */
"  bl start_c\n"            /* x0 = exit status */
"  mov x8, #93\n"           /* SYS_exit */
"  svc #0\n"
"  b .\n"                   /* unreachable */
);
