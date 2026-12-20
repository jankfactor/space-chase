#include <string.h>

#include "missile.h"
#include "missile_tables.h"

missile_t g_missiles[MISSILE_TOTAL_COUNT];

/* A single collision target avoids owner checks inside the shared flight
 * loop. The player has a two-unit collision radius and no rendered mesh. */
static const mesh_asset_t g_player_target_mesh = {
    NULL, 0, NULL, 0, 2 << 16, 0, NULL, 0, 0, 0, 0, SHIP_WEAPON_NONE, 0, 0,
    0, NULL, NULL, NULL, 0, NULL, 0, NULL, NULL, 0, NULL
};
static entity_t g_player_target;

/* Scale before squaring: at most three 8-bit component squares. Table
 * normalisation has no divide/sqrt and keeps speed within about 1 percent.
 * Zero is preserved; callers handle coincident targets before steering. */
static void missile_normalize(v3d_t *v)
{
    unsigned int magnitude;
    unsigned int a;
    unsigned int square;
    int shift;
    int x, y, z;
    int inverse;

    x = v->x;
    y = v->y;
    z = v->z;
    magnitude = x < 0 ? 0u - (unsigned int)x : (unsigned int)x;
    a = y < 0 ? 0u - (unsigned int)y : (unsigned int)y;
    if (a > magnitude)
        magnitude = a;
    a = z < 0 ? 0u - (unsigned int)z : (unsigned int)z;
    if (a > magnitude)
        magnitude = a;
    if (magnitude == 0)
        return;

    shift = 0;
    if (magnitude >= 16777216u) { magnitude >>= 16; shift += 16; }
    if (magnitude >= 65536u) { magnitude >>= 8; shift += 8; }
    if (magnitude >= 4096u) { magnitude >>= 4; shift += 4; }
    if (magnitude >= 1024u) { magnitude >>= 2; shift += 2; }
    if (magnitude >= 512u) { magnitude >>= 1; ++shift; }
    if (magnitude >= 256u) { magnitude >>= 1; ++shift; }
    x >>= shift;
    y >>= shift;
    z >>= shift;
    while (magnitude < 128u)
    {
        magnitude *= 2;
        x *= 2;
        y *= 2;
        z *= 2;
    }
    square = (unsigned int)(x * x + y * y + z * z);
    if (square >= 65536u)
    {
        x >>= 1;
        y >>= 1;
        z >>= 1;
        square = (unsigned int)(x * x + y * y + z * z);
    }
    inverse = missile_inv_sqrt[square >> 8];
    v->x = x * inverse;
    v->y = y * inverse;
    v->z = z * inverse;
}

/* A stable perpendicular, including vertical flight and the 180-degree
 * steering case. The heading and model both use local +Z as the nose. */
static void missile_right(const v3d_t *heading, v3d_t *right)
{
    if (heading->y > 60000 || heading->y < -60000)
    {
        right->x = 0;
        right->y = -heading->z;
        right->z = heading->y;
    }
    else
    {
        right->x = heading->z;
        right->y = 0;
        right->z = -heading->x;
    }
    missile_normalize(right);
}

/* Relative-motion segment against a sphere at the origin. Axis rejection
 * makes distant flight cheap. Only nearby segments need the closest-point
 * calculation. 16-bit division by shift/subtract avoids a software divide.
 * Scaling bounds all products to signed 32 bits; three radius units cover
 * rounding conservatively (normally 3/256 world unit). */
static int missile_swept_hit(const v3d_t *start, const v3d_t *end, fix radius)
{
    v3d_t a;
    v3d_t b;
    int x, y, z;
    int length2;
    int dot;
    int fraction;
    int bit;
    int r;
    unsigned int extent;
    unsigned int n;
    int shift;

    a = *start;
    b = *end;
    if ((a.x > radius && b.x > radius) ||
        (a.x < -radius && b.x < -radius) ||
        (a.y > radius && b.y > radius) ||
        (a.y < -radius && b.y < -radius) ||
        (a.z > radius && b.z > radius) ||
        (a.z < -radius && b.z < -radius))
        return 0;

    extent = (unsigned int)radius;
#define MISSILE_EXTENT(c) \
    n = (c) < 0 ? 0u - (unsigned int)(c) : (unsigned int)(c); \
    if (n > extent) extent = n
    MISSILE_EXTENT(a.x);
    MISSILE_EXTENT(a.y);
    MISSILE_EXTENT(a.z);
    MISSILE_EXTENT(b.x);
    MISSILE_EXTENT(b.y);
    MISSILE_EXTENT(b.z);
#undef MISSILE_EXTENT
    shift = 8;
    extent >>= 8;
    while (extent > 4095u)
    {
        extent >>= 1;
        ++shift;
    }
    a.x = (a.x >> shift) + ((a.x >> (shift - 1)) & 1);
    a.y = (a.y >> shift) + ((a.y >> (shift - 1)) & 1);
    a.z = (a.z >> shift) + ((a.z >> (shift - 1)) & 1);
    b.x = (b.x >> shift) + ((b.x >> (shift - 1)) & 1);
    b.y = (b.y >> shift) + ((b.y >> (shift - 1)) & 1);
    b.z = (b.z >> shift) + ((b.z >> (shift - 1)) & 1);
    r = (radius >> shift) + 3;
    x = b.x - a.x;
    y = b.y - a.y;
    z = b.z - a.z;
    dot = -(a.x * x + a.y * y + a.z * z);
    length2 = x * x + y * y + z * z;
    if (dot <= 0)
        return a.x * a.x + a.y * a.y + a.z * a.z <= r * r;
    if (dot >= length2)
        return b.x * b.x + b.y * b.y + b.z * b.z <= r * r;

    fraction = 0;
    for (bit = 0; bit < 16; ++bit)
    {
        dot *= 2;
        fraction *= 2;
        if (dot >= length2)
        {
            dot -= length2;
            ++fraction;
        }
    }
    x = a.x + ((x * fraction + 32768) >> 16);
    y = a.y + ((y * fraction + 32768) >> 16);
    z = a.z + ((z * fraction + 32768) >> 16);
    return x * x + y * y + z * z <= r * r;
}

void missile_reset(void)
{
    int i;

    memset(g_missiles, 0, sizeof(g_missiles));
    for (i = 0; i < MISSILE_TOTAL_COUNT; ++i)
    {
        g_missiles[i].body.mesh = &g_mesh_assets[MESH_MISSILE];
        g_missiles[i].body.life_state = ENTITY_LIFE_INACTIVE;
    }
    g_player_target.mesh = &g_player_target_mesh;
    g_player_target.life_state = ENTITY_LIFE_ALIVE;
}

int missile_launch(entity_t *target, const v3d_t *eye,
                   const v3d_t *forward, const v3d_t *up)
{
    missile_t *m;
    int i;

    if (target == 0 || target->life_state != ENTITY_LIFE_ALIVE)
        return 0;
    for (i = 0; i < MISSILE_COUNT; ++i)
    {
        m = &g_missiles[i];
        if (m->body.life_state == ENTITY_LIFE_ALIVE)
            continue;
        m->target = target;
        m->target_previous = target->position;
        m->body.position.x = eye->x + forward->x * 8 - up->x * 2;
        m->body.position.y = eye->y + forward->y * 8 - up->y * 2;
        m->body.position.z = eye->z + forward->z * 8 - up->z * 2;
        m->body.forward = *forward;
        missile_normalize(&m->body.forward);
        m->body.life_state = ENTITY_LIFE_ALIVE;
        return 1;
    }
    return 0;
}

int enemy_missile_launch(const entity_t *ship, const v3d_t *eye)
{
    missile_t *m;
    int i;

    if (ship->life_state != ENTITY_LIFE_ALIVE)
        return 0;
    for (i = MISSILE_COUNT; i < MISSILE_TOTAL_COUNT; ++i)
    {
        m = &g_missiles[i];
        if (m->body.life_state == ENTITY_LIFE_ALIVE)
            continue;
        g_player_target.position = *eye;
        m->target = &g_player_target;
        m->target_previous = *eye;
        /* Ships fly along local -Z; missiles fly along their own +Z. */
        m->body.forward.x = -ship->model_mat.m13;
        m->body.forward.y = -ship->model_mat.m23;
        m->body.forward.z = -ship->model_mat.m33;
        missile_normalize(&m->body.forward);
        m->body.position.x = ship->position.x + m->body.forward.x * 8;
        m->body.position.y = ship->position.y + m->body.forward.y * 8;
        m->body.position.z = ship->position.z + m->body.forward.z * 8;
        m->body.shoot_timer = ENEMY_MISSILE_LIFETIME;
        m->body.life_state = ENTITY_LIFE_ALIVE;
        return 1;
    }
    return 0;
}

int enemy_missiles_update(int delta, const v3d_t *eye)
{
    missile_t *m;
    int i;
    int hits;

    g_player_target.position = *eye;
    hits = 0;
    for (i = MISSILE_COUNT; i < MISSILE_TOTAL_COUNT; ++i)
    {
        m = &g_missiles[i];
        if (m->body.life_state != ENTITY_LIFE_ALIVE)
            continue;
        /* Bound active flight time and work when a missile misses. */
        if (delta >= m->body.shoot_timer)
        {
            m->body.life_state = ENTITY_LIFE_INACTIVE;
            m->target = NULL;
            continue;
        }
        m->body.shoot_timer -= (short)delta;
        if (missile_update(m, delta) != NULL)
            ++hits;
    }
    return hits;
}

entity_t *missile_update(missile_t *m, int delta)
{
    entity_t *target;
    v3d_t target_pos;
    v3d_t target_step;
    v3d_t ideal;
    v3d_t a;
    v3d_t b;
    fix radius;
    fix reciprocal;
    int ticks;

    if (m->body.life_state != ENTITY_LIFE_ALIVE)
        return 0;
    target = m->target;
    if (target->life_state != ENTITY_LIFE_ALIVE)
    {
        m->body.life_state = ENTITY_LIFE_INACTIVE;
        m->target = 0;
        return 0;
    }
    if (delta == 0)
        return 0;

    target_pos = m->target_previous;
    target_step.x = target->position.x - target_pos.x;
    target_step.y = target->position.y - target_pos.y;
    target_step.z = target->position.z - target_pos.z;
    if (delta != 1)
    {
        reciprocal = one_over_table[delta];
        /* Split Q16 product: retain the fractional reciprocal at long
         * frame deltas without 64-bit multiply helpers or overflow. */
#define MISSILE_SCALE_STEP(c) \
        (c) = ((c) >> 16) * reciprocal + \
              (int)((((unsigned int)(c) & 65535u) * \
                     (unsigned int)reciprocal) >> 16)
        MISSILE_SCALE_STEP(target_step.x);
        MISSILE_SCALE_STEP(target_step.y);
        MISSILE_SCALE_STEP(target_step.z);
#undef MISSILE_SCALE_STEP
    }
    radius = target->mesh->detection_radius + MISSILE_HIT_RADIUS;
    for (ticks = delta; ticks != 0; --ticks)
    {
        a.x = m->body.position.x - target_pos.x;
        a.y = m->body.position.y - target_pos.y;
        a.z = m->body.position.z - target_pos.z;
        if (ticks == 1)
            target_pos = target->position;
        else
        {
            target_pos.x += target_step.x;
            target_pos.y += target_step.y;
            target_pos.z += target_step.z;
        }
        ideal.x = target_pos.x - m->body.position.x;
        ideal.y = target_pos.y - m->body.position.y;
        ideal.z = target_pos.z - m->body.position.z;
        missile_normalize(&ideal);
        /* Normalised lerp cannot turn out of exact antiparallel alignment.
         * Choose a perpendicular briefly to seed the turn, retaining lock. */
        if (dot_product(&ideal, &m->body.forward) < -64512)
            missile_right(&m->body.forward, &ideal);
        m->body.forward.x += (ideal.x - m->body.forward.x) >> MISSILE_TURN_SHIFT;
        m->body.forward.y += (ideal.y - m->body.forward.y) >> MISSILE_TURN_SHIFT;
        m->body.forward.z += (ideal.z - m->body.forward.z) >> MISSILE_TURN_SHIFT;
        missile_normalize(&m->body.forward);
        m->body.position.x += m->body.forward.x * MISSILE_SPEED;
        m->body.position.y += m->body.forward.y * MISSILE_SPEED;
        m->body.position.z += m->body.forward.z * MISSILE_SPEED;
        b.x = m->body.position.x - target_pos.x;
        b.y = m->body.position.y - target_pos.y;
        b.z = m->body.position.z - target_pos.z;
        if (missile_swept_hit(&a, &b, radius))
        {
            m->body.life_state = ENTITY_LIFE_INACTIVE;
            m->target = 0;
            return target;
        }
    }
    m->target_previous = target->position;
    return 0;
}

void missile_orient(missile_t *m)
{
    v3d_t right;
    v3d_t up;
    const v3d_t *forward;
    mat43_t *mat;

    forward = &m->body.forward;
    missile_right(forward, &right);
    up = cross_product_v3d(forward, &right);
    mat = &m->body.model_mat;
    mat->m11 = right.x; mat->m12 = up.x; mat->m13 = forward->x;
    mat->m21 = right.y; mat->m22 = up.y; mat->m23 = forward->y;
    mat->m31 = right.z; mat->m32 = up.z; mat->m33 = forward->z;
}
