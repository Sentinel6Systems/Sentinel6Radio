// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (c) 2026 Sentinel6 Systems
/*
 * SPDR's voice coder: Codec 2 at 2400, 1600 and 1200 bit/s in whole numbers, for a processor without a floating point unit.
 * Written new, but it follows Codec 2 1.2.0 step by step (LGPL-2.1, Copyright David Rowe and
 * others): the same analysis, search and synthesis, the same constants and codebooks. It counts as derived from it, so
 * this file, its header and its tables are LGPL-2.1 too.
 * Only 16 x 16 and 32 x 32 to 32 bit multiplies in the loops (what a CK803S without the DSP option has).
 * What is left out against the float coder because its result does not change (much):
 *   - pitch: the low pass runs only for the every-5th samples that are used; the transform only over its 64 samples
 *   - no square roots of the amplitudes in the encoder (only their squares are used)
 *   - decoder: Codec 2's bass boost is off (synth)
 *   - decoder: no 1/x, sqrt and powf per bin (logarithm tables), no angle taken and turned back into sine and cosine
 */
#include "spdr/spdr_c2fix.h"
#include <string.h>
#include "spdr/spdr_c2fix_tables.h"
typedef int32_t s32;
typedef uint32_t u32;
typedef int64_t s64;
#define SIN(i) tcos[(i) + 384]
#define PI16 205887	// pi, Q16
#define STEP_MIN 13421773u	// 3.2 bins (a pitch of 160 samples), Q22
#define STEP_MAX 107374182u

static inline int clz(u32 x) { return x ? __builtin_clz(x) : 32; }
static inline s32 absl(s32 x) { return x < 0 ? -x : x; }
// b * x / 2^15: |b| < 2^30, |x| <= 2^16
static inline s32 mul15(s32 b, s32 x) { return (b >> 15) * x + ((s32)((b & 0x7fff) * x) >> 15); }
static inline s32 rsh(s32 v, int n) { return n >= 0 ? (n > 31 ? v >> 31 : v >> n) : (s32)((u32)v << -n); }
// ... within +-2^28
static inline s32 rshs(s32 v, int n)
{
	if (n < 0) {
		const s32 m = (1 << 28) >> (n < -28 ? 28 : -n);
		v = v > m ? m : v < -m ? -m : v;
		if (n < -28) n = -28;
	}
	return rsh(v, n);
}
// (n << extra) / d for n < d < 2^24 or a quotient that fits; extra a multiple of 8
static u32 divq(u32 n, u32 d, int extra)
{
	u32 q = n / d, r = n - q * d;
	for (; extra > 0; extra -= 8) {
		r <<= 8;
		u32 k = r / d;
		q = q << 8 | k;
		r -= k * d;
	}
	return q;
}
// log2(x), Q16
static inline s32 lg2(u32 x)
{
	int n = clz(x);
	x <<= n;
	const s32 *t = &tlg[x >> 24 & 127];
	return ((31 - n) << 16) + t[0] + (s32)((u32)(t[1] - t[0]) * (x >> 8 & 0xffff) >> 16);
}
// 2^(frac(x)), Q26
static inline s32 ex2(s32 x)
{
	const s32 *t = &tex[x >> 9 & 127];
	return t[0] + ((t[1] - t[0]) * (x & 511) >> 9);
}
// 2^x (x Q16) as a whole number, 0 to 2^31
static inline u32 pow2(s32 x)
{
	int e = x >> 16;
	return e < -1 ? 0 : e > 30 ? 0x7fffffff : e >= 26 ? (u32)ex2(x) << (e - 26) : (u32)ex2(x) >> (26 - e);
}
static inline u32 sq(s32 x) { return (u32)x * (u32)x; }	// |x| < 2^16
static s32 lg_add(s32 a, s32 b)	// log2(2^a + 2^b)
{
	s32 h = a > b ? a : b, l = a > b ? b : a;
	return h + lg2((1u << 26) + pow2(l - h + (26 << 16))) - (26 << 16);
}
static inline void cis(u32 ph, s32 *c, s32 *s)	// Q14
{
	const int16_t *t = &tcos[ph >> 23];
	s32 f = ph >> 8 & 0x7fff;
	*c = t[0] + ((t[1] - t[0]) * f >> 15);
	t += 384;
	*s = t[0] + ((t[1] - t[0]) * f >> 15);
}

// ---- the transform: 256 complex points, radix 4, forward, answers in digit-reversed order (trev) ----
// Every value stays under 2^17: from the largest input size m and the sum of all sizes s1 the largest possible value
// after each stage is known before, and each stage's answers are shifted to leave room for the next. Returns the sum of the shifts.
#define LIM 130000u
#define TW(xr, xi, c, s, out) do { (out)[0] = ((xr) * (c) + (xi) * (s) + rnd) >> sh; (out)[1] = ((xi) * (c) - (xr) * (s) + rnd) >> sh; } while (0)
static void stage(s32 *z, int q, int step, int o)
{
	const int sh = 14 + o;
	const s32 rnd = 1 << (sh - 1), r0 = o ? 1 << (o - 1) : 0;
	const int q2 = 2 * q;
	s32 *const end = z + 512;
	for (s32 *p = z; p < end; p += 4 * q2) {
		s32 *a = p, *b = a + q2, *c = b + q2, *d = c + q2;
		s32 s0 = a[0] + c[0], s1 = a[0] - c[0], s2 = b[0] + d[0], s3 = b[0] - d[0];
		s32 t0 = a[1] + c[1], t1 = a[1] - c[1], t2 = b[1] + d[1], t3 = b[1] - d[1];
		a[0] = (s0 + s2 + r0) >> o; a[1] = (t0 + t2 + r0) >> o;
		c[0] = (s0 - s2 + r0) >> o; c[1] = (t0 - t2 + r0) >> o;
		b[0] = (s1 + t3 + r0) >> o; b[1] = (t1 - s3 + r0) >> o;
		d[0] = (s1 - t3 + r0) >> o; d[1] = (t1 + s3 + r0) >> o;
	}
	for (int n = 1; n < q; n++) {
		const int16_t *w = &tcos[n * step], *w2 = &tcos[2 * n * step], *w3 = &tcos[3 * n * step];
		const s32 c1 = w[0], c2 = w2[0], c3 = w3[0], n1 = SIN(n * step),
			n2 = SIN(2 * n * step), n3 = SIN(3 * n * step);
		for (s32 *p = z + 2 * n; p < end; p += 4 * q2) {
			s32 *b = p + q2, *c = b + q2, *d = c + q2;
			s32 ar = p[0], cr = c[0], br = b[0], dr = d[0], ai = p[1], ci = c[1], bi = b[1], di = d[1];
			s32 s0 = ar + cr, s1 = ar - cr, s2 = br + dr, s3 = br - dr;
			s32 t0 = ai + ci, t1 = ai - ci, t2 = bi + di, t3 = bi - di;
			p[0] = (s0 + s2 + r0) >> o; p[1] = (t0 + t2 + r0) >> o;
			s0 -= s2; t0 -= t2;
			TW(s0, t0, c2, n2, c);
			s0 = s1 + t3; t0 = t1 - s3;
			TW(s0, t0, c1, n1, b);
			s0 = s1 - t3; t0 = t1 + s3;
			TW(s0, t0, c3, n3, d);
		}
	}
}
// The first stage when only the first nz (<= 64) points are not zero: the point itself in each quarter, turned
static void spread4(s32 *z, int nz, int o)
{
	const int sh = 14 + o;
	const s32 rnd = 1 << (sh - 1), r0 = o ? 1 << (o - 1) : 0;
	for (int n = 0; n < nz; n++, z += 2) {
		s32 x = z[0], y = z[1];
		TW(x, y, tcos[2 * n], SIN(2 * n), z + 128);
		TW(x, y, tcos[4 * n], SIN(4 * n), z + 256);
		TW(x, y, tcos[6 * n], SIN(6 * n), z + 384);
		z[0] = (x + r0) >> o; z[1] = (y + r0) >> o;
	}
}
// ... the first two stages when only the first nz (<= 16) are not zero
static void spread16(s32 *z, int nz, int o)
{
	const int sh = 14 + o;
	const s32 rnd = 1 << (sh - 1);
	for (int r1 = 3; r1 >= 0; r1--)
		for (int r2 = 3; r2 >= 0; r2--) {
			s32 *p = z + 2 * (r1 * 64 + r2 * 16);
			int a = 0, st = 2 * (r1 + 4 * r2);
			for (int n = 0; n < nz; n++, a += st) {
				s32 x = z[2 * n], y = z[2 * n + 1];
				TW(x, y, tcos[a & 511], SIN(a & 511), p + 2 * n);
			}
		}
}
static int fft256(s32 *z, u32 m, u32 s1, int nz)
{
	int cum = 0, o;
	u32 g = m;
#define NEXT(k) do { g = g * (k) < s1 ? g * (k) : s1; u32 h = g * 4 < s1 ? g * 4 : s1; for (o = 0; (h >> cum >> o) >= LIM; o++) { } cum += o; } while (0)
	if (nz <= 16) {
		NEXT(1);
		spread16(z, nz, o);
	} else {
		if (nz <= 64) {
			NEXT(1);
			spread4(z, nz, o);
		} else {
			NEXT(4);
			stage(z, 64, 2, o);
		}
		NEXT(4);
		stage(z, 16, 8, o);
	}
	NEXT(4);
	stage(z, 4, 32, o);
	for (s32 *p = z; p < z + 512; p += 8) {
		s32 s0 = p[0] + p[4], s1_ = p[0] - p[4], s2 = p[2] + p[6], s3 = p[2] - p[6];
		s32 t0 = p[1] + p[5], t1 = p[1] - p[5], t2 = p[3] + p[7], t3 = p[3] - p[7];
		p[0] = s0 + s2; p[1] = t0 + t2; p[4] = s0 - s2; p[5] = t0 - t2;
		p[2] = s1_ + t3; p[3] = t1 - s3; p[6] = s1_ - t3; p[7] = t1 + s3;
	}
	return cum;
}
// From the 256-point transform of a real signal's 512 samples (even: real, odd: imaginary) its own transform's points
// lo .. 256-lo (and their mirror): x[2k], x[2k+1] = X[k] / 2
static void split(const s32 *z, s32 *x, int lo, int hi)
{
	if (lo == 0) {
		x[0] = (z[0] + z[1]) >> 1; x[1] = 0;
		x[512] = (z[0] - z[1]) >> 1; x[513] = 0;
		lo = 1;
	}
	for (int k = lo; k <= hi; k++) {
		const s32 *p = z + 2 * trev[k], *q = z + 2 * trev[256 - k];
		s32 pr = p[0], qr = q[0], pi = p[1], qi = q[1];
		s32 er = pr + qr, ei = pi - qi, dr = (pr - qr) >> 1, di = (pi + qi) >> 1;	// Z[k] +- conj Z[256-k]
		s32 c = tcos[k], s = SIN(k);
		s32 tr = (di * c - dr * s + 4096) >> 13, ti = (dr * c + di * s + 4096) >> 13;	// -j W (d), doubled back
		x[2 * k] = (er + tr) >> 2; x[2 * k + 1] = (ei - ti) >> 2;
		x[512 - 2 * k] = (er - tr) >> 2; x[513 - 2 * k] = (-ei - ti) >> 2;
	}
}

// ---- encoder ----
typedef c2fix_frame_t frame_t;

static void window_speech(const int16_t *s, frame_t *f)
{
	u32 m = 0;
	s += 21;
	for (int i = 0; i < 278; i++) {
		s32 a = s[i];
		m |= a ^ a >> 31;
	}
	int g = clz(m) - 18;	// |s| << g < 2^14
	const int up = g > 8 ? g - 8 : 0, sh = 8 - g + up;
	const s32 r = sh ? 1 << (sh - 1) : 0;
	for (int i = 0; i < 278; i++) {
		s32 t = (((s[i] * twin[i < 139 ? i : 278 - i] + r) >> sh) << up), h = (t + 128) >> 8;
		f->v[i] = h;
		f->vl[i] = t - (h << 8);
	}
	f->g = g;
}
static void spectrum(frame_t *f, s32 *z)
{
	const int16_t *v = f->v;
	u32 s1 = 0;
	memset(z, 0, 512 * sizeof(s32));
	for (int i = 0; i < 139; i++) {
		s32 a = v[139 + i], b = v[i];
		z[i] = a; z[373 + i] = b;
		s1 += absl(a); s1 += absl(b);
	}
	f->ex = fft256(z, 23170, s1 + 1, 256) + 1;
	split(z, f->xk, 0, 128);
	u32 tot = 0;
	for (int k = 0; k <= 256; k++) {
		s32 a = f->xk[2 * k], b = f->xk[2 * k + 1];
		u32 e = sq(a) + sq(b);
		f->p[k] = e;
		tot += e >> 9;
	}
	int ps = 10 - clz(tot);
	if (ps < 0) ps = 0;
	for (int k = 0; k <= 256; k++) f->p[k] >>= ps;
	for (int k = 257; k < 360; k++) f->p[k] = f->p[512 - k];
	f->ps = ps;
}
// The pitch: the strongest line of the squared, low-passed speech. Returns its bin (3.125 Hz each)
static int pitch_bin(c2fix_enc_t *e, const int16_t *pcm, s32 *z)
{
	s32 *y = e->y, mx, my;
	u32 m = 0, h = 0;
	// The history keeps 30 bits: a common exponent q follows the loudest value in it
	for (int i = 0; i < 80; i++) { s32 a = pcm[i]; h |= a ^ a >> 31; }
	for (int i = 80; i < 128; i++) m |= y[i] ^ y[i] >> 31;
	for (int i = 16; i < 64; i++) m |= e->sq[i] ^ e->sq[i] >> 31;
	m |= e->mem_x >> 1;	// the last square: after a constant level the only large value left
	int up = clz(m) - 3, q = 2 * clz(h) - 34;	// room: the old values to 2^29, squares to 2^30
	if (up > q - e->q) up = q - e->q;
	if (up > 12 - e->q) up = 12 - e->q;
	if (up < -e->q) up = -e->q;
	if (up == 1) up = 0;
	e->q = q = e->q + up;
	for (int i = 0; i < 48; i++) { y[i] = rsh(y[80 + i], -up); e->sq[i] = rsh(e->sq[16 + i], -up); }
	mx = rsh(e->mem_x, -up); my = rsh(e->mem_y, -up);
	for (int i = 0; i < 80; i++) {
		s32 v = pcm[i] * pcm[i] << q;
		my = v - mx + my - ((my >> 16) * 3277 + (s32)((u32)((my & 0xffff) * 3277) >> 16));	// 0.95 of the last
		mx = v;
		y[48 + i] = my + (1 << q);
	}
	e->mem_x = mx; e->mem_y = my;
	m = 0;
	for (int i = 1; i < 128; i++) m |= y[i] ^ y[i] >> 31;
	int sh = 18 - clz(m);	// y >> sh: 14 bits; the 8 bits below are taken along
	for (int i = 0; i < 16; i++) {
		const s32 *a = y + 1 + 5 * i, *b = a + 47;	// the 48 newest at sample 5 i
		s32 s = 0, t = 0;
		if (sh >= 8) for (int j = 0; j < 24; j++) {
			s32 u = (*a++ >> (sh - 8)) + (*b-- >> (sh - 8)), c = tfir[j];
			s += (u >> 8) * c; t += (u & 255) * c;
		} else for (int j = 0; j < 24; j++) {
			s32 u = (*a++ + *b--) << (8 - sh), c = tfir[j];
			s += (u >> 8) * c; t += (u & 255) * c;
		}
		s += t >> 8;
		e->sq[48 + i] = rsh(s, 16 - sh);
	}
	m = 0;
	for (int i = 0; i < 64; i++) m |= e->sq[i] ^ e->sq[i] >> 31;
	int g = clz(m) - 17;	// to 15 bits
	u32 s1 = 0;
	memset(z, 0, 512 * sizeof(s32));
	for (int i = 0; i < 64; i++) {
		s32 a = (rsh(e->sq[i], -g) * tdec[i] + 16384) >> 15;
		z[i] = a;
		s1 += absl(a);
	}
	fft256(z, 46341, s1 + 1, 32);
	s32 *const x = e->x;
	split(z, x, 1, 128);
	u32 *pw = (u32 *)z;
	for (int k = 15; k <= 130; k++) pw[k] = sq(x[2 * k]) + sq(x[2 * k + 1]);
	u32 gm = 0;
	int gb = 16;
	for (int k = 16; k <= 128; k++) if (pw[k] > gm) { gm = pw[k]; gb = k; }
	int best = gb;
	for (int mult = 2; gb / mult >= 16; mult++) {
		int b = gb / mult, lo = 4 * b / 5, hi = 6 * b / 5;
		if (lo < 16) lo = 16;
		u32 th = e->prev_bin > lo && e->prev_bin < hi ? gm / 20 * 3 : gm / 10 * 3, lm = 0;
		int lb = lo;
		for (b = lo; b <= hi; b++) if (pw[b] > lm) { lm = pw[b]; lb = b; }
		if (lm > th && lm > pw[lb - 1] && lm > pw[lb + 1]) best = lb;
	}
	e->prev_bin = best;
	return best;
}
static u32 step_of(u32 per) { return divq(0x80000000u, per, 16) ; }	// 512 / pitch, Q22 (2^47 / per)
static u32 refine(const u32 *p, u32 per, u32 d, int n, int L)
{
	u32 em = 0, best = 0;
	for (; n > 0; n--, per += d) {
		u32 st = step_of(per), c = 1u << 21, e = 0;
		for (int m = L; m > 0; m--) {
			c += st;
			e += p[c >> 22];
		}
		if (e > em) { em = e; best = per; }
	}
	return best;
}
static void find_pitch(frame_t *f, int bin)
{
	u32 per = (2560u * 65536 + bin / 2) / bin, b;
	b = refine(f->p, per - (5 << 16), 1 << 16, 11, tl0[bin]);
	if (b) per = b;
	b = refine(f->p, per - (1 << 16), 1 << 14, 9, per >> 17);
	if (b) per = b;
	if (per > 160 << 16) per = 160 << 16;
	if (per < 20 << 16) per = 20 << 16;
	f->per = per;
	f->L = per >> 17;
	if ((u32)f->L * 40 >= 19 * (per >> 16) + (19 * (per & 0xffff) >> 16)) f->L--;
	f->step = step_of(per);
}
static int is_voiced(const frame_t *f)
{
	const u32 *p = f->p, st = f->step, half = 1u << 21;
	// Codec 2's 1E-4, in this frame's units
	int ks = f->ps + 2 * (f->ex - f->g);
	u32 k = ks >= 3 ? 0 : ks >= -26 ? (u32)rsh(5, ks) : 5u << 26;
	int l1 = f->L / 4, l2 = f->L / 2, L = f->L;
	u32 sig = k, err = k, low = k, high = k, pos;
	int b = (st / 2 + half) >> 22, e = (l1 * st + st / 2 + half) >> 22;
	for (; b < e; b++) sig += p[b];
	low = sig;
	e = (l2 * st + st / 2 + half) >> 22;
	int b2 = (l2 * st - st / 2 + half) >> 22;
	for (; b < e; b++) low += p[b];
	e = (L * st + st / 2 + half) >> 22;
	for (b = b2; b < e; b++) high += p[b];
	const u32 up = (1u << 22) - 1;
	u32 fit = 0;
	int al = (st - st / 2 + up) >> 22;
	pos = 0;
	for (int l = 1; l <= l1; l++) {
		pos += st;
		int bl = (pos + st / 2 + up) >> 22, off = 256 - (int)(((256u << 22) - pos + half) >> 22);
		s32 cr = 0, ci = 0;
		u32 den = 0;
		const s32 *x = f->xk + 2 * al;
		for (int m = al; m < bl; m++) {
			s32 w = twspec[absl(m - off)];
			cr += *x++ * w;
			ci += *x++ * w;
			den += w * w;
			err += p[m];
		}
		al = bl;
		cr >>= 14; ci >>= 14;
		u32 q = (sq(cr) + sq(ci)) / (den >> 16);
		fit += f->ps < 12 ? q << (12 - f->ps) : q >> (f->ps - 12);
	}
	err = err > fit ? err - fit : 0;
	if (err < k) err = k;
	int v = sig / 4 > err - err / 211;
	if (!v && low / 10 > high) v = 1;
	if (v && (low < high / 10 || (low < (high >> 12) * 1631 && f->per >= 8738133))) v = 0;
	return v;
}
// The sum of c[5-i] T_i(x), x Q16. The search steps up to 656 past -1, more than mul15() takes: the same product, exact
// to |x| < 2^17
static s32 cheb(const s32 *c, s32 x)
{
	const s32 h = x >> 1, odd = -(x & 1);
#define MULX(b) (((b) >> 15) * x + ((((b) & 0x7fff) * h + (((b) & 0x7fff & odd) >> 1)) >> 14))
	s32 b1 = c[0], b2 = 0, t;
	for (int i = 1; i < 5; i++) {
		t = c[i] + MULX(b1) - b2;
		b2 = b1; b1 = t;
	}
	return c[5] + (MULX(b1) >> 1) - b2;
#undef MULX
}
static u32 isqrt(u32 x)
{
	u32 r = 0;
	for (u32 b = 1u << 30; b; b >>= 2) {
		if (x >= r + b) { x -= r + b; r = r >> 1 | b; } else r >>= 1;
	}
	return r;
}
static s32 acos28(s32 x)	// x Q28 to radians Q16
{
	int neg = x < 0;
	if (absl(x) > 1 << 28) x = 1 << 28;	// (just outside the circle)
	u32 t = ((1u << 28) - (u32)absl(x)) << 3;		// (1 - |x|) / 2, Q32
	u32 s = isqrt(t);					// Q16
	s32 a = tasin[s >> 8] + ((tasin[(s >> 8) + 1] - tasin[s >> 8]) * (s32)(s & 255) >> 8);
	return neg ? PI16 - a : a;
}
// The spectral envelope: 10 line frequencies (Q16 radians) of the windowed speech; returns log2 of the energy
static s32 envelope(const frame_t *f, s32 lsp[10])
{
	s64 rr[11];
	s32 r[11], a[11], e;
	for (int j = 0; j <= 10; j++) {
		const int16_t *p = f->v, *q = p + j, *pl = f->vl, *ql = pl + j;
		s32 hi = 0, x = 0;
		u32 lo = 0;
		int n = 278 - j;
		for (; n >= 4; n -= 4, p += 4, q += 4) {
			s32 s = p[0] * q[0] + p[1] * q[1] + p[2] * q[2] + p[3] * q[3];
			hi += s >> 16; lo += s & 0xffff;
		}
		for (; n > 0; n--) { s32 s = *p++ * *q++; hi += s >> 16; lo += s & 0xffff; }
		p = f->v; q = p + j;
		for (n = 278 - j; n > 0; n--) x += *p++ * *ql++ + *q++ * *pl++;
		rr[j] = (((s64)hi << 16) + lo) * 256 + x;	// Q8
	}
	if (rr[0] == 0) {
		for (int i = 0; i < 10; i++) lsp[i] = i * PI16 / 10;
		return -(100 << 16);
	}
	int n = 0;
	while (rr[0] >> n >= 1 << 30) n++;
	if (n == 0) while (rr[0] << -n < 1 << 29) n--;
	for (int j = 0; j <= 10; j++) r[j] = n >= 0 ? rr[j] >> n : rr[j] << -n;
	a[0] = 1 << 22;	// Q22: no coefficient of a stable filter passes 252
	e = r[0];
	for (int i = 1; i <= 10; i++) {
		s64 s = (s64)r[i] << 22;
		for (int j = 1; j < i; j++) s += (s64)a[j] * r[i - j];
		int z = clz(e) - 2;
		if (z > 22) z = 22;
		s64 num = s >> (22 - z);
		s32 k = 0;
		if (e >= 128 && (num < 0 ? -num <= (s64)e << z : num <= (s64)e << z)) {
			u32 d = (u32)(e << z) >> 8, un = (u32)(num < 0 ? -num : num) >> 8, q = un / d;
			un -= q * d;
			for (int t = 0; t < 3; t++) { un <<= 10; u32 x = un / d; q = q << 10 | x; un -= x * d; }
			k = num < 0 ? (s32)q : -(s32)q;
		}
		s32 b[11];
		for (int j = 1; j < i; j++) b[j] = a[j] + (s32)((s64)k * a[i - j] >> 30);
		for (int j = 1; j < i; j++) a[j] = b[j];
		a[i] = k >> 8;
		e -= (s32)((s64)(s32)((s64)k * k >> 30) * e >> 30);
	}
	s32 P[6], Q[6];
	for (int i = 1; i <= 10; i++) a[i] = (s64)a[i] * tbw[i] >> 34;	// Q18
	P[0] = Q[0] = 1 << 18;
	for (int i = 1; i <= 5; i++) {
		P[i] = a[i] + a[11 - i] - P[i - 1];
		Q[i] = a[i] - a[11 - i] + Q[i - 1];
	}
	for (int i = 0; i < 5; i++) { P[i] *= 2; Q[i] *= 2; }
	s32 *poly[2] = { P, Q };
	for (int i = 0; i < 2; i++) {
		u32 s = 0;
		for (int j = 0; j < 6; j++) s += absl(poly[i][j]);
		int sh = clz(s) - 6;	// cheb() needs six times the sum under 2^29
		for (int j = 0; j < 6; j++) poly[i][j] = rsh(poly[i][j], -sh);
	}
	int roots = 0;
	s32 xl = 1 << 28, xr = 0, xm = 0;
	const s32 delta = 2684355;
	for (int j = 0; j < 10; j++) {
		const s32 *c = poly[j & 1];
		s32 pl = cheb(c, (xl + 2048) >> 12), pr;
		while (xr >= -(1 << 28)) {
			xr = xl - delta;
			pr = cheb(c, (xr + 2048) >> 12);
			if ((pr ^ pl) < 0 || pr == 0) {
				roots++;
				for (int k = 0; k <= 5; k++) {
					xm = (xl + xr) >> 1;
					s32 pm = cheb(c, (xm + 2048) >> 12);
					if ((pm ^ pl) >= 0 && pm != 0 && pl != 0) { pl = pm; xl = xm; } else xr = xm;
				}
				lsp[j] = acos28(xm);
				xl = xm;
				break;
			}
			pl = pr;
			xl = xr;
		}
	}
	if (roots != 10) for (int i = 0; i < 10; i++) lsp[i] = i * PI16 / 10;
	// e is the energy of v times 2^-n; the float coder's window holds 1 / (512 x 104.25) more: log2 of it is -15.7038
	return e > 0 ? lg2(e) + ((n - 8 - 2 * f->g) << 16) - 1029171 : -(100 << 16);
}
static int search2(const int16_t *cb, const s32 *err, const s32 *w, int sh)
{
	u32 min = 1u << 31;
	int best = 0;
	for (int i = 0; i < 512; i++, cb += 5) {
		s32 v = ((err[0] - cb[0]) * w[0]) >> sh;
		u32 d = v * v;
		if (d >= min) continue;
		v = ((err[1] - cb[1]) * w[1]) >> sh; d += v * v; if (d >= min) continue;
		v = ((err[2] - cb[2]) * w[2]) >> sh; d += v * v; if (d >= min) continue;
		v = ((err[3] - cb[3]) * w[3]) >> sh; d += v * v; if (d >= min) continue;
		v = ((err[4] - cb[4]) * w[4]) >> sh; d += v * v; if (d >= min) continue;
		min = d;
		best = i;
	}
	return best;
}
static void find_lsp_codes(const s32 x[10], int ix[3])
{
	s32 lw[10], w2[5], w3[5], e2[5], e3[5], lo = 0x7fffffff, big = 0;
	s32 x14[10];
	for (int i = 0; i < 10; i++) {
		s32 d = i == 0 ? x[0] : x[i] - x[i - 1], n = i == 9 ? PI16 - x[9] : x[i + 1] - x[i];
		if (n < d) d = n;
		lw[i] = lg2(d + 655 > 0 ? d + 655 : 1);
		if (lw[i] < lo) lo = lw[i];
		x14[i] = (x[i] + 2) >> 2;
	}
	u32 min = 1u << 31;
	int best = 0;
	const uint16_t *c = cb1;
	for (int i = 0; i < 512; i++, c += 10) {
		u32 d = 0;
		int j = 0;
		do {
			s32 v = x14[j] - c[j];
			d += v * v;
			if (d >= min) goto no;
			v = x14[j + 1] - c[j + 1];
			d += v * v;
			if (d >= min) goto no;
			j += 2;
		} while (j < 10);
		min = d;
		best = i;
no:		;
	}
	ix[0] = best;
	c = cb1 + 10 * best;
	for (int i = 0; i < 5; i++) {
		w2[i] = pow2((14 << 16) - ((lw[2 * i] - lo) >> 1));	// the roots of the weights
		w3[i] = pow2((14 << 16) - ((lw[2 * i + 1] - lo) >> 1));
		e2[i] = x[2 * i] - (c[2 * i] << 2);
		e3[i] = x[2 * i + 1] - (c[2 * i + 1] << 2);
		big |= absl(e2[i]) | absl(e3[i]);
	}
	int sh = big < 32768 - 18400 ? 14 : big < 65536 - 18400 ? 15 : 17;
	ix[1] = search2(cb2, e2, w2, sh);
	ix[2] = search2(cb3, e3, w3, sh);
}
static int find_woe(c2fix_enc_t *e, u32 per, s32 lg_e)
{
	s32 x0 = lg2(160u << 16) - lg2(per);
	s32 x1 = mul15(lg_add(lg_e, -870824), 49320) << 1;	// 10 log10 = 3.0103 log2 (Q14); 1E-4 is 2^-13.29
	s32 w0 = 30 * 256, w1 = 4096, d;	// Q8, Q12
	const s32 dB = 65536;
	if (x1 < 0) { w0 = w0 * 3 / 5; w1 = (w1 * 3 + 5) / 10; }
	if (x1 < -10 * dB) { w0 = w0 * 3 / 10; w1 = (w1 * 3 + 5) / 10; }
	d = absl(x0 - e->xq[0]);
	if (d < 13107) { w0 *= 2; w1 = w1 * 3 / 2; } else if (d > 32768) w0 /= 2;
	if (x1 < e->xq[1] - 10 * dB) w1 /= 2;
	if (x1 < e->xq[1] - 20 * dB) w1 /= 2;
	s32 p0 = mul15(e->xq[0], 26214), p1 = mul15(e->xq[1], 29491), e0 = x0 - p0, e1 = x1 - p1;
	int best = -1;
	for (int sh = 9; best < 0; sh += 3) {
		u32 min = 1u << 31;
		for (int i = 0; i < 256; i++) {
			s32 a = ((e0 - cbge[2 * i]) >> 4) * w0 >> sh, b;
			if (absl(a) > 32767) continue;
			u32 q = a * a;
			if (q >= min) continue;
			b = ((e1 - cbge[2 * i + 1]) >> 5) * w1 >> (sh + 3);
			if (absl(b) > 32767) continue;
			q += b * b;
			if (q < min) { min = q; best = i; }
		}
	}
	e->xq[0] = p0 + cbge[2 * best];
	e->xq[1] = p1 + cbge[2 * best + 1];
	return best;
}
// 2400 and 1600: each line frequency by itself, the nearest of a few (in Hz)
static const uint8_t lsp_bits[10] = { 4, 4, 4, 4, 4, 4, 4, 3, 3, 2 };
static int find_lsp1(const uint16_t *cb, int n, s32 lsp)
{
	const s32 x = mul15(lsp, 10186);	// Q16 radians to 16ths of a Hz
	int best = 0;
	for (int i = 1; i < n; i++)
		if (absl(x - 16 * cb[i]) < absl(x - 16 * cb[best])) best = i;
	return best;
}
// 1600: pitch and level each by itself, in even steps: 128 of 0.175 bins from 3.2 bins (WO_STEP, Q22), 32 of 1.5625 dB
// from -10 dB
#define WO_STEP 734003u
static int find_wo(u32 step)
{
	const u32 i = step <= STEP_MIN ? 0 : (step - STEP_MIN + WO_STEP / 2) / WO_STEP;
	return i > 127 ? 127 : (int)i;
}
static int find_e(s32 lg_e)
{
	const s32 i = (mul15(lg_e, 63131) + 452198) >> 16;	// log2 to steps is x 1.92659; + 6.4 for the -10 dB, + 0.5
	return i < 0 ? 0 : i > 31 ? 31 : i;
}
static void put(uint8_t *bits, int *at, u32 v, int n)
{
	v ^= v >> 1;
	while (n-- > 0) { bits[*at >> 3] |= (v >> n & 1) << (7 - (*at & 7)); ++*at; }
}
static void analyse(c2fix_enc_t *s, const int16_t *pcm)
{
	frame_t *const f = &s->f;
	memmove(s->sn, s->sn + 80, 240 * sizeof(int16_t));
	memcpy(s->sn + 240, pcm, 80 * sizeof(int16_t));
	window_speech(s->sn, f);
	spectrum(f, s->z);
	find_pitch(f, pitch_bin(s, pcm, s->z));
	f->voiced = is_voiced(f);
}
void c2fix_enc_init(c2fix_enc_t *s, int rate)
{
	memset(s, 0, sizeof *s);
	s->rate = rate;
	for (int i = 0; i < 320; i++) s->sn[i] = 1;
	s->prev_bin = 16;
}
void c2fix_encode(c2fix_enc_t *s, uint8_t *bits, const int16_t *pcm)
{
	const frame_t *const f = &s->f;
	s32 lsp[10];
	int ix[3], at = 0;
	memset(bits, 0, C2FIX_FRAME_BYTES(s->rate));
	for (int k = 0; 80 * k < C2FIX_FRAME_SAMPLES(s->rate); k++) {
		analyse(s, pcm + 80 * k);
		put(bits, &at, f->voiced, 1);
		if (k & 1) {
			s32 e = envelope(f, lsp);
			if (s->rate == C2FIX_1600 || s->rate == C2FIX_3200) {
				put(bits, &at, find_wo(f->step), 7);
				put(bits, &at, find_e(e), 5);
			} else {
				put(bits, &at, find_woe(s, f->per, e), 8);
			}
		}
	}
	if (s->rate == C2FIX_3200) {	// each line frequency as its distance from the one before it, as that one is heard
		s32 at16 = 0;	// Q16 radians
		for (int i = 0; i < 10; i++) {
			const int c = find_lsp1(tlspd + 32 * i, 32, lsp[i] - at16);
			at16 += (tlspd[32 * i + c] * 52707 + 512) >> 10;
			put(bits, &at, c, 5);
		}
		return;
	}
	if (s->rate != C2FIX_1200) {
		const uint16_t *cb = tlsp;
		for (int i = 0; i < 10; cb += 1 << lsp_bits[i], i++)
			put(bits, &at, find_lsp1(cb, 1 << lsp_bits[i], lsp[i]), lsp_bits[i]);
		return;
	}
	find_lsp_codes(lsp, ix);
	for (int i = 0; i < 3; i++) put(bits, &at, ix[i], 9);
}

// ---- decoder ----
static u32 get(const uint8_t *bits, int *at, int n)
{
	u32 v = 0, g = 0;
	while (n-- > 0) { v = v << 1 | (bits[*at >> 3] >> (7 - (*at & 7)) & 1); ++*at; }
	for (; v; v >>= 1) g ^= v;
	return g;
}
typedef struct { u32 step; int voiced; s32 lg_e; } model_t;
static void get_woe(c2fix_dec_t *s, model_t *m, int n)
{
	s->xq[0] = mul15(s->xq[0], 26214) + cbge[2 * n];
	s->xq[1] = mul15(s->xq[1], 29491) + cbge[2 * n + 1];
	u32 st = pow2(s->xq[0] + 1551766);	// 3.2 x 2^22 is 2^23.67807
	m->step = st < STEP_MIN ? STEP_MIN : st > STEP_MAX ? STEP_MAX : st;
	m->lg_e = mul15(s->xq[1], 10885);	// / 3.0103
}
static void get_wo_e(model_t *m, int wo, int e)
{
	m->step = STEP_MIN + (u32)wo * WO_STEP;
	m->lg_e = e * 68033 / 2 - 217706;	// (1.5625 e - 10) / 3.0103
}
static void between(model_t *m, const model_t *a, const model_t *b)
{
	if (m->voiced && !a->voiced && !b->voiced) m->voiced = 0;
	m->step = !m->voiced ? STEP_MIN : a->voiced && b->voiced ? (a->step + b->step) / 2 : b->voiced ? b->step : a->step;
	m->lg_e = (a->lg_e + b->lg_e) >> 1;
}
static void lsp_to_a(const s32 *lsp, s32 a[11])	// Q20
{
	s32 w[2][5][2] = { 0 }, c[2][5], last[2] = { 0, 0 };
	for (int i = 0; i < 10; i++) {
		s32 co, si;
		cis((u32)lsp[i] * 10430 + ((u32)lsp[i] * 97 >> 8), &co, &si);	// 2^32 / 2 pi / 2^16 = 10430.378
		c[i & 1][i >> 1] = co * 4;		// 2 cos, Q15
	}
	for (int j = 0; j <= 10; j++) {
		s32 o[2];
		for (int k = 0; k < 2; k++) {
			s32 x = j ? 0 : 1 << 20;
			for (int i = 0; i < 5; i++) {
				s32 *n = w[k][i], y = x - mul15(n[0], c[k][i]) + n[1];
				n[1] = n[0]; n[0] = x;
				x = y;
			}
			o[k] = k ? x - last[1] : x + last[0];
			last[k] = x;
		}
		a[j] = (o[0] + o[1]) >> 1;
	}
}
// The transform of 11 filter taps; returns its exponent (x = X 2^-ex)
static int tap_fft(const s32 *a, s32 *z, s32 *x)
{
	u32 m = 0, s1 = 0;
	for (int i = 0; i <= 10; i++) m |= absl(a[i]);
	int g = clz(m) - 17;	// to 15 bits
	memset(z, 0, 512 * sizeof(s32));
	for (int i = 0; i <= 10; i++) { z[i] = rsh(a[i], -g); s1 += absl(z[i]); }
	int ex = fft256(z, 46341, s1 + 1, 6);
	split(z, x, 0, 128);
	return ex + 1 - g;
}
// The sine of a small or large angle (half a turn = 2^31) to about 14 good bits, also near 0; *e is its exponent
static s32 fine_sin(s32 x, int *e)
{
	s32 v;
	if ((u32)absl(x) < 1u << 26) {	// under 0.1: x - x^3 / 6
		const s32 t = (s32)(((int64_t)x * 1686629713) >> 30);	// Q30
		const s32 t2 = mul15(t >> 13, t >> 15);				// Q17
		v = t - mul15(t, t2 >> 2) / 6;
	} else {
		s32 co;
		cis((u32)x, &co, &v);
		v <<= 16;
	}
	if (v == 0) v = 1;
	const int n = clz(absl(v)) - 1;
	*e = -n;
	return v << n >> 15;	// Q15, 0.5 to 1
}
// One bin of the filter straight from its lines. Two lines close together make A so small there that the transform's
// rounding covers it, and that bin is the loudest of the sound. As a product no digit is lost:
// A(w) e^(5.5 j w) = cos(w/2) PROD 4 sin((w+l)/2) sin((l-w)/2) over lines 0, 2, ... + j sin(w/2) PROD over lines 1, 3, ...
// Gives log2 |A|^2 (with Codec 2's 1E-6) and a vector of A's angle
static s32 fine_bin(const u32 *half, int k, s32 *z)
{
	s32 m[2], c, d;
	int e[2];
	cis((u32)k << 22, &m[0], &m[1]);
	for (int q = 0; q < 2; q++) {
		s32 v = m[q] * 2;
		int ex = 0;
		for (int i = q; i < 10; i += 2) {
			int e1, e2;
			v = mul15(v, fine_sin((s32)(half[i] + ((u32)k << 22)), &e1));
			v = mul15(v, fine_sin((s32)(half[i] - ((u32)k << 22)), &e2));
			ex += e1 + e2 + 2;
			if (v == 0) break;
			const int n = clz(absl(v)) - 17;
			v = rsh(v, -n);
			ex -= n;
		}
		m[q] = v; e[q] = v ? ex : -99;
	}
	const int top = e[0] > e[1] ? e[0] : e[1];
	const s32 r = rsh(m[0], top - e[0] + 1), i = rsh(m[1], top - e[1] + 1);	// Q14, times 2^top
	const int g = 28 - 20 - 2 * top;	// 1E-6 beside them
	const u32 pa = sq(r) + sq(i) + (g < 0 ? 0 : 1u << (g & 31));
	cis(0u - (u32)k * 11 * (1u << 22), &c, &d);
	z[0] = (r * c - i * d) >> 14;
	z[1] = (r * d + i * c) >> 14;
	return g > 29 ? -20 * 65536 : lg2(pa ? pa : 1) + ((2 * top - 28) * 65536);
}
static void synth(c2fix_dec_t *s, const model_t *m, const s32 *lsp, int16_t *pcm)
{
	c2fix_synth_t *const w = &s->work;
	s32 a[11], aw[11];
	const u32 st = m->step, half = 1u << 21;
	const int L = (256u << 22) / st;
	u32 *const lp = (u32 *)w->lp, *const pa_ = (u32 *)w->z;
	lsp_to_a(lsp, a);
	for (int i = 0; i <= 10; i++) aw[i] = a[i] >> i;	// 0.5^i
	const int ex = tap_fft(a, w->z, w->a);
	tap_fft(aw, w->z, w->w);
	// The level of each bin, as log2: |A|^-2 (|W|^2 |A|^-2)^0.2. The scales of W and A fall out in the gain
	const u32 eps = ex >= 10 ? 1 : (u32)rsh(1 << 20, 2 * ex < -10 ? -10 : 2 * ex);	// Codec 2's 1E-6
	s32 top = -0x7fffffff;
	u32 pmin = ~0u;
	s32 lgmin = 0;
	for (int k = 0; k < 256; k++) {
		s32 r = w->a[2 * k], i = w->a[2 * k + 1], r2 = w->w[2 * k], i2 = w->w[2 * k + 1];
		u32 pa = sq(r) + sq(i) + eps, pw = sq(r2) + sq(i2);
		if (pw == 0) pw = 1;
		if (pa < pmin) pmin = pa;
		pa_[k] = pa;
		s32 l = ((lg2(pw) >> 4) * 205 - (lg2(pa) >> 4) * 1229) >> 6;
		w->lp[k] = l;
		if (l > top) top = l;
	}
	if (s->rate == C2FIX_3200) {	// its lines come as near as 25 Hz: the small bins once more. pa_ is log2 |A|^2 from here
		u32 hl[10];
		pmin = 0;
		lgmin = 0x7fffffff;
		for (int i = 0; i < 10; i++) hl[i] = (u32)lsp[i] * 5215 + ((u32)lsp[i] * 97 >> 9);
		for (int k = 0; k < 256; k++) {
			s32 lp2;
			if (pa_[k] < 1u << 14) {
				lp2 = fine_bin(hl, k, &w->a[2 * k]) + ((40 - 2 * ex) * 65536);
				s32 l = w->lp[k] + (((lg2(pa_[k]) >> 4) * 1229 - (lp2 >> 4) * 1229) >> 6);
				w->lp[k] = l;
			} else {
				lp2 = lg2(pa_[k]);
			}
			if (w->lp[k] > top || k == 0) top = w->lp[k];
			if (lp2 < lgmin) lgmin = lp2;
			w->z[k] = lp2;
		}
	}
	// The level without the post filter: the sum of 2^(46 - sb) / |A|^2
	const int sb = clz(pmin);
	const s32 base = (22 << 16) - top;
	u32 before = 0, after = 0;
	if (s->rate == C2FIX_3200) {
		for (int k = 0; k < 256; k++) {
			before += pow2((22 << 16) + lgmin - w->z[k]);
			after += lp[k] = pow2(w->lp[k] + base);
		}
	} else for (int k = 0; k < 256; k++) {
		u32 d = pa_[k];
		if (sb < 16) d >>= 16 - sb;
		else if (d >> (31 - (sb - 16))) d = 0x7fffffff;
		else d <<= sb - 16;
		before += 0x40000000u / d;
		after += lp[k] = pow2(w->lp[k] + base);
	}
	// Codec 2 lifts everything under 1 kHz by 3 dB here (bass_boost). S6 does not: the lift takes away half of what lies
	// from 1 to 2 kHz, where the consonants are. The same as codec2_set_lpc_post_filter(c2, 1, 0, 0.2, 0.5)
	const s32 lg_g = lg2(before) - lg2(after) + (s->rate == C2FIX_3200 ? (18 - 2 * ex) * 65536 - lgmin : (sb - 6 - 2 * ex) << 16) + m->lg_e;
	// The harmonics' levels (log2 of amplitude^2)
	u32 sum = 0, pos = st / 2 + half;
	int k = pos >> 22;
	s32 *const la = w->la, big = -0x7fffffff;
	for (int h = 1; h <= L; h++) {
		pos += st;
		int bm = pos >> 22;
		if (bm > 256) bm = 256;
		u32 e = 0;
		for (; k < bm; k++) e += lp[k];
		if (h == 1 && st < 40265318u) e = (e >> 10) + (e >> 15);	// 0.032^2: under 150 Hz
		sum += e >> 2;
		la[h] = e ? lg2(e) + lg_g : -(60 << 16);
		if (la[h] > big) big = la[h];
	}
	// Post filter: weak harmonics of a voiced frame get a drawn phase
	s32 db = mul15((sum ? lg2(sum) : 0) + (2 << 16) + lg_g - lg2(L), 49321) << 1;
	s32 *const ph = w->ph;
	s->ex_phase += st * 160;
	for (int h = 1; h <= L; h++) {
		if (m->voiced) ph[h] = s->ex_phase * h;
		else ph[h] = (((s->rnd = s->rnd * 1103515245u + 12345u) >> 16) & 32767) * 131076u;
	}
	if (db < 40 << 16 && !m->voiced) s->bg += mul15(db - s->bg, 3277);
	const s32 th = m->voiced ? mul15(s->bg + (6 << 16), 10885) : -0x7fffffff;
	// The spectrum: level x the filter's phase x the excitation's phase, on a common scale of 2^-n
	const int n = ((big >> 1) + 3277 + 65536) >> 16;
	s32 *const sp = w->w;
	memset(sp, 0, 514 * sizeof(s32));
	pos = half;
	for (int h = 1; h <= L; h++) {
		s32 co, si, x, y, f = (la[h] >> 1) + ((13 - n) << 16);
		pos += st;
		int b = pos >> 22;
		if (la[h] < th) {
			cis((((s->rnd = s->rnd * 1103515245u + 12345u) >> 16) & 32767) * 131076u, &co, &si);
			x = co; y = si;
			f -= 14 << 16;
		} else {
			s32 r = w->a[2 * b], i = -w->a[2 * b + 1];
			cis(ph[h], &co, &si);
			x = (r * co - i * si) >> 14;
			y = (i * co + r * si) >> 14;
			f -= lg2(sq(r) + sq(i) + 1) >> 1;
		}
		if (b > 255) b = 255;
		s32 mant = ex2(f) >> 13;
		int sh = 13 - (f >> 16);
		if (sh > 31) sh = 31;
		if (sh < 1) sh = 1;
		sp[2 * b] = (x * mant + (1 << (sh - 1))) >> sh;
		sp[2 * b + 1] = (y * mant + (1 << (sh - 1))) >> sh;
	}
	// Back to sound: 512 real samples from 256 complex points
	s32 *z = w->z;
	u32 s1 = 0;
	z[0] = z[1] = 0;
	for (k = 1; k <= 128; k++) {
		const s32 *p = sp + 2 * k, *q = sp + 512 - 2 * k;
		if ((p[0] | p[1] | q[0] | q[1]) == 0) {
			z[2 * k] = z[2 * k + 1] = z[512 - 2 * k] = z[513 - 2 * k] = 0;
			continue;
		}
		s32 er = p[0] + q[0], ei = p[1] - q[1], dr = p[0] - q[0], di = p[1] + q[1], c = tcos[k], j = SIN(k);
		s32 tr = (dr * c - di * j + 8192) >> 14, ti = (dr * j + di * c + 8192) >> 14;
		z[2 * k] = er - ti; z[2 * k + 1] = -ei - tr;
		z[512 - 2 * k] = er + ti; z[513 - 2 * k] = ei - tr;
		s1 += absl(er) + absl(ei) + absl(tr) + absl(ti);
	}
	const int up = fft256(z, 32000, 2 * s1 + 1, 256) + n - 13 + 4 - 6;
#define SW(i) ((i) & 1 ? -z[2 * trev[(i) >> 1] + 1] : z[2 * trev[(i) >> 1]])
	s32 *const y = w->y, max = 0;
	for (int i = 0; i < 80; i++) {
		int t = (433 + i) & 511;
		s32 v = SW(t);
		y[i] = (i < 79 ? s->ola[i] : 0) + rshs(mul15(v * i, 26214), -up);
		if (y[i] > max) max = y[i];
		v = SW(i + 1);
		s->ola[i] = rshs(mul15(v * (80 - i), 26214), -up);
	}
	s32 gain = 0;
	if (max > 30000 * 16) {	// too loud: down by the square of the excess
		const int down = max >> 24 ? 8 - clz(max) : 0;	// divq() takes 24 bits (only damaged frames are louder)
		gain = divq((30000 * 16) >> down, max >> down, 16) >> 1;	// Q15
	}
	for (int i = 0; i < 80; i++) {
		s32 v = y[i];
		if (gain) v = mul15(mul15(v, gain), gain);
		v = v < 0 ? -(-v >> 4) : v >> 4;
		pcm[i] = v > 32767 ? 32767 : v < -32767 ? -32767 : v;
	}
}
void c2fix_dec_init(c2fix_dec_t *s, int rate)
{
	memset(s, 0, sizeof *s);
	s->rate = rate;
	for (int i = 0; i < 10; i++) s->lsp[i] = i * PI16 / 11;
	s->step = STEP_MIN;
	s->rnd = 1;
}
void c2fix_decode(c2fix_dec_t *s, int16_t *pcm, const uint8_t *bits)
{
	const s32 HZ50 = 2574, HZ100 = 5147;	// 50 and 100 Hz in Q16 radians
	model_t m[4], last = { s->step, s->voiced, s->lg_e };
	const int n = C2FIX_FRAME_SAMPLES(s->rate) / 80;
	int at = 0, ix[3];
	s32 l[10], cur[10];
	for (int k = 0; k < n; k++) {
		m[k].voiced = get(bits, &at, 1);
		if (!(k & 1)) continue;
		if (s->rate == C2FIX_1600 || s->rate == C2FIX_3200) {
			const int wo = get(bits, &at, 7);
			get_wo_e(&m[k], wo, get(bits, &at, 5));
		} else {
			get_woe(s, &m[k], get(bits, &at, 8));
		}
	}
	if (s->rate == C2FIX_1200) {
		for (int i = 0; i < 3; i++) ix[i] = get(bits, &at, 9);
		for (int i = 0; i < 5; i++) {
			l[2 * i] = (cb1[10 * ix[0] + 2 * i] << 2) + cb2[5 * ix[1] + i];
			l[2 * i + 1] = (cb1[10 * ix[0] + 2 * i + 1] << 2) + cb3[5 * ix[2] + i];
		}
	} else if (s->rate == C2FIX_3200) {
		s32 hz = 0;	// ten times 1000 Hz is the most
		for (int i = 0; i < 10; i++) {
			hz += tlspd[32 * i + get(bits, &at, 5)];
			l[i] = (hz * 52707 + 512) >> 10;
		}
	} else {
		const uint16_t *cb = tlsp;
		for (int i = 0; i < 10; cb += 1 << lsp_bits[i], i++)
			l[i] = (cb[get(bits, &at, lsp_bits[i])] * 52707 + 512) >> 10;	// Hz to Q16 radians
	}
	if (s->rate != C2FIX_3200) {	// 3200's lines are in order by themselves, and Codec 2 leaves them as they are
		for (int i = 1; i < 10; i++)
			if (l[i] < l[i - 1]) {
				s32 t = l[i - 1];
				l[i - 1] = l[i] - 6554;
				l[i] = t + 6554;
				i = 1;
			}
		for (int i = 1; i < 10; i++) {
			s32 d = i < 4 ? HZ50 : HZ100;
			if (l[i] - l[i - 1] < d) l[i] = l[i - 1] + d;
		}
	}
	between(&m[0], &last, &m[1]);
	if (n == 4) between(&m[2], &m[1], &m[3]);
	for (int k = 0; k < n; k++) {
		const int q = (k + 1) * (4 / n);	// quarters of the way to this frame's lines
		for (int i = 0; i < 10; i++) cur[i] = (s->lsp[i] * (4 - q) + l[i] * q + 2) >> 2;
		synth(s, &m[k], cur, pcm + 80 * k);
	}
	memcpy(s->lsp, l, sizeof l);
	s->step = m[n - 1].step; s->voiced = m[n - 1].voiced; s->lg_e = m[n - 1].lg_e;
}
