#include <kernel.h>
#include <stdlib.h>
#include <swis.h>

#include "asmdefs.h"
#include "font.h"
#include "game_flow.h"
#include "mission.h"
#include "render.h"
#include "utils.h"

extern int *screen_start;

static const char *mission_text =
"SUSPECT LOCATION IDENTIFIED. JUMP INTO SECTOR\n"
"AND APPREHEND. USE YOUR MAIN LAZER TO STRIP SHIELDS.\n"
"5 DIRECT SHOTS SHOULD CAUSE THEM TO PANIC AND JUMP\n"
"TO ANOTHER SYSTEM. WE BELIEVE THEY HAVE ENOUGH FUEL\n"
"FOR 3 JUMPS. THE CLOSER TO HOME, THE MORE ALLIES\n"
"THEY BRING IN.\n\n"
"SURVIVING ENEMIES FOLLOW THEM TO THE NEXT SYSTEM.\n";

#define MISSION_TEXT_X 36
#define MISSION_TEXT_Y 56
#define MISSION_CHAR_ADVANCE 5
#define MISSION_LINE_ADVANCE (10 * 320)

static void mission_wait_for_vsync(void)
{
  _kernel_swi_regs regs;

  regs.r[0] = 19;
  _kernel_swi(OS_Byte, &regs, &regs);
}

static void mission_wait_for_return_release(void)
{
  while (key_press(KEY_RETURN))
  {
  }
}

int mission_run(void)
{
  int i;
  const char *text;
  unsigned char *line;
  unsigned char *cursor;

  mission_wait_for_return_release();
  qtm_select_tune(2);

  for (i = 0; i < 2; ++i)
  {
    clear_screen(0, 320 * 256, 0);
    blit_hud();
    switch_screen_bank();
  }

  set_screen_start_to_current_bank();

  text = mission_text;
  line = (unsigned char *)screen_start + MISSION_TEXT_Y * 320 +
         MISSION_TEXT_X;
  cursor = line;

  while (*text)
  {
    mission_wait_for_vsync();

    if (key_press(KEY_ESCAPE))
      return GAME_STAGE_QUIT;

    if (key_press(KEY_RETURN))
      return GAME_STAGE_NEXT;

    if (*text == '\n')
    {
      line += MISSION_LINE_ADVANCE;
      cursor = line;
    }
    else
    {
      draw_text_char_opaque(cursor, *text, 99);
      cursor += MISSION_CHAR_ADVANCE;
      if (rand() % 4 == 0)
      {
        qtm_play_sample(2, -1, 60 + rand() % 4, 16);
      }
    }
    ++text;
  }

  draw_text_opaque((unsigned char *)screen_start, 108, 160,
                   "PRESS ENTER TO LAUNCH", 255);

  while (!key_press(KEY_RETURN))
  {
    if (key_press(KEY_ESCAPE))
      return GAME_STAGE_QUIT;
  }

  return GAME_STAGE_NEXT;
}
