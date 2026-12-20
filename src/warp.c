#include <kernel.h>
#include <stdlib.h>
#include <swis.h>

#include "asmdefs.h"
#include "game3d.h"
#include "game_flow.h"
#include "math3d.h"
#include "render.h"
#include "utils.h"
#include "warp.h"

#define WARP_STREAK_COUNT 80

#define WARP_Z_MIN          16
#define WARP_Z_MAX          511
#define WARP_Z_RESPAWN_LO   384
#define WARP_Z_RESPAWN_MASK 127
#define WARP_Z_STEP         16

/* radius = WARP_PROJECTION / z; 2560 reaches both 320-pixel screen edges. */
#define WARP_PROJECTION 2560

#define WARP_CENTER_X_SHIFT 12
#define WARP_CENTER_Y_SHIFT 12
/* 16.16 table-index step: two complete orbits over the sequence. */
#define WARP_CENTER_PHASE_STEP                                      \
  ((2UL * SINETABLE_SIZE * 65536UL) / WARP_SEQUENCE_FRAMES)

/* fog_table entries whose four pixels are solid black/white. */
#define WARP_BLACK_COLOR 31
#define WARP_WHITE_COLOR (255 << 7)

static signed short g_warp_dir_x[WARP_STREAK_COUNT];
static signed short g_warp_dir_y[WARP_STREAK_COUNT];
static signed short g_warp_origin_x[WARP_STREAK_COUNT];
static signed short g_warp_origin_y[WARP_STREAK_COUNT];
static unsigned short g_warp_z[WARP_STREAK_COUNT];
static unsigned char g_warp_visible[WARP_STREAK_COUNT];
static v3d_t g_warp_triangles[WARP_STREAK_COUNT][3];

static void warp_wait_for_return_release(void)
{
  while (key_press(KEY_RETURN))
  {
  }
}

static void warp_wait_for_vsync(void)
{
  _kernel_swi_regs regs;

  regs.r[0] = 19;
  _kernel_swi(OS_Byte, &regs, &regs);
}

static void warp_respawn(int i, int origin_x, int origin_y)
{
  int angle;
  int r;

  r = rand();
  angle = r & _SINETABLE_SIZE;
  g_warp_dir_x[i] =
      (signed short)(sine_table[(angle + 256) & _SINETABLE_SIZE] >> 8);
  g_warp_dir_y[i] = (signed short)(sine_table[angle] >> 8);
  g_warp_origin_x[i] = (signed short)origin_x;
  g_warp_origin_y[i] = (signed short)origin_y;
  g_warp_z[i] =
      (unsigned short)(WARP_Z_RESPAWN_LO +
                       ((r >> 10) & WARP_Z_RESPAWN_MASK));
  g_warp_visible[i] = 0;
}

static void warp_reset(int origin_x, int origin_y)
{
  int i;
  int z_step;

  z_step = (WARP_Z_MAX - WARP_Z_MIN) / WARP_STREAK_COUNT;
  for (i = 0; i < WARP_STREAK_COUNT; ++i)
  {
    warp_respawn(i, origin_x, origin_y);
    g_warp_z[i] = (unsigned short)(WARP_Z_MIN + (i + 1) * z_step);
  }
}

/* Build a radial triangle in integer screen coordinates. The first two
 * vertices form the outer edge; the third trails towards the vanishing point.
 * Return -1 when it has reached the screen edge, 0 while too small to draw,
 * and 1 when it satisfies fast_poly's unclipped 128x128 contract. */
static int warp_build_triangle(int i)
{
  int area;
  int dir_x;
  int dir_y;
  int quarter_width;
  int lead_x;
  int lead_y;
  int max_x;
  int max_y;
  int min_x;
  int min_y;
  int origin_x;
  int origin_y;
  int perp_x;
  int perp_y;
  int radius;
  int tail_length;
  int tail_radius;
  v3d_t *tri;

  dir_x = (int)g_warp_dir_x[i];
  dir_y = (int)g_warp_dir_y[i];
  origin_x = (int)g_warp_origin_x[i];
  origin_y = (int)g_warp_origin_y[i];
  radius = (WARP_PROJECTION * one_over_table[g_warp_z[i]]) >> 16;

  quarter_width = (radius >> 8) + 1;
  tail_length = (radius >> 1) + 1;
  tail_radius = radius - tail_length;

  lead_x = (dir_x * radius) >> 8;
  lead_y = (dir_y * radius) >> 8;
  perp_x = (-dir_y * quarter_width) >> 8;
  perp_y = (dir_x * quarter_width) >> 8;

  tri = g_warp_triangles[i];
  tri[0].x = origin_x + lead_x + perp_x;
  tri[0].y = origin_y + lead_y + perp_y;
  tri[0].z = 0;
  tri[1].x = origin_x + lead_x - perp_x;
  tri[1].y = origin_y + lead_y - perp_y;
  tri[1].z = 0;
  tri[2].x = origin_x + ((dir_x * tail_radius) >> 8);
  tri[2].y = origin_y + ((dir_y * tail_radius) >> 8);
  tri[2].z = 0;

  min_x = min(tri[0].x, min(tri[1].x, tri[2].x));
  max_x = max(tri[0].x, max(tri[1].x, tri[2].x));
  min_y = min(tri[0].y, min(tri[1].y, tri[2].y));
  max_y = max(tri[0].y, max(tri[1].y, tri[2].y));

  if (min_x < 0 || max_x >= SCREEN_W ||
      min_y < 0 || max_y >= SCREEN_H ||
      max_x - min_x >= 128 || max_y - min_y >= 128)
    return -1;

  area = (tri[1].x - tri[0].x) * (tri[2].y - tri[0].y) -
         (tri[1].y - tri[0].y) * (tri[2].x - tri[0].x);
  if (area == 0)
    return 0;

  return 1;
}

static void warp_erase_streaks(void)
{
  int i;

  /* Erase every old streak before drawing any new one so overlaps are safe. */
  for (i = 0; i < WARP_STREAK_COUNT; ++i)
  {
    if (g_warp_visible[i])
    {
      fill_triangle((int)g_warp_triangles[i], WARP_BLACK_COLOR);
      g_warp_visible[i] = 0;
    }
  }
}

static void warp_update_and_draw(int center_x, int center_y)
{
  int drawable;
  int i;
  int z;

  for (i = 0; i < WARP_STREAK_COUNT; ++i)
  {
    z = (int)g_warp_z[i] - WARP_Z_STEP;
    if (z < WARP_Z_MIN)
    {
      warp_respawn(i, center_x, center_y);
      continue;
    }

    g_warp_z[i] = (unsigned short)z;
    drawable = warp_build_triangle(i);
    if (drawable < 0)
    {
      warp_respawn(i, center_x, center_y);
      continue;
    }
    if (drawable == 0)
      continue;

    fill_triangle((int)g_warp_triangles[i], ((128 << 7) + 63 - ((z >> 4) & 31)));

    g_warp_visible[i] = 1;
  }
}

int warp_run(const level_def_t *level, int level_index)
{
  int center_x;
  int center_y;
  int frame;
  int phase_index;
  unsigned int phase;

  (void)level;
  (void)level_index;

  warp_wait_for_return_release();
  phase = 0;
  phase_index = (int)(phase >> 16) & _SINETABLE_SIZE;
  center_x = (SCREEN_W >> 1) +
             (sine_table[phase_index] >> WARP_CENTER_X_SHIFT);
  center_y = (SCREEN_H >> 1) +
             (sine_table[(phase_index + 256) & _SINETABLE_SIZE] >>
              WARP_CENTER_Y_SHIFT);
  warp_reset(center_x, center_y);

  set_screen_start_to_current_bank();
  clear_screen(0, 0, 0);
  blit_hud();
  game3d_restore_missile_hud();
  draw_player_target(0);
  draw_target_hull(0);

  qtm_select_tune(1);

  frame = 0;
  while (frame < WARP_SEQUENCE_FRAMES)
  {
    warp_wait_for_vsync();

    if (key_press(KEY_ESCAPE))
      return GAME_STAGE_QUIT;
    if (key_press(KEY_RETURN))
      return GAME_STAGE_NEXT;

    warp_erase_streaks();
    phase_index = (int)(phase >> 15) & _SINETABLE_SIZE;
    center_x = (SCREEN_W >> 1) +
               (sine_table[phase_index] >> WARP_CENTER_X_SHIFT);
    center_y = (SCREEN_H >> 1) +
               (sine_table[(phase_index + 256) & _SINETABLE_SIZE] >>
                WARP_CENTER_Y_SHIFT);
    warp_update_and_draw(center_x, center_y);
    phase += WARP_CENTER_PHASE_STEP;
    ++frame;
  }

  return GAME_STAGE_NEXT;
}
