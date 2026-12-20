#ifndef AI_H
#define AI_H

#include "entity.h"
#include "math3d.h"

/* Returns SHIP_WEAPON_* for an aimed shot request, or SHIP_WEAPON_NONE.
 * The caller applies weapon-specific damage, effects or projectile launch. */
int ai_update(entity_t *e, int delta, const v3d_t *eye_pos);

#endif /* AI_H */
