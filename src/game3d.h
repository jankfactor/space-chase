#ifndef GAME3D_H
#define GAME3D_H

#include "game_flow.h"

/* Reset campaign resources before the first mission/warp HUD is drawn. */
void game3d_new_game(void);
int game3d_run_level(const level_def_t *level, int level_index);
/* Call after scene HUD blits; clears spent missile icons on both banks. */
void game3d_restore_missile_hud(void);

#endif /* GAME3D_H */
