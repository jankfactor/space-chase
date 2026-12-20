#include <stdlib.h>

#include "asmdefs.h"
#include "font.h"
#include "game_flow.h"
#include "jankfactor.h"
#include "utils.h"

extern int *screen_start;

#define JANKFACTOR_HOLD_VSYNCS (5 * GAME_TICKS_PER_SECOND)
#define JANKFACTOR_GLITCH_HEIGHT 5
#define JANKFACTOR_LOGO_HEIGHT 102

/* Red uses half these cyan X offsets, in addition to the shared jitter. */
static const int g_glitch_offsets[JANKFACTOR_GLITCH_HEIGHT] = {
    0, 2, 5, 10, 20};

int jankfactor_run(void)
{
  int i;
  int beam_row;
  int draw_bank;
  int previous_row[2];
  int previous_x[2];
  int x_offset;

  /* Static white logo and caption are prepared once in each bank. */
  for (i = 0; i < 2; ++i)
  {
    clear_screen(0, 0, 0);
    blit_jankfactor_rows(0, JANKFACTOR_LOGO_HEIGHT, 0, 0);
    draw_text((unsigned char *)screen_start, 140, 190, "PRESENTS", 255);
    switch_screen_bank();
  }

  beam_row = 0;
  draw_bank = 0;
  previous_row[0] = -1;
  previous_row[1] = -1;
  previous_x[0] = 0;
  previous_x[1] = 0;
  x_offset = 0;
  for (i = 0; i < JANKFACTOR_HOLD_VSYNCS; ++i)
  {
    if (key_press(KEY_ESCAPE))
      return GAME_STAGE_QUIT;

    
    if ((i & 1) == 0)
    {
      x_offset = (((rand() & 127) + 63) >> 6) - 1;
    }

    /* Only redraw the whole logo when this bank's position changes. */
    if (x_offset != previous_x[draw_bank])
      blit_jankfactor_rows(0, JANKFACTOR_LOGO_HEIGHT, 0, x_offset);
    else if (previous_row[draw_bank] >= 0)
      blit_jankfactor_rows(previous_row[draw_bank],
                          JANKFACTOR_GLITCH_HEIGHT, 0, x_offset);
    blit_jankfactor_rows(beam_row, JANKFACTOR_GLITCH_HEIGHT,
                        g_glitch_offsets, x_offset);
    previous_row[draw_bank] = beam_row;
    previous_x[draw_bank] = x_offset;
    switch_screen_bank();
    draw_bank ^= 1;
    if (++beam_row > JANKFACTOR_LOGO_HEIGHT - JANKFACTOR_GLITCH_HEIGHT)
      beam_row = 0;
  }

  return GAME_STAGE_NEXT;
}
