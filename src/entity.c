#include <string.h>
#include <stdlib.h>

#include "entity.h"
#include "math3d.h"

entity_t g_ships[ENTITY_SHIP_COUNT];

/* Cold path: the suspect is known by slot, the boat by mesh. */
static unsigned char entity_spawn_health(const entity_t *entity)
{
    if (entity == &g_ships[ENTITY_SUSPECT_INDEX])
        return ENTITY_SUSPECT_HEALTH;
    if (entity->mesh == &g_mesh_assets[MESH_MISSILE_BOAT])
        return ENTITY_MISSILE_BOAT_HEALTH;
    return ENTITY_ACCOMPLICE_HEALTH;
}

void entity_init_ships(void)
{
    static const unsigned char ship_meshes[ENTITY_SHIP_COUNT] = {
#ifdef A5000
        /* Duplicate each interceptor so both types double in each wave. */
        MESH_SHIP, MESH_INTERCEPTOR, MESH_INTERCEPTOR,
        MESH_ADVANCED_INTERCEPTOR, MESH_ADVANCED_INTERCEPTOR,
        MESH_INTERCEPTOR, MESH_INTERCEPTOR,
        MESH_ADVANCED_INTERCEPTOR, MESH_ADVANCED_INTERCEPTOR,
        MESH_INTERCEPTOR, MESH_INTERCEPTOR,
        MESH_ADVANCED_INTERCEPTOR, MESH_ADVANCED_INTERCEPTOR,
        MESH_INTERCEPTOR, MESH_INTERCEPTOR,
        MESH_ADVANCED_INTERCEPTOR, MESH_ADVANCED_INTERCEPTOR
#else
        MESH_SHIP, MESH_INTERCEPTOR, MESH_ADVANCED_INTERCEPTOR,
        MESH_INTERCEPTOR, MESH_ADVANCED_INTERCEPTOR, MESH_INTERCEPTOR,
        MESH_ADVANCED_INTERCEPTOR, MESH_INTERCEPTOR, MESH_ADVANCED_INTERCEPTOR,
        MESH_INTERCEPTOR
#endif
    };
    int i;
    for (i = 0; i < ENTITY_SHIP_COUNT; ++i)
    {
        g_ships[i].mesh = &g_mesh_assets[ship_meshes[i]];
        g_ships[i].position = (v3d_t){0, 0, 0};
        g_ships[i].forward = (v3d_t){0, 0, 65536};
        g_ships[i].viewspace_pos = (v3d_t){0, 0, 0};
        set_identity(&g_ships[i].model_mat);
        memset(&g_ships[i].model_view, 0, sizeof(g_ships[i].model_view));
        g_ships[i].next_in_bucket = NULL;
        g_ships[i].roll_per_frame = 0;
        g_ships[i].pitch_per_frame = 0;
        g_ships[i].death_timer = 0;
        g_ships[i].cull = -1;
        g_ships[i].screen_pos = -1;
        g_ships[i].bucket = -1;
        g_ships[i].shoot_timer = g_ships[i].mesh->fire_interval - 1;
        g_ships[i].life_state = ENTITY_LIFE_ALIVE;
        g_ships[i].health = entity_spawn_health(&g_ships[i]);
    }
}

/* g_ships survives the warp scene. Snapshot only live accomplices before
 * resetting transient state; fresh reinforcements occupy the first slots. */
int entity_prepare_level(int carry_survivors, int new_accomplices)
{
    const mesh_asset_t *survivor_mesh[ENTITY_SHIP_COUNT - 1];
    unsigned char survivor_health[ENTITY_SHIP_COUNT - 1];
    int count;
    int i;
    int slot;

    count = 0;
    if (carry_survivors)
    {
        for (i = 1; i < ENTITY_SHIP_COUNT; ++i)
        {
            if (g_ships[i].life_state == ENTITY_LIFE_ALIVE &&
                g_ships[i].health != 0)
            {
                survivor_mesh[count] = g_ships[i].mesh;
                survivor_health[count] = g_ships[i].health;
                ++count;
            }
        }
    }
    if (new_accomplices < 0 ||
        new_accomplices > ENTITY_SHIP_COUNT - 1 - count)
        return -1;

    entity_init_ships();
    for (i = 1; i < ENTITY_SHIP_COUNT; ++i)
    {
        g_ships[i].speed = 0;
        g_ships[i].health = 0;
        g_ships[i].life_state = ENTITY_LIFE_INACTIVE;
    }
    for (i = 0; i < count; ++i)
    {
        slot = 1 + new_accomplices + i;
        g_ships[slot].mesh = survivor_mesh[i];
        g_ships[slot].shoot_timer = survivor_mesh[i]->fire_interval - 1;
        g_ships[slot].health = survivor_health[i];
    }
    return count;
}

/* Repair fixed-point rotation drift after roll/pitch integration.
 * Two normalize() calls dominate cost; stagger slots over four frames,
 * preserving each ship's repair cadence as the active fleet grows. */
static void entity_reorthogonalize(entity_t *entity)
{
    mat43_t *m;
    v3d_t right;
    v3d_t forward;
    v3d_t up;
    fix d;

    m = &entity->model_mat;

    right.x = m->m11;
    right.y = m->m21;
    right.z = m->m31;

    forward.x = m->m13;
    forward.y = m->m23;
    forward.z = m->m33;

    normalize(&forward);
    d = dot_product(&right, &forward);
    right.x -= fixmult(d, forward.x);
    right.y -= fixmult(d, forward.y);
    right.z -= fixmult(d, forward.z);
    normalize(&right);
    up = cross_product_v3d(&forward, &right);

    m->m11 = right.x;
    m->m21 = right.y;
    m->m31 = right.z;

    m->m12 = up.x;
    m->m22 = up.y;
    m->m32 = up.z;

    m->m13 = forward.x;
    m->m23 = forward.y;
    m->m33 = forward.z;

    entity->forward = forward;
}

void entity_update_ship(entity_t *entity, int delta, int frame_tick)
{
    mat43_t *m;
    fix step;
    fix a;
    int rotated;

    m = &entity->model_mat;
    step = entity->speed * delta;
    rotated = 0;

    entity->position.x -= fixmult(m->m13, step);
    entity->position.y -= fixmult(m->m23, step);
    entity->position.z -= fixmult(m->m33, step);

    if (entity->roll_per_frame != 0) {
        a = fixsin(entity->roll_per_frame * delta);

        m->m12 -= fixmult(a, m->m11);
        m->m22 -= fixmult(a, m->m21);
        m->m32 -= fixmult(a, m->m31);

        m->m11 += fixmult(a, m->m12);
        m->m21 += fixmult(a, m->m22);
        m->m31 += fixmult(a, m->m32);
        rotated = 1;
    }

    if (entity->pitch_per_frame != 0) {
        a = fixsin(entity->pitch_per_frame * delta);

        m->m12 += fixmult(a, m->m13);
        m->m22 += fixmult(a, m->m23);
        m->m32 += fixmult(a, m->m33);

        m->m13 -= fixmult(a, m->m12);
        m->m23 -= fixmult(a, m->m22);
        m->m33 -= fixmult(a, m->m32);
        rotated = 1;
    }

    /* Repair each rotating ship every four frames. At full capacity, up to
     * three slots (five on A5000) share a phase; no work for idle ships. */
    if (rotated &&
        (((int)(entity - g_ships) & 3) == (frame_tick & 3)))
    {
        entity_reorthogonalize(entity);
    }
    else
    {
        entity->forward.x = m->m13;
        entity->forward.y = m->m23;
        entity->forward.z = m->m33;
    }
}

void entity_set_spawn_ahead_of_camera(entity_t *entity, const v3d_t *eye_pos, const v3d_t *cam_forward)
{
    entity->position.x = eye_pos->x + fixmult(cam_forward->x, 200 << 16);
    entity->position.y = eye_pos->y + fixmult(cam_forward->y, 200 << 16);
    entity->position.z = eye_pos->z + fixmult(cam_forward->z, 200 << 16);
    entity->position.x += RAND_RANGE(50 << 16);
    entity->position.y += RAND_RANGE(50 << 16);
    entity->position.z += RAND_RANGE(50 << 16);
    set_identity(&entity->model_mat);
    entity->speed = (1 << 16) >> entity->mesh->speed_shift;
    entity->forward.x = entity->model_mat.m13;
    entity->forward.y = entity->model_mat.m23;
    entity->forward.z = entity->model_mat.m33;
    entity->shoot_timer = entity->mesh->fire_interval - 1;
    entity->health = entity_spawn_health(entity);
    entity->death_timer = 0;
    entity->screen_pos = -1;
    entity->life_state = ENTITY_LIFE_ALIVE;
}
