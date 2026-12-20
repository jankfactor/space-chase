#ifndef MATH3D_H
#define MATH3D_H

#define RAND_RANGE(x) (rand()%(((x) << 1) + 1) - (x))

/* Signed 32-bit fixed-point: 15 bits integer (1 sign) + 16 bits fraction */
typedef signed int fix;

/* Fixed point utilities */
#define int2fix(x) ((x) << 16)
#define float2fix(a) (fix)((a) * 65536.f)
#define fixmult(a, b) (fix)(((a) >> 8) * ((b) >> 8))

#ifndef min
#define min(x, y) ((x) < (y) ? (x) : (y))
#endif /* min */

#ifndef max
#define max(x, y) ((x) > (y) ? (x) : (y))
#endif /* max */

#ifndef clamp
#define clamp(x, min, max) ((x) < (min) ? (min) : ((x) > (max) ? (max) : (x)))
#endif /* clamp */

/* SIN/COS lookups */
#define SINETABLE_SIZE 1024
#define _SINETABLE_SIZE 1023
#define fixsin(a) sine_table[(a) & _SINETABLE_SIZE]
#define fixcos(a) sine_table[((a) + 256) & _SINETABLE_SIZE]

/* Reciprocal table e.g., 1/a */
#define ONEOVERTABLE_SIZE 1024
extern fix one_over_table[ONEOVERTABLE_SIZE];
extern fix sine_table[SINETABLE_SIZE];

/* Divide-free a / z for positive z via one_over_table.
 * Call fix_recip_shifted once per z to get the 16.16 reciprocal and its
 * compensation shift, then apply RECIP_DIV per dividend. Requires
 * z >= RECIP_Z_MIN so the reciprocal stays <= 256 and the intermediate
 * multiply cannot overflow 32 bits for |a| < 2^27. Callers must keep the
 * exact divide for smaller z (object closer than 1 world unit; rare). */
#define RECIP_Z_MIN 256
#define RECIP_DIV(a, recip, shift) ((((a) >> 4) * (recip)) >> (shift))

static inline __attribute__((always_inline)) fix fix_recip_shifted(int z, int *shift_out)
{
    int idx = z;
    int shift = 12;
    while (idx >= ONEOVERTABLE_SIZE)
    {
        idx >>= 1;
        ++shift;
    }
    *shift_out = shift;
    return one_over_table[idx];
}

/* Edge list buffers */
#define EDGELIST_SIZE 256

/* General utilities */
#define orient2dint(a, b, c) (((b).x - (a).x) * ((c).y - (a).y)) - (((b).y - (a).y) * ((c).x - (a).x))

typedef struct v3d
{
    fix x;
    fix y;
    fix z;
} v3d_t;

typedef struct tri
{
    unsigned short a, b, c, d;
    v3d_t normal;
    fix depth;
    void *next;
} tri_t;

/* Planar convex quad, same handedness as tri_t. 32 bytes so asm addresses
 * records with LSL #5. d (mat<<7 | light) is the low half of word 2; pad
 * keeps the high half zero. */
typedef struct quad
{
    unsigned short a, b, c, e;
    unsigned short d, pad;
    v3d_t normal;
    fix depth;
    void *next;
} quad_t;

typedef struct mat43
{
    fix m11, m12, m13;
    fix m21, m22, m23;
    fix m31, m32, m33;
    fix tx, ty, tz;
} mat43_t;

void set_identity(mat43_t *mat);
void mult_mat_mat(mat43_t *dest, mat43_t *a, mat43_t *b);

static inline __attribute__((always_inline)) void mult_v3d_mat(v3d_t *v, v3d_t *dest, mat43_t *mat)
{
    dest->x = fixmult(v->x, mat->m11) + fixmult(v->y, mat->m12) + fixmult(v->z, mat->m13) + mat->tx;
    dest->y = fixmult(v->x, mat->m21) + fixmult(v->y, mat->m22) + fixmult(v->z, mat->m23) + mat->ty;
    dest->z = fixmult(v->x, mat->m31) + fixmult(v->y, mat->m32) + fixmult(v->z, mat->m33) + mat->tz;
}

void euler_to_mat(mat43_t *mat, int pitch, int heading, int roll);
void normalize(v3d_t *v);

static inline __attribute__((always_inline)) fix dot_product(const v3d_t *v1, const v3d_t *v2)
{
    return fixmult(v1->x, v2->x) + fixmult(v1->y, v2->y) + fixmult(v1->z, v2->z);
}

static inline __attribute__((always_inline)) v3d_t cross_product_v3d(const v3d_t *a, const v3d_t *b)
{
    v3d_t result;
    result.x = fixmult(a->y, b->z) - fixmult(a->z, b->y);
    result.y = fixmult(a->z, b->x) - fixmult(a->x, b->z);
    result.z = fixmult(a->x, b->y) - fixmult(a->y, b->x);
    return result;
}

#endif /* MATH3D_H */
