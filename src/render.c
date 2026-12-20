#include <kernel.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "asmdefs.h"
#include "math3d.h"
#include "meshes.h"
#include "lines.h"
#include "palette.h"
#include "render.h"
#include "utils.h"

/* Written by queue_faces (asm). Zero-initialised so it is a plain .bss
 * definition rather than a COMMON symbol, which the ELF test loader skips. */
tri_t *g_render_queue[MAXDEPTH] = {0};
/* Written by queue_quads (asm); each bucket drains after its triangles. */
quad_t *g_quad_queue[MAXDEPTH] = {0};
static tri_t *queue_ptr = NULL;
int edge_list[EDGELIST_SIZE];
int g_flash = 0;

static v3d_t g_verts_scratch[MESH_MAX_VERTS];

/* Projected bounding radius (pixels) at or below which a ship is drawn as a
 * radius-1 disc, or as its low-poly stand-in. At 16 px the ship swaps at 189
 * units, inside the usual chase range, and a full-mesh face is still under
 * 4 px: a whole fill setup for almost no pixels. */
#define LOD_DOT_RADIUS 3
#define LOD_MESH_RADIUS 16

/* ------------------------------------------------------------------ */
/* Elite STARS1-style screen-space starfield.                         */
/*                                                                    */
/* Each star is a 2D screen offset from the playfield centre plus a   */
/* depth z that decrements every frame. The outward "perspective      */
/* expansion" factor q = speed/z is computed using the existing       */
/* one_over_table reciprocal LUT (so no per-star divide). z shrinking */
/* over time makes q grow, which is what produces Elite's accelerating*/
/* streak as a star approaches.                                       */
/*                                                                    */
/* Per-star inner-loop cost: ~5 small MULs, no divides, no matrix     */
/* multiply, no perspective divide. About one order of magnitude      */
/* cheaper than the old asm path.                                     */
/* ------------------------------------------------------------------ */

#define NUM_STARS 16

#define STAR_FP_BITS 4           /* 8.4 sub-pixel storage */
#define STAR_Z_MAX 1023          /* must index one_over_table[1024] */
#define STAR_Z_MIN 16            /* below this -> respawn */
#define STAR_Z_RESPAWN_LO 768    /* fresh-star z range = [768..1023] */
#define STAR_Z_RESPAWN_MASK 0xFF /* 256 values added to LO */

#define STAR_Q_SHIFT 16    /* one_over_table is 16.16 */
#define STAR_ROLL_SHIFT 11 /* (y * roll_step) >> 11  */
#define STAR_PITCH_SHIFT 1 /* y += pitch_rate << 1   */

#define STAR_BRIGHT_BITS 3                        /* 16-entry brightness LUT */
#define STAR_BRIGHT_SHIFT (10 - STAR_BRIGHT_BITS) /* z >> 6 -> 0..15 */

static short g_star_x[NUM_STARS];          /* 8.4 fixed, centred on 0 */
static short g_star_y[NUM_STARS];          /* 8.4 fixed, centred on 0 */
static unsigned short g_star_z[NUM_STARS]; /* [STAR_Z_MIN..STAR_Z_MAX] */

/* Near (small z) = bright; far (large z) = dimmer. Sequential palette
 * entries near 255 are typically all near-white in this game's palette. */
static const unsigned char g_star_brightness_lut[1 << STAR_BRIGHT_BITS] = {
    251, 250, 249, 248, 207, 206, 205, 204,
};

static void respawn_star(int i)
{
  int r = rand();
  int ang = r & 0x3FF;                  /* 0..1023 = 0..2pi */
  int radius = ((r >> 10) & 0x7F) + 16; /* 32..159 sub-pixels (2..10 px) */
  int c_fix = sine_table[(ang + 256) & _SINETABLE_SIZE];
  int s_fix = sine_table[ang];

  /* sine_table is 16.16 fix (1.0 = 65536); >> 12 gives an 8.4 offset. */
  g_star_x[i] = (short)((c_fix * radius) >> 12);
  g_star_y[i] = (short)((s_fix * radius) >> 12);
  g_star_z[i] =
      (unsigned short)(STAR_Z_RESPAWN_LO + ((r >> 17) & STAR_Z_RESPAWN_MASK));
}

void setup_render(void)
{
  int i;
  int z_step;

  memset(g_render_queue, 0, MAXDEPTH * sizeof(tri_t *));
  memset(g_quad_queue, 0, MAXDEPTH * sizeof(quad_t *));

  /* Stagger initial z values so stars don't all expire on the same frame. */
  z_step = (STAR_Z_MAX - STAR_Z_MIN) / NUM_STARS;
  for (i = 0; i < NUM_STARS; ++i)
  {
    respawn_star(i);
    g_star_z[i] = (unsigned short)(STAR_Z_MIN + i * z_step);
  }
}

/* Elite-style starfield: stars react to steering (roll, pitch) and to
 * forward thrust entirely in screen space. No view matrix, no perspective
 * divide. See the comment block above NUM_STARS for the algorithm. */
void render_starfield(int roll_step, int pitch_step, int speed_step,
                      unsigned char *ptr)
{
  int i;
  int x, y, z;
  int q;
  int ux, uy;
  int z_decrement;
  int pitch_adjustment = pitch_step + (pitch_step >> 1);

  z_decrement = speed_step;

  for (i = 0; i < NUM_STARS; ++i)
  {
    x = g_star_x[i];
    y = g_star_y[i];
    z = (int)g_star_z[i];

    /* Forward (Elite STARS1): pull the star closer, then expand its
     * screen offset by q = speed/z. q grows as z shrinks -> streaking. */
    z -= z_decrement;
    if (z < STAR_Z_MIN)
    {
      respawn_star(i);
      continue;
    }

    q = speed_step * one_over_table[z]; /* 16.16: q = speed/z * 65536 */
    x += (x * q) >> STAR_Q_SHIFT;
    y += (y * q) >> STAR_Q_SHIFT;

    /* Roll (Minsky small-angle): updated x feeds into y for stability. */
    x -= (y * roll_step) >> STAR_ROLL_SHIFT;
    y += (x * roll_step) >> STAR_ROLL_SHIFT;

    /* Pitch: bodily vertical shift of the whole field.
     * KEY_UP -> pitch_step < 0 -> camera tilts forward (looks down) ->
     * world slides up on screen -> y decreases. So add pitch_dy (which is
     * negative in that case) directly. */
    y += pitch_adjustment;

    /* Single unsigned compare per axis catches both negative and >= limit. */
    ux = (x >> STAR_FP_BITS) + 128;
    uy = (y >> STAR_FP_BITS) + 100;
    if ((unsigned)ux >= 256 || (unsigned)uy >= 200)
    {
      respawn_star(i);
      continue;
    }

    g_star_x[i] = (short)x;
    g_star_y[i] = (short)y;
    g_star_z[i] = (unsigned short)z;

    /* y*320 = (y<<8) + (y<<6); +PLAYFIELD_X0 maps column 0 to screen col 32. */
    ptr[(uy << 8) + (uy << 6) + ux + PLAYFIELD_X0] =
        g_star_brightness_lut[z >> STAR_BRIGHT_SHIFT];
  }
}

/* Intro starfield: forward motion only, no roll/pitch steering. cx/cy are
 * screen-space centre; w/h bound the visible effect rectangle. */
void render_starfield_intro(int cx, int cy, int w, int h, int speed_step,
                            unsigned char *ptr)
{
  int i;
  int x, y, z;
  int q;
  int sx, sy;
  int z_decrement;
  int left, top;

  z_decrement = speed_step;
  left = cx - (w >> 1);
  top = cy - (h >> 1);

  for (i = 0; i < NUM_STARS; ++i)
  {
    x = g_star_x[i];
    y = g_star_y[i];
    z = (int)g_star_z[i];

    z -= z_decrement;
    if (z < STAR_Z_MIN)
    {
      respawn_star(i);
      continue;
    }

    q = speed_step * one_over_table[z];
    x += (x * q) >> STAR_Q_SHIFT;
    y += (y * q) >> STAR_Q_SHIFT;

    sx = (x >> STAR_FP_BITS) + cx;
    sy = (y >> STAR_FP_BITS) + cy;
    if ((unsigned)(sx - left) >= (unsigned)w ||
        (unsigned)(sy - top) >= (unsigned)h)
    {
      respawn_star(i);
      continue;
    }

    g_star_x[i] = (short)x;
    g_star_y[i] = (short)y;
    g_star_z[i] = (unsigned short)z;

    ptr[(sy << 8) + (sy << 6) + sx] =
        g_star_brightness_lut[z >> STAR_BRIGHT_SHIFT];
  }
}

/* Outro spawn: on a ring outside the scene and close to the eye, so the
 * star enters at an edge and ends 3..12 px from the centre at STAR_Z_MAX. */
static void respawn_star_receding(int i)
{
  int r = rand();
  int ang = r & 0x3FF;
  int radius = ((r >> 10) & 0x3F) + 192; /* pixels; 8.4 result fits a short */
  int c_fix = sine_table[(ang + 256) & _SINETABLE_SIZE];
  int s_fix = sine_table[ang];

  g_star_x[i] = (short)((c_fix * radius) >> 12);
  g_star_y[i] = (short)((s_fix * radius) >> 12);
  g_star_z[i] = (unsigned short)(STAR_Z_MIN + ((r >> 17) & 0x1F));
}

/* Time-reversed intro starfield: the camera backs away from (cx, cy), so
 * stars fall inward and dim. Rows top..top+h-1 are drawn; a star outside
 * them is still approaching and is kept. Same per-star cost as the intro:
 * three small MULs, one table load, no divide. speed_step <= 128. */
void render_starfield_receding(int cx, int cy, int top, int h, int speed_step,
                               unsigned char *ptr)
{
  int i;
  int x, y, z;
  int q;
  int sx, sy;

  for (i = 0; i < NUM_STARS; ++i)
  {
    z = (int)g_star_z[i] + speed_step;
    if (z > STAR_Z_MAX)
    {
      respawn_star_receding(i);
      continue;
    }

    /* x * z stays constant: scale by (1 - speed / new z). */
    q = speed_step * one_over_table[z];
    x = g_star_x[i];
    y = g_star_y[i];
    x -= (x * q) >> STAR_Q_SHIFT;
    y -= (y * q) >> STAR_Q_SHIFT;

    g_star_x[i] = (short)x;
    g_star_y[i] = (short)y;
    g_star_z[i] = (unsigned short)z;

    sx = (x >> STAR_FP_BITS) + cx;
    sy = (y >> STAR_FP_BITS) + cy;
    if ((unsigned)sx < SCREEN_W && (unsigned)(sy - top) < (unsigned)h)
      ptr[(sy << 8) + (sy << 6) + sx] =
          g_star_brightness_lut[z >> STAR_BRIGHT_SHIFT];
  }
}

void entity_prepass(mat43_t *view_mat, entity_t *entity)
{
  const mesh_asset_t *asset = entity->mesh;
  mat43_t *model_mat = &entity->model_mat;
  mat43_t *model_view_mat = &entity->model_view;

  entity->forward.x = model_mat->m13;
  entity->forward.y = model_mat->m23;
  entity->forward.z = model_mat->m33;

  model_mat->tx = entity->position.x;
  model_mat->ty = entity->position.y;
  model_mat->tz = entity->position.z;

  mult_mat_mat(model_view_mat, view_mat, model_mat);

  entity->viewspace_pos.x = model_view_mat->tx;
  entity->viewspace_pos.y = model_view_mat->ty;
  entity->viewspace_pos.z = model_view_mat->tz;
  entity->screen_pos = -1;
  entity->lod = ENTITY_LOD_FULL;

  /* Entire bounding sphere behind camera */
  if (model_view_mat->tz + asset->detection_radius <= 0)
  {
    entity->cull = -1;
    return;
  }

  /* Bounding-sphere screen classification (same semantics as render_model had).
   */
  {
    int needs_clip = 1;
    if (asset->detection_radius > 0 && model_view_mat->tz > 0)
    {
      int view_z = model_view_mat->tz >> 8;
      if (view_z > 0)
      {
        int screen_radius;
        int screen_x;
        int screen_y;

        if (view_z >= RECIP_Z_MIN)
        {
          /* Common case: reciprocal LUT instead of three software divides */
          int rshift;
          fix recip = fix_recip_shifted(view_z, &rshift);
          screen_radius = RECIP_DIV(asset->detection_radius, recip, rshift);
          screen_x = RECIP_DIV(model_view_mat->tx, recip, rshift) + PLAYFIELD_CX;
          screen_y = -RECIP_DIV(model_view_mat->ty, recip, rshift) + PLAYFIELD_CY;
        }
        else
        {
          screen_radius = asset->detection_radius / view_z;
          screen_x = model_view_mat->tx / view_z + PLAYFIELD_CX;
          screen_y = -(model_view_mat->ty / view_z) + PLAYFIELD_CY;
        }

        /* Reuse this projection for targeting; bounds also keep the packed
         * coordinates and squared screen distance small. */
        if ((unsigned int)(screen_x - PLAYFIELD_X0) <
                PLAYFIELD_RIGHT_EXCL - PLAYFIELD_X0 &&
            (unsigned int)screen_y < SCREEN_H)
          entity->screen_pos = (screen_y << 16) | screen_x;

        if (screen_radius <= LOD_DOT_RADIUS)
          entity->lod = ENTITY_LOD_DOT;
        else if (screen_radius <= LOD_MESH_RADIUS)
          entity->lod = ENTITY_LOD_MESH;

        if (screen_x + screen_radius < PLAYFIELD_X0 ||
            screen_x - screen_radius > PLAYFIELD_RIGHT ||
            screen_y + screen_radius < 0 || screen_y - screen_radius > 199)
        {
          needs_clip = -1;
        }
        else if (screen_radius <= 63 &&
                 screen_x - screen_radius >= PLAYFIELD_X0 &&
                 screen_x + screen_radius <= PLAYFIELD_RIGHT &&
                 screen_y - screen_radius > 8 &&
                 screen_y + screen_radius < 200)
        {
          needs_clip = 0;
        }
      }
    }
    entity->cull = (short)needs_clip;
  }
}

/* Slow reference for queue_faces (asm/poly.s): backface cull, light and
 * bucket every face. Returns (max_depth << 16) | min_depth, negative when no
 * face is visible. Host and ARM tests compare the fast routine against this. */
int queue_faces_reference(tri_t *faces, unsigned int count, const v3d_t *verts,
                          const mat43_t *model_mat)
{
  v3d_t _verts[3];
  int min_depth = MAXDEPTH;
  int max_depth = -1;
  unsigned int vec_i;

  for (vec_i = 0; vec_i < count; ++vec_i)
  {
    _verts[0] = verts[faces[vec_i].a];
    _verts[1] = verts[faces[vec_i].b];
    _verts[2] = verts[faces[vec_i].c];

    /* Skip faces with any vertex behind the camera (not projected) */
    if (_verts[0].z <= 0 || _verts[1].z <= 0 || _verts[2].z <= 0)
      continue;

    if (orient2dint(_verts[0], _verts[1], _verts[2]) > 0)
    {
      /* Lighting only needs camera-space normal Z for intensity, so avoid
       * rotating the full normal. Use fixmult (not fixmult_lessThanOne) to
       * avoid 32-bit overflow when components reach 1.0. */
      const v3d_t *n = &faces[vec_i].normal;
      fix light_z = fixmult(n->x, model_mat->m31) +
                    fixmult(n->y, model_mat->m32) +
                    fixmult(n->z, model_mat->m33);
      faces[vec_i].d = (faces[vec_i].d & 0xFFFFFF80) +
                       clamp(31 + (light_z >> 11), 0, 63);
      faces[vec_i].depth =
          min((_verts[0].z + _verts[1].z + _verts[2].z) >> 8, MAXDEPTH - 1);
      if (faces[vec_i].depth < min_depth)
        min_depth = faces[vec_i].depth;
      if (faces[vec_i].depth > max_depth)
        max_depth = faces[vec_i].depth;

      /* Push the previous triangle (if any) onto the stack for this depth. */
      faces[vec_i].next = g_render_queue[faces[vec_i].depth];
      g_render_queue[faces[vec_i].depth] = &faces[vec_i];
    }
  }
  return (int)(((unsigned int)max_depth << 16) | (unsigned int)min_depth);
}

/* Slow reference for queue_quads (asm/poly.s): queue_faces_reference with a
 * fourth z test and depth = mean z on the triangle scale. Visible when either
 * half of the a-c split faces the camera, exactly as the triangle pair it
 * replaces: tiny and edge-on quads keep their rounding pixels. */
int queue_quads_reference(quad_t *quads, unsigned int count, const v3d_t *verts,
                          const mat43_t *model_mat)
{
  const v3d_t *v0, *v1, *v2, *v3;
  int min_depth = MAXDEPTH;
  int max_depth = -1;
  unsigned int i;

  for (i = 0; i < count; ++i)
  {
    quad_t *q = &quads[i];
    v0 = &verts[q->a];
    v1 = &verts[q->b];
    v2 = &verts[q->c];
    v3 = &verts[q->e];
    if (v0->z <= 0 || v1->z <= 0 || v2->z <= 0 || v3->z <= 0)
      continue;
    if (orient2dint(*v0, *v1, *v2) > 0 || orient2dint(*v0, *v2, *v3) > 0)
    {
      const v3d_t *n = &q->normal;
      fix light_z = fixmult(n->x, model_mat->m31) +
                    fixmult(n->y, model_mat->m32) +
                    fixmult(n->z, model_mat->m33);
      q->d = (q->d & 0xFFFFFF80) + clamp(31 + (light_z >> 11), 0, 63);
      q->depth = min(((v0->z + v1->z + v2->z + v3->z) * 3) >> 10, MAXDEPTH - 1);
      if (q->depth < min_depth)
        min_depth = q->depth;
      if (q->depth > max_depth)
        max_depth = q->depth;
      q->next = g_quad_queue[q->depth];
      g_quad_queue[q->depth] = q;
    }
  }
  return (int)(((unsigned int)max_depth << 16) | (unsigned int)min_depth);
}

/* Shared face-range painter. The single-mesh path tail-calls this; multipart
 * models drain each range completely before queuing the next one. Each depth
 * drains triangles then quads: one extra load and branch per level, none per
 * triangle. */
static void render_face_range(tri_t *faces, unsigned int face_count,
                              quad_t *quads, unsigned int quad_count,
                              const mat43_t *model_mat, int needs_clip)
{
  v3d_t _verts[4];
  quad_t *quad;
  int i, min_depth, max_depth, depth_range;

  /* Backface cull, light and bucket the faces in assembly: the C loop copied
   * 36 bytes per face into _verts before testing anything. An empty queue
   * reports max -1, min 256, so unions need no special case. */
  depth_range = queue_faces(faces, face_count, g_verts_scratch,
                            model_mat);
  max_depth = depth_range >> 16;
  min_depth = depth_range & 0xFFFF;
  if (quad_count)
  {
    depth_range = queue_quads(quads, quad_count, g_verts_scratch, model_mat);
    if ((depth_range >> 16) > max_depth)
      max_depth = depth_range >> 16;
    if ((depth_range & 0xFFFF) < min_depth)
      min_depth = depth_range & 0xFFFF;
  }
  if (max_depth < 0)
    return;

  /* Painter's algorithm. Proceed from furthest to nearest.
   * Two separate loops to avoid a per-face branch in the hot inner loop. */
  if (needs_clip)
  {
    int min_x;
    int max_x;
    int min_y;
    int max_y;

    for (i = max_depth; i >= min_depth; --i)
    {
      while (g_render_queue[i])
      {
        queue_ptr = g_render_queue[i];
        _verts[0] = g_verts_scratch[queue_ptr->a];
        _verts[1] = g_verts_scratch[queue_ptr->b];
        _verts[2] = g_verts_scratch[queue_ptr->c];

        min_x = min(_verts[0].x, min(_verts[1].x, _verts[2].x));
        max_x = max(_verts[0].x, max(_verts[1].x, _verts[2].x));
        min_y = min(_verts[0].y, min(_verts[1].y, _verts[2].y));
        max_y = max(_verts[0].y, max(_verts[1].y, _verts[2].y));

        /* The fast filler indexes grad_table by edge delta. A face that is
         * wholly inside the playfield and spans less than 128 pixels on both
         * axes satisfies its no-clipping and 128x128 table contracts. */
        if (min_x >= PLAYFIELD_X0 && max_x < PLAYFIELD_RIGHT_EXCL &&
            min_y >= 0 && max_y < SCREEN_H &&
            max_x - min_x < 128 && max_y - min_y < 128)
          fill_triangle((unsigned int)(&_verts[0]), queue_ptr->d);
        else
          fill_edge_lists((unsigned int)(&_verts[0]), queue_ptr->d);

        g_render_queue[i] = (tri_t *)queue_ptr->next;
      }
      while ((quad = g_quad_queue[i]) != NULL)
      {
        _verts[0] = g_verts_scratch[quad->a];
        _verts[1] = g_verts_scratch[quad->b];
        _verts[2] = g_verts_scratch[quad->c];
        _verts[3] = g_verts_scratch[quad->e];

        min_x = min(min(_verts[0].x, _verts[1].x), min(_verts[2].x, _verts[3].x));
        max_x = max(max(_verts[0].x, _verts[1].x), max(_verts[2].x, _verts[3].x));
        min_y = min(min(_verts[0].y, _verts[1].y), min(_verts[2].y, _verts[3].y));
        max_y = max(max(_verts[0].y, _verts[1].y), max(_verts[2].y, _verts[3].y));

        /* Same contract as fill_triangle; covers the diagonal too. */
        if (min_x >= PLAYFIELD_X0 && max_x < PLAYFIELD_RIGHT_EXCL &&
            min_y >= 0 && max_y < SCREEN_H &&
            max_x - min_x < 128 && max_y - min_y < 128)
          fill_quad((unsigned int)(&_verts[0]), quad->d);
        else
          fill_quad_edge_lists((unsigned int)(&_verts[0]), quad->d);

        g_quad_queue[i] = (quad_t *)quad->next;
      }
    }
  }
  else
  {
    for (i = max_depth; i >= min_depth; --i)
    {
      while (g_render_queue[i])
      {
        queue_ptr = g_render_queue[i];
        _verts[0] = g_verts_scratch[queue_ptr->a];
        _verts[1] = g_verts_scratch[queue_ptr->b];
        _verts[2] = g_verts_scratch[queue_ptr->c];
        fill_triangle((unsigned int)(&_verts[0]), queue_ptr->d);
        g_render_queue[i] = (tri_t *)queue_ptr->next;
      }
      while ((quad = g_quad_queue[i]) != NULL)
      {
        _verts[0] = g_verts_scratch[quad->a];
        _verts[1] = g_verts_scratch[quad->b];
        _verts[2] = g_verts_scratch[quad->c];
        _verts[3] = g_verts_scratch[quad->e];
        fill_quad((unsigned int)(&_verts[0]), quad->d);
        g_quad_queue[i] = (quad_t *)quad->next;
      }
    }
  }
}

void render_model(entity_t *entity, int flash,
                  const entity_t *hit_flash_target)
{
  const mesh_asset_t *asset = entity->mesh;
  mat43_t *model_view_mat = &entity->model_view;
  const mat43_t *model_mat = &entity->model_mat;
  int needs_clip;

  /* Hit flash circles: only the ship that was struck (not global flash). */
  if (flash && hit_flash_target != NULL && entity == hit_flash_target &&
      asset->detection_radius > 0 && entity->viewspace_pos.z > 0)
  {
    int view_z = entity->viewspace_pos.z >> 8;
    if (view_z > 0)
    {
      int screen_radius;
      int screen_x;
      int screen_y;

      if (view_z >= RECIP_Z_MIN)
      {
        int rshift;
        fix recip = fix_recip_shifted(view_z, &rshift);
        screen_radius = RECIP_DIV(asset->detection_radius, recip, rshift);
        screen_x = RECIP_DIV(entity->viewspace_pos.x, recip, rshift) + PLAYFIELD_CX;
        screen_y = -RECIP_DIV(entity->viewspace_pos.y, recip, rshift) + PLAYFIELD_CY;
      }
      else
      {
        screen_radius = asset->detection_radius / view_z;
        screen_x = entity->viewspace_pos.x / view_z + PLAYFIELD_CX;
        screen_y = -(entity->viewspace_pos.y / view_z) + PLAYFIELD_CY;
      }

      if (screen_radius > 0)
      {
        fill_circle_clipped(screen_x, screen_y, screen_radius, 203);
        screen_radius -= screen_radius >> 1;
        fill_circle_clipped(screen_x, screen_y, screen_radius, 251);
        screen_radius -= screen_radius >> 1;
        fill_circle_clipped(screen_x, screen_y, screen_radius, 255);
        return;
      }
    }
  }

  if (entity->cull < 0)
    return;

  /* Distant ships: a disc in the asset's fixed colour replaces the whole
   * transform, cull and fill pass. Centre off the playfield means nothing
   * visible at this size. */
  if (entity->lod == ENTITY_LOD_DOT && asset->lod != NULL)
  {
    int pos = entity->screen_pos;
    if (pos >= 0)
      fill_circle_clipped(pos & 65535, pos >> 16, 1,
                          asset->dot_colour);
    return;
  }
  if (entity->lod == ENTITY_LOD_MESH && asset->lod != NULL)
    asset = asset->lod;

  needs_clip = entity->cull;

  transform_project_vertices(asset->verts, g_verts_scratch,
                             asset->vert_count, model_view_mat);

  if (asset->part_count > 1)
  {
    const unsigned char *order;
    unsigned int p, index;
    v3d_t camera;

    /* Inverse rigid transform: c = -R^T t. Use the combined view/model
     * matrix, not the world-space lighting matrix. No per-face work. */
    camera.x = -(fixmult(model_view_mat->m11, model_view_mat->tx) +
                 fixmult(model_view_mat->m21, model_view_mat->ty) +
                 fixmult(model_view_mat->m31, model_view_mat->tz));
    camera.y = -(fixmult(model_view_mat->m12, model_view_mat->tx) +
                 fixmult(model_view_mat->m22, model_view_mat->ty) +
                 fixmult(model_view_mat->m32, model_view_mat->tz));
    camera.z = -(fixmult(model_view_mat->m13, model_view_mat->tx) +
                 fixmult(model_view_mat->m23, model_view_mat->ty) +
                 fixmult(model_view_mat->m33, model_view_mat->tz));
    index = 0;
    for (p = 0; p < asset->plane_count; ++p)
    {
      const mesh_plane_t *plane = &asset->planes[p];
      fix distance = fixmult(plane->normal.x, camera.x) +
                     fixmult(plane->normal.y, camera.y) +
                     fixmult(plane->normal.z, camera.z);
      if (distance > plane->distance)
        index |= 1u << p;
    }
    order = asset->part_orders + index * asset->part_count;
    for (p = 0; p < asset->part_count; ++p)
    {
      const mesh_part_t *part = &asset->parts[order[p]];
      unsigned int solid = part->face_count | part->quad_count;
      if (solid && (asset->face_lines || asset->quad_lines || part->line_count))
        render_mixed_mesh(asset, g_verts_scratch, model_mat, model_view_mat,
                          part, needs_clip);
      else if (solid)
        render_face_range(asset->faces + part->first_face, part->face_count,
                          asset->quads + part->first_quad, part->quad_count,
                          model_mat, needs_clip);
      else if (part->line_count)
        render_mesh_lines(asset, g_verts_scratch, model_view_mat, part);
    }
    return;
  }
  if (asset->line_count || asset->face_lines || asset->quad_lines)
  {
    if (asset->face_count | asset->quad_count)
      render_mixed_mesh(asset, g_verts_scratch, model_mat, model_view_mat,
                        NULL, needs_clip);
    else
      render_mesh_lines(asset, g_verts_scratch, model_view_mat, NULL);
    return;
  }
  render_face_range(asset->faces, asset->face_count, asset->quads,
                    asset->quad_count, model_mat, needs_clip);
}

void exploding_model(entity_t *entity, int offset)
{
  const mesh_asset_t *asset = entity->mesh;
  mat43_t *model_view_mat = &entity->model_view;
  const mat43_t *model_mat = &entity->model_mat;
  v3d_t _verts[4], tmp_vec, tmp_vec2;
  quad_t *quad;
  int i;
  int min_depth = MAXDEPTH;
  int max_depth = -1;
  size_t vec_i;
  /* Third vertex z is pushed along the first face normal. */
  fix lift = fixmult(asset->face_count ? asset->faces[0].normal.z :
                     asset->quad_count ? asset->quads[0].normal.z : 0, offset);

  transform_project_vertices(asset->verts, g_verts_scratch,
                             asset->vert_count, model_view_mat);

  for (vec_i = 0; vec_i < asset->face_count; ++vec_i)
  {
    asset->faces[vec_i].next = NULL;
    _verts[0] = g_verts_scratch[asset->faces[vec_i].a];
    _verts[1] = g_verts_scratch[asset->faces[vec_i].b];
    _verts[2] = g_verts_scratch[asset->faces[vec_i].c];

    _verts[2].z += lift;

    if (_verts[0].z <= 0 || _verts[1].z <= 0 || _verts[2].z <= 0)
      continue;

    {
      const v3d_t *n = &asset->faces[vec_i].normal;
      fix light_z = fixmult(n->x, model_mat->m31) +
                    fixmult(n->y, model_mat->m32) +
                    fixmult(n->z, model_mat->m33);
      asset->faces[vec_i].d = (asset->faces[vec_i].d & 0xFFFFFF80) +
                              clamp((light_z >> 10), 0, 63);
      asset->faces[vec_i].depth =
          min((_verts[0].z + _verts[1].z + _verts[2].z) >> 8, MAXDEPTH - 1);
      if (asset->faces[vec_i].depth < min_depth)
        min_depth = asset->faces[vec_i].depth;
      if (asset->faces[vec_i].depth > max_depth)
        max_depth = asset->faces[vec_i].depth;

      asset->faces[vec_i].next = g_render_queue[asset->faces[vec_i].depth];
      g_render_queue[asset->faces[vec_i].depth] = &asset->faces[vec_i];
    }
  }

  for (vec_i = 0; vec_i < asset->quad_count; ++vec_i)
  {
    quad = &asset->quads[vec_i];
    _verts[0] = g_verts_scratch[quad->a];
    _verts[1] = g_verts_scratch[quad->b];
    _verts[2] = g_verts_scratch[quad->c];
    _verts[3] = g_verts_scratch[quad->e];
    _verts[2].z += lift;

    if (_verts[0].z <= 0 || _verts[1].z <= 0 || _verts[2].z <= 0 ||
        _verts[3].z <= 0)
      continue;

    {
      fix light_z = fixmult(quad->normal.x, model_mat->m31) +
                    fixmult(quad->normal.y, model_mat->m32) +
                    fixmult(quad->normal.z, model_mat->m33);
      quad->d = (quad->d & 0xFFFFFF80) + clamp((light_z >> 10), 0, 63);
      quad->depth = min(((_verts[0].z + _verts[1].z + _verts[2].z +
                          _verts[3].z) * 3) >> 10, MAXDEPTH - 1);
      if (quad->depth < min_depth)
        min_depth = quad->depth;
      if (quad->depth > max_depth)
        max_depth = quad->depth;
      quad->next = g_quad_queue[quad->depth];
      g_quad_queue[quad->depth] = quad;
    }
  }

  /* Project the object center to screen space for outward displacement */
  tmp_vec.x = entity->viewspace_pos.x;
  tmp_vec.y = entity->viewspace_pos.y;
  tmp_vec.z = entity->viewspace_pos.z;
  project_vertex((int)&tmp_vec);

  fill_circle_clipped(tmp_vec.x, tmp_vec.y, rand() % 50 + 30,
                      128 + rand() % 128);

  /* Painter's algorithm. Proceed from furthest to nearest. */
  if (max_depth >= 0)
  {
    for (i = max_depth; i >= min_depth; --i)
    {
      while (g_render_queue[i])
      {
        queue_ptr = g_render_queue[i];

        _verts[0] = g_verts_scratch[queue_ptr->a];
        tmp_vec2.x = _verts[0].x - tmp_vec.x;
        tmp_vec2.y = _verts[0].y - tmp_vec.y;
        _verts[0].x += (tmp_vec2.x * offset) >> 11;
        _verts[0].y += (tmp_vec2.y * offset) >> 11;

        _verts[1] = g_verts_scratch[queue_ptr->b];
        _verts[1].x += (tmp_vec2.x * offset) >> 11;
        _verts[1].y += (tmp_vec2.y * offset) >> 11;

        _verts[2] = g_verts_scratch[queue_ptr->c];
        _verts[2].x += (tmp_vec2.x * offset) >> 11;
        _verts[2].y += (tmp_vec2.y * offset) >> 11;

        fill_edge_lists((unsigned int)(&_verts[0]), queue_ptr->d);

        g_render_queue[i] = (tri_t *)queue_ptr->next;
      }
      while ((quad = g_quad_queue[i]) != NULL)
      {
        _verts[0] = g_verts_scratch[quad->a];
        tmp_vec2.x = ((_verts[0].x - tmp_vec.x) * offset) >> 11;
        tmp_vec2.y = ((_verts[0].y - tmp_vec.y) * offset) >> 11;
        _verts[1] = g_verts_scratch[quad->b];
        _verts[2] = g_verts_scratch[quad->c];
        _verts[3] = g_verts_scratch[quad->e];
        _verts[0].x += tmp_vec2.x;
        _verts[0].y += tmp_vec2.y;
        _verts[1].x += tmp_vec2.x;
        _verts[1].y += tmp_vec2.y;
        _verts[2].x += tmp_vec2.x;
        _verts[2].y += tmp_vec2.y;
        _verts[3].x += tmp_vec2.x;
        _verts[3].y += tmp_vec2.y;

        fill_quad_edge_lists((unsigned int)(&_verts[0]), quad->d);

        g_quad_queue[i] = (quad_t *)quad->next;
      }
    }
  }
}
