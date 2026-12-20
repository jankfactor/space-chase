#include <kernel.h>
#include <stdio.h>
#include <stdlib.h>
#include <swis.h>
#include <time.h>

#include "asmdefs.h"
#include "entity.h"
#include "game_flow.h"
#include "palette.h"
#include "render.h"
#include "utils.h"

int *screen_start;

char *g_base_dir_path = NULL;

static void disable_escape_handler(void)
{
  _kernel_swi_regs regs;

  regs.r[0] = 229;
  regs.r[1] = 0xFFFFFFFF;
  _kernel_swi(OS_Byte, &regs, &regs);
}

static void enable_escape_handler(void)
{
  _kernel_swi_regs regs;

  regs.r[0] = 229;
  regs.r[1] = 0xFFFFFFFF;
  _kernel_swi(OS_Byte, &regs, &regs);
}

static void restore_text_mode(void)
{
  _kernel_swi_regs regs;

  regs.r[0] = 22;
  _kernel_swi(OS_WriteC, &regs, &regs);
  regs.r[0] = 0;
  _kernel_swi(OS_WriteC, &regs, &regs);
}

static void setup_infinite_mouse_box(void)
{
  unsigned char block[9];
  _kernel_swi_regs regs;

  block[0] = 0x01;
  block[1] = 0x00;
  block[2] = 0x80;
  block[3] = 0x00;
  block[4] = 0x80;
  block[5] = 0xFF;
  block[6] = 0x7F;
  block[7] = 0xFF;
  block[8] = 0x7F;

  regs.r[0] = 21;
  regs.r[1] = (int)(&block[0]);
  _kernel_swi(OS_Word, &regs, &regs);
}

static void clear_screen_banks(void)
{
  int i;

  for (i = 0; i < 2; ++i)
  {
    switch_screen_bank();
    clear_screen(0, 0, 0);
  }
}

int main(int argc, char *argv[])
{
  int result;

  (void)argc;
  (void)argv;

  srand((unsigned int)time(NULL));

  setup_luts();
  setup_render();

  g_base_dir_path = getenv("SpaceChase$Dir");

  entity_init_ships();

  if (load_fog_lookup() != 0)
  {
    printf("ERROR: Failed to load fog lookup table.\n");
    return 1;
  }

  disable_escape_handler();

  vdu_setup();
  reserve_screen_banks();
  switch_screen_bank(); 

  clear_screen_banks();
  setup_infinite_mouse_box();

  result = game_flow_run();

  restore_text_mode();
  enable_escape_handler();

  if (result == GAME_STAGE_INTRO_LOAD_ERROR)
    printf("ERROR: Failed to load <SpaceChase$Dir>.intro into QTM.\n");
  else if (result == GAME_STAGE_INGAME_LOAD_ERROR)
    printf("ERROR: Failed to load <SpaceChase$Dir>.ingame into QTM.\n");

  return result == GAME_STAGE_QUIT ? 0 : result;
}
