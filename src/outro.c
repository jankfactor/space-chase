#include <kernel.h>
#include <swis.h>

#include "asmdefs.h"
#include "entity.h"
#include "font.h"
#include "game_flow.h"
#include "intro.h"
#include "lines.h"
#include "math3d.h"
#include "outro.h"
#include "render.h"
#include "utils.h"

extern int *screen_start;

/* Same strip as the intro ship area, without the logo above it; typed
 * text below. Only this strip is cleared each frame. */
#define OUTRO_SCENE_Y 48
#define OUTRO_SCENE_H 100

/* View space: +x right, +y up, +z away from the eye; 256 px per unit at
 * z = 1. Positions and sway amplitudes are chosen together so both meshes
 * stay inside the cleared strip (and x = 32..287) for the whole cycle:
 * police ship spans x 112..262, y 92..135; suspect x 82..162, y 66..95
 * (sideways drift included).
 * Re-check those bounds if any of these change. */
#define OUTRO_TUG_X float2fix(3.0f)
#define OUTRO_TUG_Y float2fix(-1.8f)
#define OUTRO_TUG_Z int2fix(32)
#define OUTRO_SUSPECT_X float2fix(-12.0f)
#define OUTRO_SUSPECT_Y float2fix(5.0f)
#define OUTRO_SUSPECT_Z int2fix(80)

/* Sine-table angle units (1024 per turn). The meshes' visual fronts are on
 * model -z, so a half turn of heading points them at the camera. The base
 * pitch then dips each nose so the flat hulls show their upper surface
 * instead of an edge-on sliver. */
#define OUTRO_HEADING 512
#define OUTRO_TUG_PITCH_BASE (-24)
#define OUTRO_TUG_PITCH_SWAY 12
#define OUTRO_TUG_ROLL_SWAY 28
#define OUTRO_SUSPECT_PITCH_BASE (-8)
#define OUTRO_SUSPECT_PITCH_SWAY 32
#define OUTRO_SUSPECT_ROLL_SWAY 64
#define OUTRO_SUSPECT_PITCH_PHASE 300
#define OUTRO_SUSPECT_ROLL_PHASE 700

/* Sideways drift of each ship's position along view x: one sine turn per
 * 1024 VSyncs (about 20 s). Amplitudes are 1 unit << shift, so there is no
 * multiply: the police ship moves about +/-16 px, the more distant suspect
 * +/-13 px. The suspect runs out of step, so the tow line swings instead of
 * the pair sliding as one. */
#define OUTRO_TUG_DRIFT_SHIFT 1
#define OUTRO_SUSPECT_DRIFT_SHIFT 2
#define OUTRO_SUSPECT_DRIFT_PHASE 256

/* Face lighting reads the world-z part of each normal, and the intro camera
 * looks straight down that axis: hulls seen from the front light almost
 * flat (levels 30..46 of 0..63). Tilting the whole scene about world x puts
 * the light overhead (0..62 at 256, stark); 96 keeps most of the front light
 * (about 15..57). The picture itself does not move. */
#define OUTRO_SCENE_TILT 96

/* Stars fall into a point hidden by the suspect's hull. */
#define OUTRO_STAR_CX 122
#define OUTRO_STAR_CY 84
#define OUTRO_STAR_SPEED 12

/* A slow frame may span several VSyncs; cap what one frame may integrate. */
#define OUTRO_MAX_DELTA 8

#define OUTRO_TOW_COLOUR 208

/* Siren steps: 1R, off, 1B, off, 2R, off, 2B, off; never two circles in
 * one frame. Step bit 0 = off, bit 1 = blue, bit 2 = side. Each step
 * holds 1 << OUTRO_SIREN_STEP_SHIFT VSyncs (4 = 80 ms, 0.64 s per cycle);
 * at one frame per step the eye merged the flashes. Taken from the VSync
 * tick, whose 1024 wrap is a whole number of cycles. The lamp plus a
 * white core stays inside the cleared strip around either hull vertex
 * (see bounds above). */
#define OUTRO_SIREN_STEP_SHIFT 1
#define OUTRO_SIREN_RADIUS 6
#define OUTRO_SIREN_RED 23
#define OUTRO_SIREN_BLUE 235
#define OUTRO_SIREN_CORE_RADIUS 1
#define OUTRO_SIREN_CORE_COLOUR 255

static const char *const g_outro_texts[] = {
    "SUSPECT APPREHENDED! WITH THEIR HYPERDRIVE BROKEN\n"
    "AND THEIR ESCORTS GONE, THERE WAS NOWHERE LEFT\n"
    "TO RUN.",

    "THE SUSPECT IS NOW UNDER TOW AND HEADING BACK TO\n"
    "FACE JUSTICE. OUTSTANDING FLYING, PILOT. THE NEXT\n"
    "ROUND AT THE STATION BAR IS ON US.",

    "THANKS FOR PLAYING SPACE CHASE!\n"
    "    A JANKFACTOR PRODUCTION"};

/* Model-space cable ends: the suspect's foremost vertex and the police
 * ship's rearmost centre vertex. */
static const v3d_t g_outro_suspect_hitch = {0, 3308, -772066};
static const v3d_t g_outro_tug_hitch = {0, -256, 411730};

/* Siren positions: police ship hull vertices, model space. Flip the #if to
 * compare the two candidate pairs. */
#if 1
/* Vertices 12 and 15: either side of the cockpit. */
static const v3d_t g_outro_siren[2] = {{-94404, 35665, 41876},
                                       {94403, 35665, 41876}};
#else
/* Vertices 13 and 14: the wing roots, further forward and wider apart. */
static const v3d_t g_outro_siren[2] = {{-161105, 2843, -122165},
                                       {161104, 2843, -122165}};
#endif

static void outro_wait_for_key_release(void)
{
  /* Do not let a key held at the moment of victory skip the scene. */
  while (key_press(KEY_RETURN) || key_press(KEY_ESCAPE))
  {
  }
}

int outro_run(void)
{
  int i;
  int draw_bank;
  int delta;
  int tick;
  int siren;
  int xy[4];
  entity_t suspect = {0};
  entity_t tug = {0};
  intro_text_state_t text_state;
  intro_text_draw_state_t text_draw_state[2];
  v3d_t hitch;
  fix tilt_sin;
  fix tilt_cos;
  mat43_t mat;
  mat43_t scene;
  mat43_t sway;
  _kernel_swi_regs regs;

  tilt_sin = fixsin(OUTRO_SCENE_TILT);
  tilt_cos = fixcos(OUTRO_SCENE_TILT);

  /* Scene rotation S about world x; applied to every model and position. */
  set_identity(&scene);
  scene.m22 = tilt_cos;
  scene.m23 = -tilt_sin;
  scene.m32 = tilt_sin;
  scene.m33 = tilt_cos;
  set_identity(&sway);

  /* The intro's fixed camera (eye on +z looking down -z, x mirrored) times
   * the inverse of S, built once. A view-space point (x, y, z) therefore
   * sits at world S * (-x, y, tz - z). */
  mat.m11 = -int2fix(1);
  mat.m12 = 0;
  mat.m13 = 0;
  mat.m21 = 0;
  mat.m22 = tilt_cos;
  mat.m23 = tilt_sin;
  mat.m31 = 0;
  mat.m32 = tilt_sin;
  mat.m33 = -tilt_cos;
  mat.tx = 0;
  mat.ty = 0;
  mat.tz = OUTRO_TUG_Z;

  suspect.mesh = &g_mesh_assets[MESH_SHIP];
  suspect.position.x = -OUTRO_SUSPECT_X;
  suspect.position.y = fixmult(tilt_cos, OUTRO_SUSPECT_Y) -
                       fixmult(tilt_sin, OUTRO_TUG_Z - OUTRO_SUSPECT_Z);
  suspect.position.z = fixmult(tilt_sin, OUTRO_SUSPECT_Y) +
                       fixmult(tilt_cos, OUTRO_TUG_Z - OUTRO_SUSPECT_Z);
  tug.mesh = &g_mesh_assets[MESH_COP];
  tug.position.x = -OUTRO_TUG_X;
  tug.position.y = fixmult(tilt_cos, OUTRO_TUG_Y);
  tug.position.z = fixmult(tilt_sin, OUTRO_TUG_Y);

  outro_wait_for_key_release();

  /* Gameplay left its HUD on both banks. */
  for (i = 0; i < 2; ++i)
  {
    switch_screen_bank();
    clear_screen(0, 0, 0);
    /* Colour 99: the mission briefing green. 15 characters, centred. */
    draw_text((unsigned char *)screen_start, 122, 20, "MISSION SUCCESS", 99);
    draw_text((unsigned char *)screen_start, 77, 245,
              "PRESS ENTER TO RETURN TO THE INTRO", 119);
  }

  /* ingame.mod is still loaded; reuse the briefing tune, no disc access. */
  qtm_select_tune(2);

  intro_text_init(&text_state, text_draw_state, g_outro_texts,
                  sizeof(g_outro_texts) / sizeof(g_outro_texts[0]));
  draw_bank = 0;
  tick = 0;

  /* Prime the VSync counter so setup time is not integrated as motion. */
  regs.r[0] = 176;
  regs.r[1] = 0xFF;
  regs.r[2] = 0;
  _kernel_swi(OS_Byte, &regs, &regs);

  while (!key_press(KEY_RETURN) && !key_press(KEY_ESCAPE))
  {
    switch_screen_bank();
    draw_bank ^= 1;

    /* Two ships can cost an 8 MHz machine a frame; advance by elapsed VSyncs
     * so sway, stars and typing keep their pace when one is missed. */
    regs.r[0] = 176;
    regs.r[1] = 0xFF;
    regs.r[2] = 0;
    _kernel_swi(OS_Byte, &regs, &regs);
    delta = 0xFF - regs.r[1];
    if (delta < 1)
      delta = 1;
    if (delta > OUTRO_MAX_DELTA)
      delta = OUTRO_MAX_DELTA;
    tick = (tick + delta) & _SINETABLE_SIZE;
    for (i = delta; i != 0; --i)
      intro_update_text(&text_state);

    clear_screen(0, SCREEN_STRIDE * OUTRO_SCENE_H,
                 SCREEN_STRIDE * OUTRO_SCENE_Y);
    render_starfield_receding(OUTRO_STAR_CX, OUTRO_STAR_CY, OUTRO_SCENE_Y,
                              OUTRO_SCENE_H, OUTRO_STAR_SPEED * delta,
                              (unsigned char *)screen_start);

    /* Sideways drift: view x is world -x and the scene tilt leaves x alone,
     * so only position.x changes; y and z keep their setup values. */
    suspect.position.x = -OUTRO_SUSPECT_X +
                         (fixsin(tick + OUTRO_SUSPECT_DRIFT_PHASE)
                          << OUTRO_SUSPECT_DRIFT_SHIFT);
    tug.position.x = -OUTRO_TUG_X - (fixsin(tick) << OUTRO_TUG_DRIFT_SHIFT);

    /* Small-angle sway from the sine table; shifts only, no divides.
     * One extra 3x3 product per ship carries it into the tilted scene. */
    euler_to_mat(&sway,
                 OUTRO_SUSPECT_PITCH_BASE +
                     ((fixcos((tick << 1) + OUTRO_SUSPECT_PITCH_PHASE) *
                       OUTRO_SUSPECT_PITCH_SWAY) >> 16),
                 OUTRO_HEADING,
                 (fixsin((tick << 1) + OUTRO_SUSPECT_ROLL_PHASE) *
                  OUTRO_SUSPECT_ROLL_SWAY) >> 16);
    mult_mat_mat(&suspect.model_mat, &scene, &sway);
    euler_to_mat(&sway,
                 OUTRO_TUG_PITCH_BASE +
                     ((fixcos(tick << 1) * OUTRO_TUG_PITCH_SWAY) >> 16),
                 OUTRO_HEADING, (fixsin(tick * 3) * OUTRO_TUG_ROLL_SWAY) >> 16);
    mult_mat_mat(&tug.model_mat, &scene, &sway);

    entity_prepass(&mat, &suspect);
    entity_prepass(&mat, &tug);
    /* Showcase ships: never swap to the low-poly stand-ins. */
    suspect.lod = ENTITY_LOD_FULL;
    tug.lod = ENTITY_LOD_FULL;

    /* Fixed far-to-near order: no sorting between the three. */
    render_model(&suspect, 0, 0);

    mult_v3d_mat((v3d_t *)&g_outro_suspect_hitch, &hitch,
                 &suspect.model_view);
    project_vertex((int)&hitch);
    xy[0] = hitch.x;
    xy[1] = hitch.y;
    mult_v3d_mat((v3d_t *)&g_outro_tug_hitch, &hitch, &tug.model_view);
    project_vertex((int)&hitch);
    xy[2] = hitch.x;
    xy[3] = hitch.y;
    if (clip_line(xy))
      draw_line_unclipped(xy, OUTRO_TOW_COLOUR);

    render_model(&tug, 0, 0);

    intro_draw_text(&text_state, &text_draw_state[draw_bank]);

    /* Last of all, over the hull: one projection and two circles on the
     * lit steps only. */
    siren = (tick >> OUTRO_SIREN_STEP_SHIFT) & 7;
    if (!(siren & 1))
    {
      mult_v3d_mat((v3d_t *)&g_outro_siren[siren >> 2], &hitch,
                   &tug.model_view);
      project_vertex((int)&hitch);
      fill_circle_clipped(hitch.x, hitch.y, OUTRO_SIREN_RADIUS,
                          (siren & 2) ? OUTRO_SIREN_BLUE : OUTRO_SIREN_RED);
      fill_circle_clipped(hitch.x, hitch.y, OUTRO_SIREN_CORE_RADIUS,
                          OUTRO_SIREN_CORE_COLOUR);
    }
  }

  return GAME_STAGE_NEXT;
}
