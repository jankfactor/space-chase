#include "game_flow.h"
#include "game3d.h"
#include "gameover.h"
#include "intro.h"
#include "jankfactor.h"
#include "mission.h"
#include "outro.h"
#include "utils.h"
#include "warp.h"

static const level_def_t g_levels[] = {
    {0, 0, 0},
#ifdef A5000
    {ACCOMPLICE_SPAWN_TICKS, 4, 0},
    {ACCOMPLICE_SPAWN_TICKS, 6, 0},
    {ACCOMPLICE_SPAWN_TICKS, 6, 1},
#else
    {ACCOMPLICE_SPAWN_TICKS, 2, 0},
    {ACCOMPLICE_SPAWN_TICKS, 3, 0},
    {ACCOMPLICE_SPAWN_TICKS, 4, 1},
#endif
};

int game_flow_run(void)
{
  int result;
  int level_index;
  int first_start;
  const level_def_t *level;

  first_start = 1;
  /* A completed or failed campaign returns here without growing the stack. */
  for (;;)
  {
    if (qtm_load("<SpaceChase$Dir>.intro") != 0)
      return GAME_STAGE_INTRO_LOAD_ERROR;

#ifdef OUTRO_TEST
    /* ./build.sh --outro-test: the outro is the first screen, and Enter on
     * the intro returns to it. Never set for release builds. */
    if (!first_start)
    {
      result = intro_run();
      if (result == GAME_STAGE_QUIT)
        return result;
    }
    first_start = 0;
    if (qtm_load("<SpaceChase$Dir>.ingame") != 0)
      return GAME_STAGE_INGAME_LOAD_ERROR;
    outro_run();
    continue;
#endif

    if (first_start)
    {
      first_start = 0;
      result = jankfactor_run();
      if (result == GAME_STAGE_QUIT)
        return result;
    }

    result = intro_run();
    if (result == GAME_STAGE_QUIT)
      return result;

    if (qtm_load("<SpaceChase$Dir>.ingame") != 0)
      return GAME_STAGE_INGAME_LOAD_ERROR;

    game3d_new_game();
    result = mission_run();
    if (result == GAME_STAGE_QUIT)
      return result;

    for (level_index = 0;
         level_index < (int)(sizeof(g_levels) / sizeof(g_levels[0]));
         ++level_index)
    {
      level = &g_levels[level_index];

      result = warp_run(level, level_index);
      if (result == GAME_STAGE_QUIT)
        return result;

      result = game3d_run_level(level, level_index);
      if (result == GAME_STAGE_QUIT)
        return result;
      if (result == GAME_STAGE_PLAYER_DESTROYED)
      {
        gameover_run();
        break;
      }
      if (result == GAME_STAGE_LOST)
        break;
      /* Only the last level's NEXT is a win; the loop then ends itself. */
      if (level->final_level)
        outro_run();
    }
  }
}
