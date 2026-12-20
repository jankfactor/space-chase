#include <stddef.h>
#include "lines.h"
#include "asmdefs.h"
#include "render.h"

/* Exceptional clipping path only: exact floor(a*n/d), with n <= d.
 * Separate double/add carry steps avoid a 64-bit multiply and software divide.
 * The partial quotient never exceeds a; unsigned wrap is intentional. */
static unsigned int clip_muldiv(unsigned int a, unsigned int n,
                                unsigned int d)
{
    unsigned int q, r, bit, old;
    if (n == d) return a;
    if (!n || !a) return 0;
    q = r = 0;
    bit = 0x80000000u;
    while (!(a & bit)) bit >>= 1;
    do {
        q <<= 1;
        old = r;
        r += r;
        if (r < old || r >= d) { r -= d; ++q; }
        if (a & bit) {
            old = r;
            r += n;
            if (r < old || r >= d) { r -= d; ++q; }
        }
        bit >>= 1;
    } while (bit);
    return q;
}

static int clip_interpolate(int a, int b, unsigned int n, unsigned int d)
{
    unsigned int delta;
    if (b >= a) {
        delta = (unsigned int)b - (unsigned int)a;
        return (int)((unsigned int)a + clip_muldiv(delta, n, d));
    }
    delta = (unsigned int)a - (unsigned int)b;
    return (int)((unsigned int)a - clip_muldiv(delta, n, d));
}

static unsigned int clip_distance(int a, int b)
{
    return a >= b ? (unsigned int)a - (unsigned int)b :
                    (unsigned int)b - (unsigned int)a;
}

static unsigned int line_outcode(int x, int y)
{
    unsigned int code;
    code = 0;
    if (x < PLAYFIELD_X0) code |= 1;
    else if (x > PLAYFIELD_RIGHT) code |= 2;
    if (y < 0) code |= 4;
    else if (y >= SCREEN_H) code |= 8;
    return code;
}

/* Integer endpoint clipping; small differences from cropped Bresenham are
 * accepted. Every intersection fixes one outside coordinate exactly. */
int clip_line(int *xy)
{
    unsigned int a, b, code;
    int x, y, boundary, endpoint;
    a = line_outcode(xy[0], xy[1]);
    b = line_outcode(xy[2], xy[3]);
    for (;;) {
        if (!(a | b)) return 1;
        if (a & b) return 0;
        code = a ? a : b;
        endpoint = a ? 0 : 2;
        if (code & 12) {
            boundary = code & 4 ? 0 : SCREEN_H - 1;
            x = clip_interpolate(xy[0], xy[2],
                clip_distance(boundary, xy[1]), clip_distance(xy[3], xy[1]));
            y = boundary;
        } else {
            boundary = code & 1 ? PLAYFIELD_X0 : PLAYFIELD_RIGHT;
            y = clip_interpolate(xy[1], xy[3],
                clip_distance(boundary, xy[0]), clip_distance(xy[2], xy[0]));
            x = boundary;
        }
        xy[endpoint] = x;
        xy[endpoint + 1] = y;
        if (endpoint) b = line_outcode(x, y);
        else a = line_outcode(x, y);
    }
}

/* Only crossing segments need original view-space coordinates. Ordinary
 * segments use the existing batch projection without extra vertex storage. */
static void line_near_endpoint(const v3d_t *a, const v3d_t *b,
                               const mat43_t *m, int *xy)
{
    v3d_t va, vb;
    unsigned int n, d;
    va.x = fixmult(a->x, m->m11) + fixmult(a->y, m->m12) + fixmult(a->z, m->m13) + m->tx;
    va.y = fixmult(a->x, m->m21) + fixmult(a->y, m->m22) + fixmult(a->z, m->m23) + m->ty;
    va.z = fixmult(a->x, m->m31) + fixmult(a->y, m->m32) + fixmult(a->z, m->m33) + m->tz;
    vb.x = fixmult(b->x, m->m11) + fixmult(b->y, m->m12) + fixmult(b->z, m->m13) + m->tx;
    vb.y = fixmult(b->x, m->m21) + fixmult(b->y, m->m22) + fixmult(b->z, m->m23) + m->ty;
    vb.z = fixmult(b->x, m->m31) + fixmult(b->y, m->m32) + fixmult(b->z, m->m33) + m->tz;
    n = clip_distance(256, va.z);
    d = clip_distance(vb.z, va.z);
    va.x = clip_interpolate(va.x, vb.x, n, d);
    va.y = clip_interpolate(va.y, vb.y, n, d);
    va.z = 256;
    project_vertex((int)&va);
    xy[0] = va.x;
    xy[1] = va.y;
}

static void render_segment(const mesh_asset_t *asset, const v3d_t *projected,
                           const mat43_t *matrix, const mesh_line_t *line)
{
    const v3d_t *a, *b;
    int xy[4];
    a = &projected[line->a];
    b = &projected[line->b];
    if (a->z <= 0 && b->z <= 0) return;
    xy[0] = a->x; xy[1] = a->y;
    xy[2] = b->x; xy[3] = b->y;
    if (a->z <= 0)
        line_near_endpoint(&asset->verts[line->a], &asset->verts[line->b], matrix, xy);
    else if (b->z <= 0)
        line_near_endpoint(&asset->verts[line->b], &asset->verts[line->a], matrix, xy + 2);
    if (clip_line(xy)) draw_line_unclipped(xy, line->colour);
}

void render_mesh_lines(const mesh_asset_t *asset, const v3d_t *projected,
                       const mat43_t *matrix, const mesh_part_t *part)
{
    const mesh_line_t *line;
    unsigned int count;
    line = asset->lines;
    count = asset->line_count;
    if (part) {
        line += part->first_line;
        count = part->line_count;
    }
    for (; count; --count, ++line)
        render_segment(asset, projected, matrix, line);
}

/* Only the mixed painter uses these lists. Index+1 keeps zero as empty,
 * including the 256th line; every used bucket is drained before returning. */
static unsigned short line_heads[MAXDEPTH] = {0};
static unsigned short line_next[MESH_MAX_LINES] = {0};
extern tri_t *g_render_queue[MAXDEPTH];

/* Exact wrapping orient2d, as queue_faces and queue_quads compute it. */
static int orient_positive(const v3d_t *a, const v3d_t *b, const v3d_t *c)
{
    unsigned int cross = ((unsigned int)b->x - (unsigned int)a->x) *
                         ((unsigned int)c->y - (unsigned int)a->y) -
                         ((unsigned int)b->y - (unsigned int)a->y) *
                         ((unsigned int)c->x - (unsigned int)a->x);
    return (int)cross > 0;
}

/* Nonzero when the opposite-wound partner of owner edge vi->vj is visible and
 * painted after the owner, so the partner draws the shared edge. Recomputes
 * the partner's queue_faces/queue_quads bucket and facing exactly: orient2d
 * is cyclic, and the partner cycle is vj, vi, c(, d). Bucket first: only a
 * later partner needs multiplies. Called only for enabled shared edges,
 * never per face. */
static int partner_draws(const v3d_t *vi, const v3d_t *vj, unsigned int p,
                         int owner_depth, const v3d_t *projected)
{
    const v3d_t *c, *d;
    int depth;
    if (p & FACE_LINE_UNSHARED) return 0;
    c = &projected[p & FACE_LINE_VERTEX];
    if (c->z <= 0) return 0;
    if (p & FACE_LINE_PARTNER_QUAD) {
        d = &projected[(p >> FACE_LINE_PARTNER_D) & FACE_LINE_VERTEX];
        if (d->z <= 0) return 0;
        depth = ((vi->z + vj->z + c->z + d->z) * 3) >> 10;
    } else {
        d = NULL;
        depth = (vi->z + vj->z + c->z) >> 8;
    }
    if (depth > MAXDEPTH - 1) depth = MAXDEPTH - 1;
    if (depth > owner_depth || (depth == owner_depth && (p & FACE_LINE_TIE)))
        return 0;
    if (!d) return orient_positive(vj, vi, c);
    /* queue_quads: either half of the partner's a-c split. */
    if (p & FACE_LINE_PARTNER_ODD)
        return orient_positive(vi, c, d) || orient_positive(vi, d, vj);
    return orient_positive(vj, vi, c) || orient_positive(vj, c, d);
}

static void mixed_triangle(const mesh_asset_t *asset, const tri_t *face,
                           const v3d_t *projected, int needs_clip)
{
    v3d_t v[3];
    const unsigned int *entry;
    unsigned int index, edges, mask, lo, hi, p;
    int xy[4], i, j, x0, x1, y0, y1;
    v[0] = projected[face->a];
    v[1] = projected[face->b];
    v[2] = projected[face->c];
    if (needs_clip) {
        x0 = min(v[0].x, min(v[1].x, v[2].x));
        x1 = max(v[0].x, max(v[1].x, v[2].x));
        y0 = min(v[0].y, min(v[1].y, v[2].y));
        y1 = max(v[0].y, max(v[1].y, v[2].y));
        /* Edge endpoints are face vertices: an on-screen face needs no
         * per-edge clip_line call either. */
        needs_clip = !(x0 >= PLAYFIELD_X0 && x1 < PLAYFIELD_RIGHT_EXCL &&
                       y0 >= 0 && y1 < SCREEN_H);
        if (!needs_clip && x1 - x0 < 128 && y1 - y0 < 128)
            fill_triangle((int)v, face->d);
        else
            fill_edge_lists((int)v, face->d);
    } else {
        fill_triangle((int)v, face->d);
    }
    if (!asset->face_lines) return;
    /* tri_t is seven words on ARM. Exact /7 via its modular inverse avoids
     * a software divide per visible face; input is always a multiple of 7.
     * Records are three words: index * 3 by shift and add. */
    index = ((unsigned int)((const unsigned char *)face -
                            (const unsigned char *)asset->faces) >> 2) * 0xb6db6db7u;
    entry = asset->face_lines + index + (index << 1);
    edges = entry[0];
    mask = edges & 7;
    if (!mask) return;
    /* lo:hi shifts one partner halfword out per edge. */
    lo = entry[1];
    hi = entry[2];
    edges >>= 8;
    for (i = 0; mask; ++i, mask >>= 1, edges >>= 8) {
        p = lo & 0xFFFF;
        lo = (lo >> 16) | (hi << 16);
        hi >>= 16;
        if (!(mask & 1)) continue;
        j = i == 2 ? 0 : i + 1;
        /* A shared edge is drawn once, after whichever visible owner is
         * painted later; drawing it with the earlier owner would be fully
         * overdrawn. No mutable face state or extra pass is needed. */
        if (partner_draws(&v[i], &v[j], p, face->depth, projected)) continue;
        xy[0] = v[i].x; xy[1] = v[i].y;
        xy[2] = v[j].x; xy[3] = v[j].y;
        if (!needs_clip || clip_line(xy)) draw_line_unclipped(xy, edges & 255);
    }
}

/* mixed_triangle for a quad: same fill dispatch over four vertices, then up
 * to four attached edges. quad_t is 32 bytes, so the index is a shift. */
static void mixed_quad(const mesh_asset_t *asset, const quad_t *quad,
                       const v3d_t *projected, int needs_clip)
{
    v3d_t v[4];
    const unsigned int *entry;
    unsigned int edges, mask, lo, hi, p;
    int xy[4], i, j, x0, x1, y0, y1;
    v[0] = projected[quad->a];
    v[1] = projected[quad->b];
    v[2] = projected[quad->c];
    v[3] = projected[quad->e];
    if (needs_clip) {
        x0 = min(min(v[0].x, v[1].x), min(v[2].x, v[3].x));
        x1 = max(max(v[0].x, v[1].x), max(v[2].x, v[3].x));
        y0 = min(min(v[0].y, v[1].y), min(v[2].y, v[3].y));
        y1 = max(max(v[0].y, v[1].y), max(v[2].y, v[3].y));
        needs_clip = !(x0 >= PLAYFIELD_X0 && x1 < PLAYFIELD_RIGHT_EXCL &&
                       y0 >= 0 && y1 < SCREEN_H);
        if (!needs_clip && x1 - x0 < 128 && y1 - y0 < 128)
            fill_quad((int)v, quad->d);
        else
            fill_quad_edge_lists((int)v, quad->d);
    } else {
        fill_quad((int)v, quad->d);
    }
    if (!asset->quad_lines) return;
    entry = asset->quad_lines + ((unsigned int)(quad - asset->quads) << 2);
    edges = entry[0];
    mask = edges & 15;
    if (!mask) return;
    lo = entry[1];
    hi = entry[2];
    /* Colours 0..2 sit in bytes 1..3; word 3 supplies colour 3. */
    edges = (edges >> 8) | (entry[3] << 24);
    for (i = 0; mask; ++i, mask >>= 1, edges >>= 8) {
        p = lo & 0xFFFF;
        lo = (lo >> 16) | (hi << 16);
        hi >>= 16;
        if (!(mask & 1)) continue;
        j = (i + 1) & 3;
        if (partner_draws(&v[i], &v[j], p, quad->depth, projected)) continue;
        xy[0] = v[i].x; xy[1] = v[i].y;
        xy[2] = v[j].x; xy[3] = v[j].y;
        if (!needs_clip || clip_line(xy)) draw_line_unclipped(xy, edges & 255);
    }
}

/* Separate mixed path keeps all per-face edge work out of polygon-only draws.
 * Attached edges follow each visible owner; nearer polygons can cover them.
 * A shared edge is drawn once, by its later-painted visible owner, without
 * another face-visibility pass or per-face scratch state (partner_draws).
 * Loose lines use midpoint depth. */
void render_mixed_mesh(const mesh_asset_t *asset, const v3d_t *projected,
                       const mat43_t *model, const mat43_t *view,
                       const mesh_part_t *part, int needs_clip)
{
    tri_t *face;
    quad_t *quad;
    const mesh_line_t *line;
    unsigned int first, count, i, id;
    int range, low, high, depth, a, b;
    first = part ? part->first_face : 0;
    count = part ? part->face_count : asset->face_count;
    range = queue_faces(asset->faces + first, count, projected, model);
    low = range & 65535;
    high = range >> 16;
    count = part ? part->quad_count : asset->quad_count;
    if (count) {
        first = part ? part->first_quad : 0;
        range = queue_quads(asset->quads + first, count, projected, model);
        if ((range & 65535) < low) low = range & 65535;
        if ((range >> 16) > high) high = range >> 16;
    }
    first = part ? part->first_line : 0;
    count = part ? part->line_count : asset->line_count;
    /* Reverse insertion retains file order for loose lines in the same bucket. */
    for (i = count; i; --i) {
        id = first + i - 1;
        line = &asset->lines[id];
        a = projected[line->a].z;
        b = projected[line->b].z;
        if (a <= 0 && b <= 0) continue;
        if (a <= 0) a = 1;
        if (b <= 0) b = 1;
        /* Match triangle depth=(z0+z1+z2)>>8; z is already 8.8. */
        depth = ((a + b) * 3) >> 9;
        if (depth >= MAXDEPTH) depth = MAXDEPTH - 1;
        if (depth < low) low = depth;
        if (depth > high) high = depth;
        line_next[id] = line_heads[depth];
        line_heads[depth] = (unsigned short)(id + 1);
    }
    for (depth = high; depth >= low; --depth) {
        id = line_heads[depth];
        line_heads[depth] = 0;
        while (id) {
            --id;
            render_segment(asset, projected, view, &asset->lines[id]);
            id = line_next[id];
        }
        face = g_render_queue[depth];
        while (face) {
            mixed_triangle(asset, face, projected, needs_clip);
            face = (tri_t *)face->next;
        }
        g_render_queue[depth] = NULL;
        /* Quads after triangles, matching render_face_range. */
        quad = g_quad_queue[depth];
        while (quad) {
            mixed_quad(asset, quad, projected, needs_clip);
            quad = (quad_t *)quad->next;
        }
        g_quad_queue[depth] = NULL;
    }
}
