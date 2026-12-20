#include "ai.h"
#include "entity.h"
#include "math3d.h"

/* Right-shift applied to fixed-point local projection to yield a steer rate */
#define AI_STEER_SHIFT 19
/* Stop banking only when lateral miss is below one world unit. */
#define AI_RIGHT_DEADBAND (1 << 16)
/* Aim cone test uses squared local components; shift first to avoid overflow. */
#define AI_AIM_SQUARE_SHIFT 15
/* lateral^2 <= forward^2 >> 4 gives roughly a 14 degree nose cone. */
#define AI_AIM_CONE_SHIFT 4
/* Direct pursuit closes 1/256 of the remaining gap per AI tick. */
#define AI_CHASE_CONE_SHIFT 2
#define AI_CHASE_LERP_SHIFT 8

/*
 * Elite-style steering: bank around the forward axis until the desired
 * direction is above the ship, then pitch up to pull the nose onto it.
 * The ship has no yaw, so all heading change is achieved by a coordinated
 * roll-then-pitch.
 *
 * Use the live world-space target vector rather than cached render prepass
 * data. ai_update runs before this frame's entity_prepass, so model_view and
 * viewspace_pos can be one player move out of date and can drive stable death
 * loops. The model matrix rotation is the live ship orientation; roll and
 * pitch are integrated directly into it by entity_update_ship.
 *
 * Local frame (columns of model_mat rotation block):
 *   right   = (m11, m21, m31)
 *   up      = (m12, m22, m32)
 *   forward = (m13, m23, m33)
 * Steering signs (entity_update_ship applies local roll/pitch deltas):
 *   roll_per_frame  ~ -sign(right_dot) * (|right_dot| >> SHIFT)
 *                              bank desired direction toward ship-up
 *   pitch_per_frame =  mesh->pitch_max     always pull up once aligned
 */
static int ai_step_steer(entity_t *e, const v3d_t *eye_pos)
{
    fix right_dot, up_dot, forward_dot;
    fix abs_right, abs_up, roll_step;
    fix nose_dot;
    fix aim_right, aim_up, aim_forward;
    int lateral_sq, forward_sq, fired;
    fix tx, ty, tz;
    const mat43_t *m = &e->model_mat;
    const mesh_asset_t *asset = e->mesh;

    fired = SHIP_WEAPON_NONE;
    tx = eye_pos->x - e->position.x;
    ty = eye_pos->y - e->position.y;
    tz = eye_pos->z - e->position.z;

    right_dot = fixmult(tx, m->m11) + fixmult(ty, m->m21) + fixmult(tz, m->m31);
    up_dot = fixmult(tx, m->m12) + fixmult(ty, m->m22) + fixmult(tz, m->m32);
    forward_dot = fixmult(tx, m->m13) + fixmult(ty, m->m23) + fixmult(tz, m->m33);

    abs_right = right_dot < 0 ? -right_dot : right_dot;

    /* Ships move along -forward column; test the nose cone, not the tail cone. */
    nose_dot = -forward_dot;
    if (e->shoot_timer < 0 && nose_dot > 0 &&
        nose_dot < (1 << asset->fire_range_shift))
    {
        aim_right = right_dot >> AI_AIM_SQUARE_SHIFT;
        aim_up = up_dot >> AI_AIM_SQUARE_SHIFT;
        aim_forward = nose_dot >> AI_AIM_SQUARE_SHIFT;
        lateral_sq = aim_right * aim_right + aim_up * aim_up;
        forward_sq = aim_forward * aim_forward;
        if (forward_sq > 0 && lateral_sq <= (forward_sq >> AI_AIM_CONE_SHIFT))
        {
            e->shoot_timer = asset->fire_interval - 1;
            fired = asset->weapon;
        }
    }

    /* Once the player is within the ship's broad vertical capture band,
     * stop rotating and pull directly toward the live player position.  The
     * band intentionally ignores horizontal error: this play-tuned pursuit
     * keeps enemies engaged instead of making repeated wide passes.  All
     * tests and corrections are shifts, and zero rotation also avoids the
     * matrix integration and periodic normalization in entity_update_ship. */
    abs_up = up_dot < 0 ? -up_dot : up_dot;
    if (abs_up < (nose_dot >> AI_CHASE_CONE_SHIFT))
    {
        int speed_shift = asset->speed_shift;

        /* Reuse the >>8 target components already needed by fixmult. */
        e->position.x += (tx >> AI_CHASE_LERP_SHIFT) >> speed_shift;
        e->position.y += (ty >> AI_CHASE_LERP_SHIFT) >> speed_shift;
        e->position.z += (tz >> AI_CHASE_LERP_SHIFT) >> speed_shift;
        e->roll_per_frame = 0;
        e->pitch_per_frame = 0;
        return fired;
    }

    if (abs_right == 0 && up_dot == 0)
    {
        e->roll_per_frame = 0;
        e->pitch_per_frame = forward_dot > 0 ? asset->pitch_max : 0;
        return fired;
    }

    /*
     * Bank to align then pull. The previous version had two
     * near-alignment hazards that produced a "rotates away when pointed at us"
     * symptom:
     *   1. An "abs_right == 0 => roll = AI_STEER_MAX" kick-out fallback. Once
     *      the ship was on-axis it would spin at full rate just because the
     *      lateral projection landed at exactly zero. Keep the kick only for
     *      the inverted case where target is below ship-up and there is no
     *      sideways error to choose a roll direction.
     *   2. A proportional "close enough" cone accepts a miss line near the
     *      player, so ships fly through a nearby point instead of the player.
     *   3. The signed shift "-(right_dot >> N)" is asymmetric near zero in C:
     *      a tiny negative right_dot produces a step of +1 while a tiny
     *      positive one produces 0, biasing the ship into a one-sided drift
     *      even with no real misalignment.
     * Shift the magnitude of abs_right (always non-negative) and re-apply the
     * sign; that gives symmetric round-to-zero behaviour. Once a correction is
     * needed, keep at least one tick of roll so the last few units do not
     * quantize to zero.
     */
    if (up_dot <= 0 || abs_right > AI_RIGHT_DEADBAND)
    {
        int roll_max = asset->roll_max;

        roll_step = abs_right >> AI_STEER_SHIFT;
        if (roll_step == 0)
        {
            roll_step = up_dot < 0 ? roll_max : 1;
        }
        /* Clamp the nonnegative magnitude once, then restore its sign. */
        if (roll_step > roll_max)
            roll_step = roll_max;
        if (right_dot >= 0)
        {
            roll_step = -roll_step;
        }
        e->roll_per_frame = roll_step;
        e->pitch_per_frame = 0;
    }
    else
    {
        e->roll_per_frame = 0;
        e->pitch_per_frame = asset->pitch_max;
    }
    return fired;
}

/*
 * Per-ship pursuit tick.  Call once per frame, before entity_update_ship.
 * Encounter-specific behaviour is selected by the game loop: disabled and
 * escaping suspects do not enter this path, so every ship that does enter can
 * take the same direct pursuit path without a per-entity state or dispatch.
 */
int ai_update(entity_t *e, int delta, const v3d_t *eye_pos)
{
    if (e->shoot_timer >= 0)
    {
        e->shoot_timer -= (short)delta;
    }

    return ai_step_steer(e, eye_pos);
}
