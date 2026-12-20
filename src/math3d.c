#include "math3d.h"

void set_identity(mat43_t *mat)
{
    mat->m11 = 65536;
    mat->m12 = 0;
    mat->m13 = 0;
    mat->m21 = 0;
    mat->m22 = 65536;
    mat->m23 = 0;
    mat->m31 = 0;
    mat->m32 = 0;
    mat->m33 = 65536;
    mat->tx = 0;
    mat->ty = 0;
    mat->tz = 0;
}

void euler_to_mat(mat43_t *mat, int pitch, int heading, int roll)
{
    fix sh, ch, sp, cp, sb, cb;
    sh = fixsin(heading);
    ch = fixcos(heading);
    sp = fixsin(pitch);
    cp = fixcos(pitch);
    sb = fixsin(roll);
    cb = fixcos(roll);

    mat->m11 = fixmult(ch, cb) + fixmult(fixmult(sh, sp), sb);
    mat->m12 = fixmult(-ch, sb) + fixmult(fixmult(sh, sp), cb);
    mat->m13 = fixmult(sh, cp);

    mat->m21 = fixmult(sb, cp);
    mat->m22 = fixmult(cb, cp);
    mat->m23 = -sp;

    mat->m31 = fixmult(-sh, cb) + fixmult(fixmult(ch, sp), sb);
    mat->m32 = fixmult(sb, sh) + fixmult(fixmult(ch, sp), cb);
    mat->m33 = fixmult(ch, cp);

}

/* Exact floor(sqrt(n)); extracting two input bits per step avoids the
 * software divides in Newton iteration. GCC folds this single-use helper
 * into normalize; only shifts, adds and conditional subtracts remain. */
static unsigned int integer_sqrt(unsigned int n)
{
    unsigned int root;
    unsigned int bit;
    unsigned int trial;

    root = 0;
    bit = 1u << 30;
    while (bit > n)
        bit >>= 2;
    while (bit != 0)
    {
        trial = root + bit;
        if (n >= trial)
        {
            n -= trial;
            root = (root >> 1) + bit;
        }
        else
            root >>= 1;
        bit >>= 2;
    }
    return root;
}

void normalize(v3d_t *v)
{
    /* All-integer normalize: avoids FP emulator traps on ARM2/3.
     * Compute squared length in 16.16 fixed-point. */
    fix sq = fixmult(v->x, v->x) + fixmult(v->y, v->y) + fixmult(v->z, v->z);
    unsigned int x, idx, shift;
    fix inv_len;

    if (sq <= 0)
        return;

    /* Preserve the old integer root exactly: length in 8.8 fixed point. */
    x = integer_sqrt((unsigned int)sq);

    /* x = length * 256 (8.8 representation).
     * Normalize with reciprocal LUT to avoid per-component divides.
     * For large x, downscale the lookup index and compensate by shifting. */
    if (x == 0)
        return;
    idx = x;
    shift = 0;
    while (idx >= ONEOVERTABLE_SIZE)
    {
        idx >>= 1;
        ++shift;
    }

    inv_len = one_over_table[idx];
    v->x = (fix)(((v->x >> 8) * inv_len) >> shift);
    v->y = (fix)(((v->y >> 8) * inv_len) >> shift);
    v->z = (fix)(((v->z >> 8) * inv_len) >> shift);

}

void mult_mat_mat(mat43_t *dest, mat43_t *a, mat43_t *b)
{
    mat43_t tmp;
    tmp.m11 = fixmult(a->m11, b->m11) + fixmult(a->m12, b->m21) + fixmult(a->m13, b->m31);
    tmp.m12 = fixmult(a->m11, b->m12) + fixmult(a->m12, b->m22) + fixmult(a->m13, b->m32);
    tmp.m13 = fixmult(a->m11, b->m13) + fixmult(a->m12, b->m23) + fixmult(a->m13, b->m33);

    tmp.m21 = fixmult(a->m21, b->m11) + fixmult(a->m22, b->m21) + fixmult(a->m23, b->m31);
    tmp.m22 = fixmult(a->m21, b->m12) + fixmult(a->m22, b->m22) + fixmult(a->m23, b->m32);
    tmp.m23 = fixmult(a->m21, b->m13) + fixmult(a->m22, b->m23) + fixmult(a->m23, b->m33);

    tmp.m31 = fixmult(a->m31, b->m11) + fixmult(a->m32, b->m21) + fixmult(a->m33, b->m31);
    tmp.m32 = fixmult(a->m31, b->m12) + fixmult(a->m32, b->m22) + fixmult(a->m33, b->m32);
    tmp.m33 = fixmult(a->m31, b->m13) + fixmult(a->m32, b->m23) + fixmult(a->m33, b->m33);

    /* Translation (column-vector convention: dest_t = A_rot * B_t + A_t) */
    tmp.tx = fixmult(a->m11, b->tx) + fixmult(a->m12, b->ty) + fixmult(a->m13, b->tz) + a->tx;
    tmp.ty = fixmult(a->m21, b->tx) + fixmult(a->m22, b->ty) + fixmult(a->m23, b->tz) + a->ty;
    tmp.tz = fixmult(a->m31, b->tx) + fixmult(a->m32, b->ty) + fixmult(a->m33, b->tz) + a->tz;

    *dest = tmp;
}
