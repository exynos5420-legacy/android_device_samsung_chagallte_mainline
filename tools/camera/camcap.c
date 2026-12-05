/*
 * camcap: grab raw frames from the chagalllte front camera pipeline
 *   smiapp binner (v4l-subdev3) -> s5p-mipi-csis.1 (subdev1) -> FIMC-LITE.1 (subdev0) -> video6
 * Enables the CSIS -> FIMC-Lite link, propagates the sensor format, streams N frames,
 * writes the last one to argv[1] (default /data/local/tmp/cam.raw) and prints stats.
 * Optional argv[2] = exposure lines (V4L2_CID_EXPOSURE on the pixel_array subdev),
 *          argv[3] = analogue gain code.
 * Freestanding (raw ARM EABI syscalls + kernel UAPI headers):
 *   clang --target=armv7a-linux-gnueabi -mthumb -O2 -static -nostdlib -ffreestanding \
 *     -fno-stack-protector -fuse-ld=lld -Iuapi camcap.c -o camcap
 */
#include <linux/types.h>
#include <linux/media.h>
#include <linux/videodev2.h>
#include <linux/v4l2-subdev.h>

static long sc6(long n, long a, long b, long c, long d, long e, long f)
{
	register long r7 __asm__("r7") = n;
	register long r0 __asm__("r0") = a;
	register long r1 __asm__("r1") = b;
	register long r2 __asm__("r2") = c;
	register long r3 __asm__("r3") = d;
	register long r4 __asm__("r4") = e;
	register long r5 __asm__("r5") = f;
	__asm__ volatile("svc 0" : "+r"(r0) : "r"(r7), "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5) : "memory");
	return r0;
}
#define S_exit 1
#define S_write 4
#define S_close 6
#define S_ioctl 54
#define S_munmap 91
#define S_mmap2 192
#define S_openat 322
#define S_nanosleep 162


/* ARM EABI division helpers (no libgcc / compiler-rt in this freestanding build) */
static unsigned udiv_(unsigned a, unsigned b, unsigned *rem)
{
	unsigned q = 0, r = 0; int i;
	for (i = 31; i >= 0; i--) { r = (r << 1) | ((a >> i) & 1); if (r >= b) { r -= b; q |= 1u << i; } }
	if (rem) *rem = r;
	return q;
}
unsigned __aeabi_uidiv(unsigned a, unsigned b) { return udiv_(a, b, 0); }
unsigned long long __aeabi_uidivmod(unsigned a, unsigned b) { unsigned r; unsigned q = udiv_(a, b, &r); return q | ((unsigned long long)r << 32); }
int __aeabi_idiv(int a, int b) { int neg = (a < 0) ^ (b < 0); unsigned q = udiv_(a < 0 ? -a : a, b < 0 ? -b : b, 0); return neg ? -(int)q : (int)q; }
unsigned long long __aeabi_idivmod(int a, int b)
{
	unsigned r; unsigned q = udiv_(a < 0 ? -a : a, b < 0 ? -b : b, &r);
	int qs = ((a < 0) ^ (b < 0)) ? -(int)q : (int)q, rs = a < 0 ? -(int)r : (int)r;
	return (unsigned)qs | ((unsigned long long)(unsigned)rs << 32);
}

void *memset(void *d, int c, unsigned long n) { unsigned char *p = d; while (n--) *p++ = c; return d; }
void *memcpy(void *d, const void *s, unsigned long n) { unsigned char *p = d; const unsigned char *q = s; while (n--) *p++ = *q++; return d; }

static void out(const char *s) { long n = 0; while (s[n]) n++; sc6(S_write, 1, (long)s, n, 0, 0, 0); }
static void num(long v) { char b[24]; int i = 23; int neg = v < 0; b[i] = 0; if (neg) v = -v; do { b[--i] = '0' + v % 10; v /= 10; } while (v); if (neg) b[--i] = '-'; out(b + i); }
static void hx(unsigned v) { char b[9]; int i; for (i = 7; i >= 0; i--) { b[i] = "0123456789abcdef"[v & 15]; v >>= 4; } b[8] = 0; out(b); }
static long op(const char *p, int fl) { return sc6(S_openat, -100, (long)p, fl, 0644, 0, 0); }
static long io(long fd, unsigned long req, void *arg) { return sc6(S_ioctl, fd, req, (long)arg, 0, 0, 0); }
static void die(const char *m, long r) { out(m); out(" -> "); num(r); out("\n"); sc6(S_exit, 1, 0, 0, 0, 0, 0); }

static int streq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int startswith(const char *a, const char *b) { while (*b) if (*a++ != *b++) return 0; return 1; }

static long atol_(const char *s) { long v = 0; while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0'); return v; }

void cmain(int argc, char **argv)
{
	const char *file = argc > 1 ? argv[1] : "/data/local/tmp/cam.raw";
	long expo = argc > 2 ? atol_(argv[2]) : -1, again = argc > 3 ? atol_(argv[3]) : -1;
	long md = op("/dev/media0", 2), sen = op("/dev/v4l-subdev3", 2), pa = op("/dev/v4l-subdev2", 2);
	long csis = op("/dev/v4l-subdev1", 2), fl = op("/dev/v4l-subdev0", 2), vid = 0;
	struct media_entity_desc ed;
	__u32 id_csis = 0, id_fl = 0, id_vid = 0;
	struct v4l2_subdev_format f;
	struct v4l2_format vf;
	struct v4l2_requestbuffers rb;
	struct v4l2_buffer b;
	void *map[4];
	unsigned len[4];
	long r;
	int i, n;

	if (md < 0 || sen < 0 || csis < 0 || fl < 0)
		die("open", md < 0 ? md : sen);

	/* entity ids */
	memset(&ed, 0, sizeof(ed));
	for (ed.id = MEDIA_ENT_ID_FLAG_NEXT; io(md, MEDIA_IOC_ENUM_ENTITIES, &ed) == 0; ed.id |= MEDIA_ENT_ID_FLAG_NEXT) {
		if (startswith(ed.name, "s5p-mipi-csis")) id_csis = ed.id;
		if (startswith(ed.name, "FIMC-LITE")) id_fl = ed.id;
		if (startswith(ed.name, "fimc-lite.1.capture")) id_vid = ed.id;
	}
	out("csis id "); num(id_csis); out(" flite id "); num(id_fl); out("\n");

	/* enable link csis pad1 -> flite pad0 */
	{
		struct media_link_desc l;
		memset(&l, 0, sizeof(l));
		l.source.entity = id_csis; l.source.index = 1;
		l.sink.entity = id_fl; l.sink.index = 0;
		l.flags = MEDIA_LNK_FL_ENABLED;
		r = io(md, MEDIA_IOC_SETUP_LINK, &l);
		out("setup link "); num(r); out("\n");
		/* FIMC-Lite DMA source pad (1) -> video node pad 0 */
		memset(&l, 0, sizeof(l));
		l.source.entity = id_fl; l.source.index = 1;
		l.sink.entity = id_vid; l.sink.index = 0;
		l.flags = MEDIA_LNK_FL_ENABLED;
		r = io(md, MEDIA_IOC_SETUP_LINK, &l);
		out("setup link flite->video "); num(id_vid); out(" -> "); num(r); out("\n");
	}

	/* exposure / gain on the pixel array */
	if (pa >= 0 && expo >= 0) {
		struct v4l2_control c = { V4L2_CID_EXPOSURE, (int)expo };
		out("exposure "); num(io(pa, VIDIOC_S_CTRL, &c)); out("\n");
	}
	if (pa >= 0 && again >= 0) {
		struct v4l2_control c = { V4L2_CID_ANALOGUE_GAIN, (int)again };
		out("again "); num(io(pa, VIDIOC_S_CTRL, &c)); out("\n");
	}

	/* sensor source format */
	memset(&f, 0, sizeof(f));
	f.which = V4L2_SUBDEV_FORMAT_ACTIVE; f.pad = 1;
	r = io(sen, VIDIOC_SUBDEV_G_FMT, &f);
	/* ask for plain RAW8 (CSIS has no DPCM), keep whatever bayer order it gives */
	f.format.code = MEDIA_BUS_FMT_SGRBG8_1X8;
	r = io(sen, VIDIOC_SUBDEV_S_FMT, &f);
	out("sensor S_FMT raw8 "); num(r); out("\n");
	out("sensor fmt "); num(r); out(" "); num(f.format.width); out("x"); num(f.format.height); out(" code 0x"); hx(f.format.code); out("\n");

	/* csis sink + flite sink */
	f.pad = 0; r = io(csis, VIDIOC_SUBDEV_S_FMT, &f); out("csis S_FMT "); num(r); out(" code 0x"); hx(f.format.code); out("\n");
	f.pad = 0; r = io(fl, VIDIOC_SUBDEV_S_FMT, &f); out("flite S_FMT "); num(r); out(" "); num(f.format.width); out("x"); num(f.format.height); out("\n");

	/* video node: open after the link is enabled (pipeline open needs the sensor) */
	vid = op("/dev/video6", 2);
	if (vid < 0) die("open video6", vid);
	memset(&vf, 0, sizeof(vf));
	vf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
	io(vid, VIDIOC_G_FMT, &vf);
	vf.fmt.pix_mp.width = f.format.width; vf.fmt.pix_mp.height = f.format.height;
	if (f.format.code == MEDIA_BUS_FMT_SGRBG8_1X8 || f.format.code == MEDIA_BUS_FMT_SBGGR8_1X8 ||
	    f.format.code == MEDIA_BUS_FMT_SGBRG8_1X8 || f.format.code == MEDIA_BUS_FMT_SRGGB8_1X8)
		vf.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_SGRBG8;
	else
		vf.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_SGRBG10;
	vf.fmt.pix_mp.num_planes = 1;
	vf.fmt.pix_mp.plane_fmt[0].bytesperline = 0;	/* let the driver compute RAW8 sizes */
	vf.fmt.pix_mp.plane_fmt[0].sizeimage = 0;
	r = io(vid, VIDIOC_S_FMT, &vf);
	out("video S_FMT "); num(r); out(" "); num(vf.fmt.pix_mp.width); out("x"); num(vf.fmt.pix_mp.height);
	out(" fourcc 0x"); hx(vf.fmt.pix_mp.pixelformat); out(" size "); num(vf.fmt.pix_mp.plane_fmt[0].sizeimage); out("\n");
	if (r) {
		vf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
		r = io(vid, VIDIOC_G_FMT, &vf);
		out("single-plane G_FMT "); num(r); out("\n");
		die("S_FMT", r);
	}

	memset(&rb, 0, sizeof(rb));
	rb.count = 4; rb.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE; rb.memory = V4L2_MEMORY_MMAP;
	r = io(vid, VIDIOC_REQBUFS, &rb); if (r) die("REQBUFS", r);
	n = rb.count;
	for (i = 0; i < n; i++) {
		struct v4l2_plane pl[1];
		memset(&b, 0, sizeof(b)); memset(pl, 0, sizeof(pl));
		b.type = rb.type; b.memory = V4L2_MEMORY_MMAP; b.index = i; b.m.planes = pl; b.length = 1;
		r = io(vid, VIDIOC_QUERYBUF, &b); if (r) die("QUERYBUF", r);
		len[i] = pl[0].length;
		map[i] = (void *)sc6(S_mmap2, 0, len[i], 3, 1, vid, pl[0].m.mem_offset >> 12);
		if ((long)map[i] < 0 && (long)map[i] > -4096) die("mmap", (long)map[i]);
		r = io(vid, VIDIOC_QBUF, &b); if (r) die("QBUF", r);
	}
	{ int t = rb.type; r = io(vid, VIDIOC_STREAMON, &t); out("STREAMON "); num(r); out("\n"); if (r) die("STREAMON", r); }

	for (i = 0; i < 12; i++) {
		struct v4l2_plane pl[1];
		struct { long s, ns; } ts = { 0, 0 };
		memset(&b, 0, sizeof(b)); memset(pl, 0, sizeof(pl));
		b.type = rb.type; b.memory = V4L2_MEMORY_MMAP; b.m.planes = pl; b.length = 1;
		r = io(vid, VIDIOC_DQBUF, &b);
		if (r) { out("DQBUF "); num(r); out("\n"); break; }
		{
			unsigned char *p = map[b.index];
			unsigned long sum = 0, k, cnt = pl[0].bytesused;
			for (k = 0; k < cnt; k += 64) sum += p[k];
			out("frame "); num(i); out(" seq "); num(b.sequence); out(" used "); num(cnt);
			out(" mean "); num(cnt ? (long)(sum / (cnt / 64)) : -1); out("\n");
			if (i == 11 || i == 5) {
				long fd = op(file, 0x241);
				sc6(S_write, fd, (long)p, cnt, 0, 0, 0);
				sc6(S_close, fd, 0, 0, 0, 0, 0);
			}
		}
		(void)ts;
		r = io(vid, VIDIOC_QBUF, &b); if (r) break;
	}
	{ int t = rb.type; io(vid, VIDIOC_STREAMOFF, &t); }
	sc6(S_exit, 0, 0, 0, 0, 0, 0);
}

__attribute__((naked)) void _start(void)
{
	__asm__ volatile("ldr r0, [sp]\n add r1, sp, #4\n bl cmain\n");
}
