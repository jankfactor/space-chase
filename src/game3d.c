#include <kernel.h>
#include <stdlib.h>
#include <swis.h>

#include "ai.h"
#include "asmdefs.h"
#include "entity.h"
#include "font.h"
#include "game3d.h"
#include "intercom.h"
#include "math3d.h"
#include "missile.h"
#include "render.h"
#include "utils.h"

#define ENTITY_BUCKETS 64
#define TZ_BUCKET_SHIFT 18
#define INTERCOM_HOLD_TICKS (10 * 30)
#define SUSPECT_ESCAPE_TICKS GAME_TICKS_PER_SECOND
#define SHIP_TRANSITION_TICKS (GAME_TICKS_PER_SECOND >> 2)
#define PLAYER_STATUS_PIXEL_SHIFT 2
#define PLAYER_HIT_SHIFT 3
#define PLAYER_HIT_DAMAGE (1 << PLAYER_HIT_SHIFT)
#define ENEMY_MISSILE_HIT_COUNT 10 /* 80 shield/hull damage per impact. */
#define PLAYER_SHIELD_RECHARGE_FRAMES 500
#define PLAYER_SPEED_PIXEL_SHIFT 12
#define PLAYER_MISSILES_INITIAL MISSILE_COUNT

#define ENCOUNTER_ACTIVE            0
#define ENCOUNTER_SUSPECT_ESCAPING  1
#define ENCOUNTER_SUSPECT_JUMPED    2
#define ENCOUNTER_SUSPECT_DISABLED  3
#define ENCOUNTER_SUSPECT_DYING     4
#define ENCOUNTER_VICTORY_MESSAGE   5

extern int *screen_start;

static entity_t *g_entity_bucket_heads[ENTITY_BUCKETS];
/* Background scenery: camera-relative offset (skybox), never in g_ships. */
static entity_t g_station;
static unsigned char g_player_shield = PLAYER_SHIELD_INITIAL;
static unsigned char g_player_hull = PLAYER_HULL_INITIAL;
static unsigned char g_player_missiles = PLAYER_MISSILES_INITIAL;
static int g_player_shield_recharge;

enum game_message_id
{
  GAME_MSG_LEVEL_ONE,
  GAME_MSG_SUSPECT_ESCAPE_WARNING,
  GAME_MSG_SUSPECT_DISABLED,
  GAME_MSG_SECURE_ARREST_SITE,
  GAME_MSG_SUSPECT_JUMPED,
  GAME_MSG_ACCOMPLICE_ARRIVAL,
  GAME_MSG_WRECKING_CREW_ARRIVAL,
  GAME_MSG_MISSION_FAILED,
  GAME_MSG_VICTORY,
  GAME_MSG_COUNT
};

static const char *const g_game_messages[GAME_MSG_COUNT] = {
    "\"CATCH ME IF YOU CAN, SPACEFUZZ!\"",
    "\"GAH! ANOTHER SHOT I'M OUTTA HERE...\"",
    "\"STOP!! ANOTHER SHOT AND YOU'LL BLOW MY ENGINE!\"",
    "SUSPECT DETAINED, ELIMINATE ACCOMPLICES TO SECURE ARREST SITE.",
    "SUSPECT HAS JUMPED. TRACKING... LOCATED... PREPARE TO JUMP",
    "WE'RE HERE BOSS!!! WE'LL GET HIM OFF YOUR TAIL.",
    "THE WRECKING CREW IS HERE!! MISSILES AHOY!",
    "MISSION FAILED: SUSPECT DESTROYED.",
    "CONGRATULATIONS! ALL ACCOMPLICES DESTROYED."};

static void draw_ship_transition_blast(const entity_t *entity)
{
  v3d_t center;

  if (entity->viewspace_pos.z <= 0)
    return;

  center.x = entity->viewspace_pos.x;
  center.y = entity->viewspace_pos.y;
  center.z = entity->viewspace_pos.z;
  project_vertex((int)&center);
  fill_circle_clipped(center.x, center.y, rand() % 50 + 30,
                      128 + rand() % 128);
}

/* Shot-only path: one random word and screen-space vertices, no projection. */
static void draw_enemy_laser(int screen_pos)
{
  v3d_t beam[3];
  unsigned int random;
  int edge;
  int start;
  int x;
  int y;

  x = screen_pos & 65535;
  y = screen_pos >> 16;
  random = (unsigned int)rand();
  beam[0].x = x;
  beam[0].y = y;
  beam[0].z = beam[1].z = beam[2].z = 0;

  if ((random & 2) == 0)
  {
    edge = (random & 1) ? PLAYFIELD_RIGHT_EXCL : PLAYFIELD_X0;
    /* An opposite edge avoids a degenerate beam from a border centre. */
    if (x < PLAYFIELD_X0 + 8)
      edge = PLAYFIELD_RIGHT_EXCL;
    else if (x > PLAYFIELD_RIGHT_EXCL - 8)
      edge = PLAYFIELD_X0;
    start = y + (int)((random >> 2) & 31) - 18;
    start = clamp(start, 0, SCREEN_H - 4);
    beam[1].x = beam[2].x = edge;
    beam[1].y = start;
    beam[2].y = start + 4;
  }
  else
  {
    /* The filler starts on min_y+1; -1 includes the top visible row. */
    edge = (random & 1) ? SCREEN_H : -1;
    if (y < 8)
      edge = SCREEN_H;
    else if (y > SCREEN_H - 8)
      edge = -1;
    start = x + (int)((random >> 2) & 31) - 18;
    start = clamp(start, PLAYFIELD_X0, PLAYFIELD_RIGHT_EXCL - 4);
    beam[1].x = start;
    beam[2].x = start + 4;
    beam[1].y = beam[2].y = edge;
  }

  /* Shade 31 is the unlit palette colour: solid bright yellow, index 127. */
  fill_edge_lists((unsigned int)beam, (127 << 7) | 31);
}

/* Centre is valid and on-screen. Only edge cases pay for span clipping. */
static void draw_target_box(unsigned char *screen, int screen_pos)
{
  int x;
  int y;
  int left;
  int right;
  int top;
  int bottom;
  int n;
  unsigned char *dst;

  x = (screen_pos & 65535) - 8;
  y = (screen_pos >> 16) - 8;
  if ((unsigned int)(x - PLAYFIELD_X0) <=
          PLAYFIELD_RIGHT_EXCL - PLAYFIELD_X0 - 16 &&
      (unsigned int)y <= SCREEN_H - 16)
  {
    draw_target_box_unclipped(screen + y * SCREEN_STRIDE + x);
    return;
  }

  left = x < PLAYFIELD_X0 ? PLAYFIELD_X0 : x;
  right = x + 15 > PLAYFIELD_RIGHT ? PLAYFIELD_RIGHT : x + 15;
  if (y >= 0)
  {
    dst = screen + y * SCREEN_STRIDE + left;
    for (n = right - left + 1; n != 0; --n)
      *dst++ = 99;
  }
  if (y + 15 < SCREEN_H)
  {
    dst = screen + (y + 15) * SCREEN_STRIDE + left;
    for (n = right - left + 1; n != 0; --n)
      *dst++ = 99;
  }
  top = y + 1 < 0 ? 0 : y + 1;
  bottom = y + 14 >= SCREEN_H ? SCREEN_H - 1 : y + 14;
  if (x >= PLAYFIELD_X0)
  {
    dst = screen + top * SCREEN_STRIDE + x;
    for (n = bottom - top + 1; n != 0; --n)
    {
      *dst = 99;
      dst += SCREEN_STRIDE;
    }
  }
  if (x + 15 <= PLAYFIELD_RIGHT)
  {
    dst = screen + top * SCREEN_STRIDE + x + 15;
    for (n = bottom - top + 1; n != 0; --n)
    {
      *dst = 99;
      dst += SCREEN_STRIDE;
    }
  }
}

/* Hit events are cold; both weapons must take the same encounter/death path. */
static int damage_ship(entity_t *ship, int damage, const level_def_t *level,
                       int *encounter_state, int *escape_remaining)
{
  if (damage >= ship->health)
  {
    ship->health = 0;
    ship->life_state = ENTITY_LIFE_DYING;
    ship->death_timer = ENTITY_DEATH_BLAST_INITIAL;
    if (ship == &g_ships[ENTITY_SUSPECT_INDEX])
    {
      *encounter_state = ENCOUNTER_SUSPECT_DYING;
      intercom_clear_messages();
      intercom_queue_message(g_game_messages[GAME_MSG_MISSION_FAILED],
                             INTERCOM_HOLD_TICKS, INTERCOM_PRIORITY);
    }
    return 1;
  }

  ship->health -= (unsigned char)damage;
  if (ship != &g_ships[ENTITY_SUSPECT_INDEX])
    return 0;

  if (ship->health == 2 && !level->final_level)
    intercom_queue_message(g_game_messages[GAME_MSG_SUSPECT_ESCAPE_WARNING],
                           INTERCOM_HOLD_TICKS, INTERCOM_PRIORITY);
  else if (ship->health == 1)
  {
    if (level->final_level)
    {
      ship->speed = 0;
      ship->roll_per_frame = 0;
      ship->pitch_per_frame = 0;
      *encounter_state = ENCOUNTER_SUSPECT_DISABLED;
      intercom_clear_messages();
      intercom_queue_message(g_game_messages[GAME_MSG_SUSPECT_DISABLED],
                             INTERCOM_HOLD_TICKS, INTERCOM_PRIORITY);
      intercom_queue_message(g_game_messages[GAME_MSG_SECURE_ARREST_SITE],
                             INTERCOM_HOLD_TICKS, 0);
    }
    else
    {
      ship->speed = 10 << 16;
      *encounter_state = ENCOUNTER_SUSPECT_ESCAPING;
      *escape_remaining = SUSPECT_ESCAPE_TICKS;
    }
  }
  return 0;
}

void game3d_new_game(void)
{
  g_player_shield = PLAYER_SHIELD_INITIAL;
  g_player_hull = PLAYER_HULL_INITIAL;
  g_player_missiles = PLAYER_MISSILES_INITIAL;
  g_player_shield_recharge = 0;
}

/* Scene setup only: the source HUD bitmap always contains a full loadout. */
void game3d_restore_missile_hud(void)
{
  int i;

  for (i = 0; i < PLAYER_MISSILES_INITIAL - g_player_missiles; ++i)
    clear_player_missile(i);
}

int game3d_run_level(const level_def_t *level, int level_index)
{
  int i;
  int j;
  int si;
  int is_running;
  int roll_rate;
  int pitch_rate;
  int roll_step;
  int pitch_step;
  int cam_dirty;
  int delta;
  int fire_rate;
  int player_speed;
  int flash;
  int ship_count;
  int carried_accomplices;
  int accomplice_spawn_remaining;
  int suspect_escape_remaining;
  int encounter_state;
  int accomplices_spawned;
  int all_accomplices_dead;
  int target_key_was_down;
  int target_indicator_active;
  int target_hull_shown; /* health last drawn in the HUD slot; -1 is empty */
  int missile_key_was_down;
  int station_pitch;
  int station_heading;
  int station_spin;
  unsigned int enemy_shots;
  unsigned int enemy_missile_shots;
  unsigned int keys;
  int ship_transition_remaining[ENTITY_SHIP_COUNT];
  unsigned char *ptr;
  entity_t *hit_flash_target;
  entity_t *target;
  v3d_t eye_pos;
  v3d_t cam_right;
  v3d_t cam_up;
  v3d_t cam_forward;
  mat43_t mat;
  _kernel_swi_regs regs;

  if (level == 0 || g_player_hull == 0 ||
      level->accomplice_count >= ENTITY_SHIP_COUNT)
    return GAME_STAGE_QUIT;

  i = 0;
  j = 0;
  si = 0;
  is_running = 1;
  roll_rate = 0;
  pitch_rate = 0;
  cam_dirty = 0;
  delta = 1;
  fire_rate = 10;
  player_speed = float2fix(1.f);
  flash = 0;
  carried_accomplices = entity_prepare_level(level_index != 0,
                                             level->accomplice_count);
  if (carried_accomplices < 0)
    return GAME_STAGE_QUIT;
  if (level->final_level)
  {
    /* Two boats plus advanced interceptors; survivors follow fresh escorts. */
    g_ships[1].mesh = &g_mesh_assets[MESH_MISSILE_BOAT];
    g_ships[2].mesh = &g_mesh_assets[MESH_MISSILE_BOAT];
    g_ships[3].mesh = &g_mesh_assets[MESH_ADVANCED_INTERCEPTOR];
    g_ships[4].mesh = &g_mesh_assets[MESH_ADVANCED_INTERCEPTOR];
#ifdef A5000
    g_ships[5].mesh = &g_mesh_assets[MESH_ADVANCED_INTERCEPTOR];
    g_ships[6].mesh = &g_mesh_assets[MESH_ADVANCED_INTERCEPTOR];
#endif
  }
  ship_count = 1 + level->accomplice_count + carried_accomplices;
  accomplice_spawn_remaining = level->accomplice_spawn_ticks;
  suspect_escape_remaining = 0;
  encounter_state = ENCOUNTER_ACTIVE;
  accomplices_spawned = level->accomplice_count == 0;
  all_accomplices_dead = 0;
  ptr = 0;
  hit_flash_target = 0;
  target = 0;
  target_key_was_down = 0;
  target_indicator_active = 0;
  target_hull_shown = -1;
  missile_key_was_down = 0;
  g_flash = 0;

  missile_reset();

  /* Offset ahead of the start view (camera faces -Z). Keep it under ~75
   * units: render_model face depth clamps at ~85, which would break the
   * painter's sort inside the torus. ~40 px on-screen radius. */
  /* Four levels use Stations 1-4 in order. */
  g_station.mesh = &g_mesh_assets[MESH_STATION + level_index];
  g_station.position.x = RAND_RANGE(30 << 16);
  g_station.position.y = RAND_RANGE(20 << 16);
  g_station.position.z = -((55 + rand() % 10) << 16);
  /* Stations are modelled facing +Z, so 0,0 faces the camera. Tilt up to
   * +/-64 of 1024 (~22 degrees) per axis for variety. */
  station_pitch = RAND_RANGE(64);
  station_heading = RAND_RANGE(64);
  station_spin = 0;

  for (i = 0; i < ENTITY_SHIP_COUNT; ++i)
    ship_transition_remaining[i] = 0;

  for (i = 0; i < 2; ++i)
  {
    switch_screen_bank();
    clear_screen(0xFFFFFFFF, 0, 0);
  }

  eye_pos.x = 100 << 16;
  eye_pos.y = 0;
  eye_pos.z = 50 << 16;

  cam_right.x = -int2fix(1);
  cam_right.y = 0;
  cam_right.z = 0;
  cam_up.x = 0;
  cam_up.y = int2fix(1);
  cam_up.z = 0;
  cam_forward.x = 0;
  cam_forward.y = 0;
  cam_forward.z = -int2fix(1);

  set_screen_start_to_current_bank();

  entity_set_spawn_ahead_of_camera(&g_ships[ENTITY_SUSPECT_INDEX], &eye_pos,
                                   &cam_forward);
  ship_transition_remaining[ENTITY_SUSPECT_INDEX] = SHIP_TRANSITION_TICKS;

  /* Survivors arrive with the suspect; preserve damage across the jump. */
  for (i = 1 + level->accomplice_count; i < ship_count; ++i)
  {
    unsigned char health;

    health = g_ships[i].health;
    entity_set_spawn_ahead_of_camera(&g_ships[i], &eye_pos, &cam_forward);
    g_ships[i].health = health;
    ship_transition_remaining[i] = SHIP_TRANSITION_TICKS;
  }

  for (i = 0; i < 2; ++i)
  {
    switch_screen_bank();
    blit_hud();
  }
  draw_player_shield(g_player_shield);
  draw_player_hull(g_player_hull);
  draw_player_speed(player_speed);
  game3d_restore_missile_hud();
  draw_player_target(0);
  draw_target_hull(0);

  intercom_reset();
  if (level_index == 0)
    intercom_queue_message(g_game_messages[GAME_MSG_LEVEL_ONE],
                           INTERCOM_HOLD_TICKS, 0);

  qtm_stop();

  qtm_play_sample(5, 1, 16, 64);
  qtm_play_sample(5, 2, 10, 64);

  /* Prime the VSync counter so the first measured delta cannot inherit an
   * arbitrary value and prematurely expire encounter timers. */
  regs.r[0] = 176;
  regs.r[1] = 0xFF;
  regs.r[2] = 0;
  _kernel_swi(OS_Byte, &regs, &regs);

  while (is_running)
  {
    switch_screen_bank();
    intercom_update((unsigned int)delta);

    keys = game_key_poll();
    if (keys & GAME_KEY_ESCAPE)
      return GAME_STAGE_QUIT;

    /* Rates are per VSync tick; integrate elapsed time after the rate caps.
     * Share the unshifted steps with the screen-space starfield. */
    roll_step = roll_rate * delta;
    pitch_step = pitch_rate * delta;

    {
      const fix alpha = fixsin(roll_step >> 4);
      if (alpha != 0)
      {
        cam_up.x -= fixmult(alpha, cam_right.x);
        cam_up.y -= fixmult(alpha, cam_right.y);
        cam_up.z -= fixmult(alpha, cam_right.z);
        cam_right.x += fixmult(alpha, cam_up.x);
        cam_right.y += fixmult(alpha, cam_up.y);
        cam_right.z += fixmult(alpha, cam_up.z);
        cam_dirty |= alpha;
      }
    }

    {
      const fix beta = fixsin(pitch_step >> 4);
      if (beta != 0)
      {
        cam_up.x -= fixmult(beta, cam_forward.x);
        cam_up.y -= fixmult(beta, cam_forward.y);
        cam_up.z -= fixmult(beta, cam_forward.z);
        cam_forward.x += fixmult(beta, cam_up.x);
        cam_forward.y += fixmult(beta, cam_up.y);
        cam_forward.z += fixmult(beta, cam_up.z);
        cam_dirty |= beta;
      }
    }

    /* Only repair a basis that rotated: the 8-bit normalize/dot is not
     * idempotent, so renormalising a still camera flip-flops some bases
     * between two states (1-3 px jumps on the rotation-only station). */
    if (cam_dirty && (j % 16) == 0)
    {
      fix d;
      cam_dirty = 0;
      normalize(&cam_forward);
      d = dot_product(&cam_right, &cam_forward);
      cam_right.x -= fixmult(d, cam_forward.x);
      cam_right.y -= fixmult(d, cam_forward.y);
      cam_right.z -= fixmult(d, cam_forward.z);
      normalize(&cam_right);
      cam_up = cross_product_v3d(&cam_forward, &cam_right);
    }

    eye_pos.x += fixmult(cam_forward.x, player_speed * delta);
    eye_pos.y += fixmult(cam_forward.y, player_speed * delta);
    eye_pos.z += fixmult(cam_forward.z, player_speed * delta);

    if (!accomplices_spawned &&
        (encounter_state == ENCOUNTER_ACTIVE ||
         encounter_state == ENCOUNTER_SUSPECT_DISABLED))
    {
      if (delta >= accomplice_spawn_remaining)
      {
        for (si = 1; si <= level->accomplice_count; ++si)
        {
          entity_set_spawn_ahead_of_camera(&g_ships[si], &eye_pos,
                                           &cam_forward);
          ship_transition_remaining[si] = SHIP_TRANSITION_TICKS;
        }
        intercom_queue_message(g_game_messages[level->final_level
                                   ? GAME_MSG_WRECKING_CREW_ARRIVAL
                                   : GAME_MSG_ACCOMPLICE_ARRIVAL],
                               INTERCOM_HOLD_TICKS,
                               INTERCOM_PRIORITY);
        accomplices_spawned = 1;
        accomplice_spawn_remaining = 0;
      }
      else
      {
        accomplice_spawn_remaining -= delta;
      }
    }

    enemy_shots = 0;
    enemy_missile_shots = 0;
    for (si = 0; si < ship_count; ++si)
    {
      if (g_ships[si].life_state != ENTITY_LIFE_ALIVE)
        continue;

      if (si == ENTITY_SUSPECT_INDEX && level->final_level &&
          g_ships[si].health == 1)
        continue;

      if (si != ENTITY_SUSPECT_INDEX ||
          encounter_state != ENCOUNTER_SUSPECT_ESCAPING)
      {
        int weapon = ai_update(&g_ships[si], delta, &eye_pos);

        if (weapon == SHIP_WEAPON_LASER)
        {
          ++g_flash;
          enemy_shots |= 1u << si;
        }
        else if (weapon == SHIP_WEAPON_MISSILE)
          enemy_missile_shots |= 1u << si;
      }
      entity_update_ship(&g_ships[si], delta, j);
    }

    mat.m11 = cam_right.x;
    mat.m12 = cam_right.y;
    mat.m13 = cam_right.z;
    mat.m21 = cam_up.x;
    mat.m22 = cam_up.y;
    mat.m23 = cam_up.z;
    mat.m31 = cam_forward.x;
    mat.m32 = cam_forward.y;
    mat.m33 = cam_forward.z;

    /* Rotation-only view so the station never parallaxes and looks distant.
     * Absolute spin angle: no drift, no re-orthogonalise. */
    station_spin += delta;
    euler_to_mat(&g_station.model_mat, station_pitch, station_heading,
                 station_spin);
    mat.tx = 0;
    mat.ty = 0;
    mat.tz = 0;
    entity_prepass(&mat, &g_station);

    mat.tx = -dot_product(&cam_right, &eye_pos);
    mat.ty = -dot_product(&cam_up, &eye_pos);
    mat.tz = -dot_product(&cam_forward, &eye_pos);

    /* Single prepass per alive ship per frame; targeting, the fire hit-test
     * and bucket build reuse its cached positions and projections. */
    for (si = 0; si < ship_count; ++si)
    {
      if (g_ships[si].life_state == ENTITY_LIFE_ALIVE)
        entity_prepass(&mat, &g_ships[si]);
    }

    if (encounter_state != ENCOUNTER_SUSPECT_DYING &&
        encounter_state != ENCOUNTER_SUSPECT_JUMPED &&
        encounter_state != ENCOUNTER_VICTORY_MESSAGE &&
        !fire_rate && (keys & GAME_KEY_SPACE))
    {
      entity_t *hit_ship;
      entity_t *e;
      const mesh_asset_t *asset;
      unsigned int best_z;
      int radius;
      int dx;
      int dy;
      int dist2;

      regs.r[0] = 3;
      regs.r[1] = 4;
      regs.r[2] = 16 + rand() % 4;
      regs.r[3] = 32;
      _kernel_swi(QTM_PLAY_SAMPLE, &regs, &regs);

      hit_ship = 0;
      best_z = 0xFFFFFFFFu;
      for (si = 0; si < ship_count; ++si)
      {
        e = &g_ships[si];
        if (e->life_state != ENTITY_LIFE_ALIVE)
          continue;
        if (e->viewspace_pos.z <= 0 ||
            (unsigned int)e->viewspace_pos.z >= best_z)
          continue;

        /* The centre ray is camera +Z. Axis rejection bounds both 8.8
         * squares: generated mesh radii are <128 units, so their sum fits
         * a signed word. No projection, framebuffer read or divide. */
        asset = e->mesh;
        radius = asset->detection_radius >> 8;
        dx = e->viewspace_pos.x >> 8;
        if ((unsigned int)(dx + radius) > (unsigned int)(radius << 1))
          continue;
        dy = e->viewspace_pos.y >> 8;
        if ((unsigned int)(dy + radius) > (unsigned int)(radius << 1))
          continue;
        dist2 = dx * dx + dy * dy;
        if (dist2 <= asset->laser_radius_squared)
        {
          best_z = e->viewspace_pos.z;
          hit_ship = e;
        }
      }

      /* Reject silhouette misses using the last rendered frame. The ship
       * palette never uses black; rare scenery overlaps are accepted. */
      if (hit_ship != 0 &&
          ptr[PLAYFIELD_CY * SCREEN_STRIDE + PLAYFIELD_CX] != 0)
      {
        regs.r[0] = 4;
        regs.r[1] = 5;
        regs.r[2] = 32 + rand() % 4;
        regs.r[3] = 64;
        if (damage_ship(hit_ship, 1, level, &encounter_state,
                        &suspect_escape_remaining))
          regs.r[2] = 16;
        flash = 8;
        hit_flash_target = hit_ship;
        _kernel_swi(QTM_PLAY_SAMPLE, &regs, &regs);
      }

      fire_rate = 30;
    }

    if (encounter_state == ENCOUNTER_SUSPECT_ESCAPING)
    {
      if (delta >= suspect_escape_remaining)
      {
        suspect_escape_remaining = 0;
        g_ships[ENTITY_SUSPECT_INDEX].speed = 0;
        g_ships[ENTITY_SUSPECT_INDEX].cull = -1;
        g_ships[ENTITY_SUSPECT_INDEX].bucket = -1;
        g_ships[ENTITY_SUSPECT_INDEX].life_state = ENTITY_LIFE_INACTIVE;
        ship_transition_remaining[ENTITY_SUSPECT_INDEX] =
            SHIP_TRANSITION_TICKS;
        encounter_state = ENCOUNTER_SUSPECT_JUMPED;
        intercom_clear_messages();
        intercom_queue_message(g_game_messages[GAME_MSG_SUSPECT_JUMPED],
                               INTERCOM_HOLD_TICKS >> 1,
                               INTERCOM_PRIORITY);
      }
      else
        suspect_escape_remaining -= delta;
    }

    /* Resolve deaths before selection and bucket construction. New launches
     * below first move next frame, so they do not consume pre-launch ticks. */
    for (i = 0; i < MISSILE_COUNT; ++i)
    {
      entity_t *hit;

      if (g_missiles[i].body.life_state != ENTITY_LIFE_ALIVE)
        continue;
      hit = missile_update(&g_missiles[i], delta);
      if (hit != 0)
      {
        damage_ship(hit, hit->health, level, &encounter_state,
                    &suspect_escape_remaining);
        flash = 8;
        hit_flash_target = hit;
        qtm_play_sample(5, 4, 16, 64);
      }
    }

    g_flash += enemy_missiles_update(delta, &eye_pos) * ENEMY_MISSILE_HIT_COUNT;
    if (enemy_missile_shots)
    {
      for (si = 0; si < ship_count; ++si)
      {
        if ((enemy_missile_shots & (1u << si)) &&
            enemy_missile_launch(&g_ships[si], &eye_pos))
          qtm_play_sample(4, 3, 8, 48);
      }
    }

    {
      int target_key_down;

      target_key_down = keys & GAME_KEY_T;
      if (target_key_down && !target_key_was_down)
      {
        int best_dist2;

        target = 0;
        best_dist2 = 0x7FFFFFFF;
        for (si = 0; si < ship_count; ++si)
        {
          entity_t *e;
          int pos;
          int dx;
          int dy;
          int dist2;

          e = &g_ships[si];
          if (e->life_state != ENTITY_LIFE_ALIVE)
            continue;
          pos = e->screen_pos;
          if (pos < 0)
            continue;
          dx = (pos & 65535) - PLAYFIELD_CX;
          dy = (pos >> 16) - PLAYFIELD_CY;
          dist2 = dx * dx + dy * dy;
          if (dist2 < best_dist2)
          {
            best_dist2 = dist2;
            target = e;
          }
        }
      }
      target_key_was_down = target_key_down;
    }
    {
      int missile_key_down;

      missile_key_down = keys & GAME_KEY_M;
      if (missile_key_down && !missile_key_was_down && g_player_missiles &&
          encounter_state != ENCOUNTER_SUSPECT_DYING &&
          encounter_state != ENCOUNTER_SUSPECT_JUMPED &&
          encounter_state != ENCOUNTER_VICTORY_MESSAGE)
      {
        if (missile_launch(target, &eye_pos, &cam_forward, &cam_up))
        {
          clear_player_missile(PLAYER_MISSILES_INITIAL - g_player_missiles);
          --g_player_missiles;
          qtm_play_sample(4, 3, 8, 48);
        }
      }
      missile_key_was_down = missile_key_down;
    }

    clear_screen(g_flash ? 0x16161616 : 0x0, SCREEN_STRIDE * SCREEN_H, 0x0);
    if (g_flash)
    {
      int hit_count;

      hit_count = g_flash;
      g_player_shield_recharge = PLAYER_SHIELD_RECHARGE_FRAMES;

      if (g_player_shield != 0)
      {
        int shield_hits;

        shield_hits = ((int)g_player_shield +
                       (PLAYER_HIT_DAMAGE - 1)) >>
                      PLAYER_HIT_SHIFT;
        if (hit_count >= shield_hits)
        {
          hit_count -= shield_hits;
          g_player_shield = 0;
        }
        else
        {
          g_player_shield -=
              (unsigned char)(hit_count * PLAYER_HIT_DAMAGE);
          hit_count = 0;
        }
        draw_player_shield(g_player_shield);
      }

      if (hit_count != 0)
      {
        int hull_damage;

        hull_damage = hit_count * PLAYER_HIT_DAMAGE;
        if (hull_damage >= (int)g_player_hull)
          g_player_hull = 0;
        else
          g_player_hull -= (unsigned char)hull_damage;
        draw_player_hull(g_player_hull);
      }
      regs.r[0] = 4;
      regs.r[1] = 5;
      regs.r[2] = 32 + rand() % 4;
      regs.r[3] = 64;
      _kernel_swi(QTM_PLAY_SAMPLE, &regs, &regs);
      g_flash = 0;
    }
    else if (g_player_shield < PLAYER_SHIELD_INITIAL)
    {
      if (g_player_shield_recharge != 0)
      {
        if (delta >= g_player_shield_recharge)
          g_player_shield_recharge = 0;
        else
          g_player_shield_recharge -= delta;
      }
      else
      {
        int old_shield_width;

        old_shield_width =
            (int)g_player_shield >> PLAYER_STATUS_PIXEL_SHIFT;
        if (delta >= PLAYER_SHIELD_INITIAL - (int)g_player_shield)
          g_player_shield = PLAYER_SHIELD_INITIAL;
        else
          g_player_shield += (unsigned char)delta;
        if (old_shield_width !=
            ((int)g_player_shield >> PLAYER_STATUS_PIXEL_SHIFT))
          draw_player_shield(g_player_shield);
      }
    }
    ptr = (unsigned char *)(screen_start);

    /* Background first: stardust and everything else paint over it. */
    render_model(&g_station, 0, 0);
    render_starfield(roll_step, pitch_step, (player_speed * delta) >> 12, ptr);

    for (i = 0; i < ENTITY_BUCKETS; ++i)
      g_entity_bucket_heads[i] = 0;

    for (si = 0; si < ship_count; ++si)
    {
      entity_t *e;
      e = &g_ships[si];
      if (e->life_state != ENTITY_LIFE_ALIVE)
      {
        e->bucket = -1;
        continue;
      }
      /* viewspace_pos/cull cached by the shared prepass after the view
       * matrix was built; no second matrix multiply here. */
      if (e->cull < 0)
      {
        e->bucket = -1;
        continue;
      }
      {
        int b;
        b = (int)(e->viewspace_pos.z >> TZ_BUCKET_SHIFT);
        if (b < 0)
          b = 0;
        if (b >= ENTITY_BUCKETS)
          b = ENTITY_BUCKETS - 1;
        e->bucket = (short)b;
        e->next_in_bucket = g_entity_bucket_heads[b];
        g_entity_bucket_heads[b] = e;
      }
    }

    for (i = 0; i < MISSILE_TOTAL_COUNT; ++i)
    {
      missile_t *missile;
      entity_t *e;
      int b;

      missile = &g_missiles[i];
      e = &missile->body;
      if (e->life_state != ENTITY_LIFE_ALIVE)
        continue;
      if (missile->target->life_state != ENTITY_LIFE_ALIVE)
      {
        e->life_state = ENTITY_LIFE_INACTIVE;
        missile->target = 0;
        continue;
      }
      missile_orient(missile);
      entity_prepass(&mat, e);
      if (e->cull < 0)
        continue;
      b = (int)(e->viewspace_pos.z >> TZ_BUCKET_SHIFT);
      if (b < 0)
        b = 0;
      if (b >= ENTITY_BUCKETS)
        b = ENTITY_BUCKETS - 1;
      e->bucket = (short)b;
      e->next_in_bucket = g_entity_bucket_heads[b];
      g_entity_bucket_heads[b] = e;
    }

    if (encounter_state == ENCOUNTER_SUSPECT_DISABLED &&
        accomplices_spawned)
    {
      all_accomplices_dead = 1;
      for (si = 1; si < ship_count; ++si)
      {
        if (g_ships[si].health != 0)
        {
          all_accomplices_dead = 0;
          break;
        }
      }

      if (all_accomplices_dead)
      {
        encounter_state = ENCOUNTER_VICTORY_MESSAGE;
        intercom_clear_messages();
        intercom_queue_message(g_game_messages[GAME_MSG_VICTORY],
                               INTERCOM_HOLD_TICKS,
                               INTERCOM_PRIORITY);
      }
    }

    for (si = 0; si < ship_count; ++si)
    {
      if (ship_transition_remaining[si] == 0)
        continue;

      if (g_ships[si].life_state != ENTITY_LIFE_ALIVE)
        entity_prepass(&mat, &g_ships[si]);
      draw_ship_transition_blast(&g_ships[si]);

      if (delta >= ship_transition_remaining[si])
        ship_transition_remaining[si] = 0;
      else
        ship_transition_remaining[si] -= delta;
    }

    for (i = ENTITY_BUCKETS - 1; i >= 0; --i)
    {
      entity_t *e;
      for (e = g_entity_bucket_heads[i]; e != 0; e = e->next_in_bucket)
        render_model(e, flash, hit_flash_target);
    }

    if (flash && hit_flash_target != 0)
    {
      if (hit_flash_target->life_state != ENTITY_LIFE_ALIVE ||
          hit_flash_target->cull < 0)
      {
        entity_prepass(&mat, hit_flash_target);
        render_model(hit_flash_target, flash, hit_flash_target);
      }
    }

    for (si = 0; si < ship_count; ++si)
    {
      entity_t *e;
      e = &g_ships[si];
      if (e->life_state == ENTITY_LIFE_ALIVE)
        continue;
      if (e->life_state == ENTITY_LIFE_DYING)
      {
        entity_prepass(&mat, e);
        exploding_model(e, e->death_timer);
        /* A missile can hit after a long frame; expire without an invalid
         * variable shift or overflowing the blast offset. */
        if (delta >= 8 || e->death_timer >= (1 << 14) - (100 << delta))
        {
          e->death_timer = 0;
          e->life_state = ENTITY_LIFE_DEAD;
        }
        else
          e->death_timer += 100 << delta;
      }
    }

    if (fire_rate > 20)
    {
      static const v3d_t lasers_left[3] = {
          {164, 100, 0},
          {PLAYFIELD_X0, 200, 0},
          {PLAYFIELD_X0 + 50, 200, 0},
      };

      fill_edge_lists((unsigned int)(&lasers_left[0]), (200 + rand() % 55)
                                                           << 7);

      {
        static const v3d_t lasers_right[3] = {
            {158, 100, 0},
            {PLAYFIELD_RIGHT, 200, 0},
            {PLAYFIELD_RIGHT - 50, 200, 0},
        };

        fill_edge_lists((unsigned int)(&lasers_right[0]), (200 + rand() % 55)
                                                              << 7);
      }
    }

    /* Consume this frame's fire events after scene geometry, before the HUD. */
    if (enemy_shots)
    {
      for (si = 0; si < ship_count; ++si)
      {
        if ((enemy_shots & (1u << si)) && g_ships[si].screen_pos >= 0)
          draw_enemy_laser(g_ships[si].screen_pos);
      }
    }

    flash = flash > 0 ? flash - 1 : 0;
    if (flash == 0)
      hit_flash_target = 0;

    blit_radar();
    for (si = 0; si < ship_count; ++si)
    {
      if (g_ships[si].life_state != ENTITY_LIFE_ALIVE)
        continue;
      add_signature(&g_ships[si].viewspace_pos, 20);
    }
    for (i = 0; i < MISSILE_TOTAL_COUNT; ++i)
    {
      if (g_missiles[i].body.life_state != ENTITY_LIFE_ALIVE)
        continue;
      add_signature(&g_missiles[i].body.viewspace_pos, 252);
    }
    blit_crosshair();
    if (target != 0)
    {
      if (target->life_state != ENTITY_LIFE_ALIVE)
        target = 0;
      else if (target->screen_pos >= 0)
        draw_target_box(ptr, target->screen_pos);
    }
    /* HUD pixels persist; write both banks only when selection changes. */
    if ((target != 0) != target_indicator_active)
    {
      target_indicator_active = target != 0;
      draw_player_target(target_indicator_active);
    }
    {
      int target_hull;

      /* Equal health draws identical pixels, so health alone keys the
       * redraw, including when the selection moves to another ship. */
      target_hull = target != 0 ? (int)target->health : -1;
      if (target_hull != target_hull_shown)
      {
        target_hull_shown = target_hull;
        draw_target_hull(target != 0 ? target->health : 0);
      }
    }
    intercom_draw(ptr);

    if (g_player_hull == 0)
      return GAME_STAGE_PLAYER_DESTROYED;

    if (encounter_state == ENCOUNTER_SUSPECT_JUMPED &&
        intercom_is_complete())
      return GAME_STAGE_NEXT;

    if (encounter_state == ENCOUNTER_SUSPECT_DYING &&
        g_ships[ENTITY_SUSPECT_INDEX].life_state == ENTITY_LIFE_DEAD &&
        intercom_is_complete())
      return GAME_STAGE_LOST;

    if (encounter_state == ENCOUNTER_VICTORY_MESSAGE &&
        intercom_is_complete())
    {
      all_accomplices_dead = 1;
      for (si = 1; si < ship_count; ++si)
      {
        if (g_ships[si].life_state != ENTITY_LIFE_DEAD)
        {
          all_accomplices_dead = 0;
          break;
        }
      }
      if (all_accomplices_dead)
        return GAME_STAGE_NEXT;
    }

    regs.r[0] = 176;
    regs.r[1] = 0;
    regs.r[2] = 0xFF;
    _kernel_swi(OS_Byte, &regs, &regs);

    ++j;

    if (keys & GAME_KEY_A)
    {
      int old_speed_width;

      old_speed_width = player_speed >> PLAYER_SPEED_PIXEL_SHIFT;
      player_speed = min((player_speed + 2000 * delta), float2fix(2.f));
      if (old_speed_width != (player_speed >> PLAYER_SPEED_PIXEL_SHIFT))
        draw_player_speed(player_speed);
    }
    else if (keys & GAME_KEY_Z)
    {
      int old_speed_width;

      old_speed_width = player_speed >> PLAYER_SPEED_PIXEL_SHIFT;
      player_speed = max((player_speed - 2000 * delta), 0);
      if (old_speed_width != (player_speed >> PLAYER_SPEED_PIXEL_SHIFT))
        draw_player_speed(player_speed);
    }

    regs.r[0] = 176;
    regs.r[1] = 0xFF;
    regs.r[2] = 0;
    _kernel_swi(OS_Byte, &regs, &regs);
    delta = 0xFF - regs.r[1];
    if (fire_rate)
      fire_rate = max(fire_rate - delta, 0);

    if (keys & GAME_KEY_LEFT)
    {
      roll_rate += (delta << 3);
      roll_rate = roll_rate > 64 ? 64 : roll_rate;
    }
    else if (keys & GAME_KEY_RIGHT)
    {
      roll_rate -= (delta << 3);
      roll_rate = roll_rate < -64 ? -64 : roll_rate;
    }
    else
    {
      /* Clamp at zero: overshooting to -1 would leave fixsin(-1 >> 4)
       * rolling the camera forever. */
      roll_rate = roll_rate > delta ? roll_rate - delta
                                    : (roll_rate < -delta ? roll_rate + delta : 0);
    }

    if (keys & GAME_KEY_UP)
    {
      pitch_rate -= (delta << 2);
      pitch_rate = pitch_rate < -64 ? -64 : pitch_rate;
    }
    else if (keys & GAME_KEY_DOWN)
    {
      pitch_rate += (delta << 2);
      pitch_rate = pitch_rate > 64 ? 64 : pitch_rate;
    }
    else if (pitch_rate != 0)
    {
      if (pitch_rate > 0)
      {
        pitch_rate -= (delta << 1);
        if (pitch_rate < 0)
          pitch_rate = 0;
      }
      else
      {
        pitch_rate += (delta << 1);
        if (pitch_rate > 0)
          pitch_rate = 0;
      }
    }

  }

  return GAME_STAGE_QUIT;
}
