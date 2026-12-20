#ifndef ENTITY_H
#define ENTITY_H

#include "meshes.h"

/* Suspect plus every escort surviving the four-level campaign. */
#ifdef A5000
#define ENTITY_SHIP_COUNT 17 /* 1 + 0 + 4 + 6 + 6 */
#else
#define ENTITY_SHIP_COUNT 10
#endif
#define ENTITY_SUSPECT_INDEX 0
#define ENTITY_SUSPECT_HEALTH 6
#define ENTITY_ACCOMPLICE_HEALTH 4
#define ENTITY_MISSILE_BOAT_HEALTH (3 * ENTITY_ACCOMPLICE_HEALTH)

/* Initial value for death_timer: first-frame offset into exploding_model (full int, not a bit). */
#define ENTITY_DEATH_BLAST_INITIAL 1

/* Sim / render gate: single byte replaces former ai_pad + redundant health|timer checks. */
#define ENTITY_LIFE_ALIVE  0
#define ENTITY_LIFE_DYING  1 /* death_timer accumulates until explosion ends */
#define ENTITY_LIFE_DEAD   2
#define ENTITY_LIFE_INACTIVE 3 /* reserved slot not yet present in encounter */

/* Render detail picked from the projected bounding radius. Zero is the full
 * mesh so a zeroed entity renders as before. */
#define ENTITY_LOD_FULL 0
#define ENTITY_LOD_MESH 1 /* mesh->lod when the asset has one */
#define ENTITY_LOD_DOT  2 /* a radius-1 disc at the projected centre */

typedef struct entity entity_t;

struct entity
{
    const mesh_asset_t *mesh;
    v3d_t position;
    v3d_t forward;
    v3d_t viewspace_pos; /* cached each frame for radar + render */
    mat43_t model_mat;
    mat43_t model_view;
    entity_t *next_in_bucket;
    fix speed;
    fix roll_per_frame;
    fix pitch_per_frame;
    int death_timer;       /* >0 while DYING: blast offset (same units as old global blast) */
    short cull;            /* -1 off-screen/behind, 0 fully on-screen, 1 partial clip */
    short bucket;          /* tz bucket index, or -1 if not in render queue */
    short shoot_timer;     /* ready below zero; mesh->fire_interval - 1 reload */
    unsigned char life_state; /* ENTITY_LIFE_* */
    unsigned char health;     /* hits remaining; meaningful when life_state == ALIVE */
    unsigned char lod;        /* ENTITY_LOD_*; chosen by entity_prepass from screen radius */
    int screen_pos;        /* y:16 | x:16; -1 when centre is not in the playfield */
};

extern entity_t g_ships[ENTITY_SHIP_COUNT];

void entity_init_ships(void);
/* Cold level setup. Returns carried count, or -1 if the pool cannot fit. */
int entity_prepare_level(int carry_survivors, int new_accomplices);
void entity_update_ship(entity_t *entity, int delta, int frame_tick);
void entity_set_spawn_ahead_of_camera(entity_t *entity, const v3d_t *eye_pos, const v3d_t *cam_forward);

#endif /* ENTITY_H */
