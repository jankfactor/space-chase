#include <kernel.h>
#include <stdlib.h>
#include <swis.h>

#include "asmdefs.h"
#include "font.h"
#include "game3d.h"
#include "game_flow.h"
#include "gameover.h"
#include "render.h"
#include "utils.h"

extern int *screen_start;

#define GAMEOVER_TEXT_X 36
#define GAMEOVER_TEXT_Y 56
#define GAMEOVER_CHAR_ADVANCE 5
#define GAMEOVER_LINE_ADVANCE (10 * SCREEN_STRIDE)

static const char g_gameover_text[] =
    "YOUR SHIP HAS BEEN DESTROYED.\n"
    "YOU EJECTED SAFELY, BUT NOW YOU HAVE TO EXPLAIN THE\n"
    "LOST HARDWARE TO YOUR SUPERIORS.\n";

static void gameover_wait_for_vsync(void)
{
  _kernel_swi_regs regs;

  regs.r[0] = 19;
  _kernel_swi(OS_Byte, &regs, &regs);
}

static void gameover_wait_for_return_release(void)
{
  while (key_press(KEY_RETURN))
  {
  }
}

int gameover_run(void)
{
  int i;
  const char *text;
  unsigned char *line;
  unsigned char *cursor;

  gameover_wait_for_return_release();
  qtm_stop();

  for (i = 0; i < 2; ++i)
  {
    clear_screen(0, SCREEN_STRIDE * 256, 0);
    blit_hud();
    switch_screen_bank();
  }
  game3d_restore_missile_hud();
  draw_player_target(0);
  draw_target_hull(0);

  set_screen_start_to_current_bank();

  text = g_gameover_text;
  line = (unsigned char *)screen_start + GAMEOVER_TEXT_Y * SCREEN_STRIDE +
         GAMEOVER_TEXT_X;
  cursor = line;

  while (*text)
  {
    gameover_wait_for_vsync();

    if (key_press(KEY_ESCAPE) || key_press(KEY_RETURN))
      return GAME_STAGE_NEXT;

    if (*text == '\n')
    {
      line += GAMEOVER_LINE_ADVANCE;
      cursor = line;
    }
    else
    {
      draw_text_char_opaque(cursor, *text, 99);
      cursor += GAMEOVER_CHAR_ADVANCE;
      if (rand() % 4 == 0)
        qtm_play_sample(2, -1, 60 + rand() % 4, 16);
    }
    ++text;
  }

  draw_text_opaque((unsigned char *)screen_start, 112, 160,
                   "PRESS ENTER FOR INTRO", 255);

  while (!key_press(KEY_RETURN))
  {
    if (key_press(KEY_ESCAPE))
      return GAME_STAGE_NEXT;
  }

  return GAME_STAGE_NEXT;
}
