#ifndef GAME_FLOW_H
#define GAME_FLOW_H

#define GAME_STAGE_NEXT     1
#define GAME_STAGE_QUIT     2
#define GAME_STAGE_LOST     3
#define GAME_STAGE_PLAYER_DESTROYED 4
#define GAME_STAGE_INTRO_LOAD_ERROR 5
#define GAME_STAGE_INGAME_LOAD_ERROR 6

#define WARP_SEQUENCE_FRAMES 200
#define GAME_TICKS_PER_SECOND 50
#define ACCOMPLICE_SPAWN_TICKS (8 * GAME_TICKS_PER_SECOND)
#define PLAYER_SHIELD_INITIAL 128
#define PLAYER_HULL_INITIAL 128

typedef struct level_def
{
  int accomplice_spawn_ticks;
  unsigned char accomplice_count;
  unsigned char final_level;
} level_def_t;

int game_flow_run(void);

#endif /* GAME_FLOW_H */
