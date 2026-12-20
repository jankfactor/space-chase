#ifndef MISSILE_H
#define MISSILE_H

#include "entity.h"

#define MISSILE_COUNT 5 /* Slots for the player's entire missile supply. */
#define ENEMY_MISSILE_COUNT 4
#define MISSILE_TOTAL_COUNT (MISSILE_COUNT + ENEMY_MISSILE_COUNT)
#define ENEMY_MISSILE_LIFETIME 500 /* Ten seconds at 50 VSync ticks/second. */
#define MISSILE_SPEED 2
#define MISSILE_TURN_SHIFT 5 /* Larger shifts give gentler steering. */
#define MISSILE_HIT_RADIUS (1 << 16)

typedef struct missile
{
    entity_t body;
    entity_t *target;
    v3d_t target_previous;
} missile_t;

extern missile_t g_missiles[MISSILE_TOTAL_COUNT];

void missile_reset(void);
int missile_launch(entity_t *target, const v3d_t *eye,
                   const v3d_t *forward, const v3d_t *up);
int enemy_missile_launch(const entity_t *ship, const v3d_t *eye);
/* Update existing enemy missiles before launching this frame's requests.
 * Returns the number of player impacts; never touches the player's slots. */
int enemy_missiles_update(int delta, const v3d_t *eye);
/* delta is the OS_Byte VSync delta, 0..255. Returns a struck ship once;
 * the caller applies its death immediately, before updating the next slot. */
entity_t *missile_update(missile_t *missile, int delta);
void missile_orient(missile_t *missile);

#endif
