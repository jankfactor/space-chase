#include "asmdefs.h"
#include "entity.h"
#include "font.h"
#include "game_flow.h"
#include "intro.h"
#include "math3d.h"
#include "render.h"
#include "utils.h"

extern int *screen_start;

#define INTRO_SHIP_AREA_Y 48
#define INTRO_SHIP_AREA_H 100
#define INTRO_SHIP_CYCLE_FRAMES (12 * GAME_TICKS_PER_SECOND)
#define INTRO_SHIP_ZOOM_SHIFT 6
#define INTRO_SHIP_ZOOM_FRAMES (1 << INTRO_SHIP_ZOOM_SHIFT)
#define INTRO_SHIP_FAR_SHIFT 5
#define INTRO_STARFIELD_SPEED 16
#define INTRO_TEXT_X 30
#define INTRO_TEXT_Y 165
#define INTRO_TEXT_CHAR_ADVANCE 5
#define INTRO_TEXT_LINE_ADVANCE (10 * SCREEN_STRIDE)
#define INTRO_TEXT_AREA_H 28
#define INTRO_TEXT_TYPE_VSYNCS 2
#define INTRO_TEXT_HOLD_VSYNCS 150

typedef struct intro_ship
{
  const mesh_asset_t *mesh;
  fix distance;
} intro_ship_t;

/* Precomputed distances keep every rotation inside the cleared ship area. */
static const intro_ship_t g_intro_ships[] = {
  {&g_mesh_assets[MESH_COP], 46 << 16},
  {&g_mesh_assets[MESH_SHIP], 50 << 16},
  // {&g_mesh_assets[MESH_INTERCEPTOR], 25 << 16},
  {&g_mesh_assets[MESH_ADVANCED_INTERCEPTOR], 35 << 16},
  // {&g_mesh_assets[MESH_MISSILE_BOAT], 95 << 16},
};

static const char *const g_intro_texts[] = {
    "JANKFACTOR PRESENTS... SPACE CHASE!\n"
    "    BASED ON AN EARLY PROTOTYPE SPACE SHOOTER\n"
    "          ORIGINALLY DEVELOPED FOR ABUG SOUTH 2026!",

    "CODE, ART, 3D MODELS, MUSIC, SFX: NICK ANDERSON\n"
    "WOW, I ACTUALLY FINISHED A GAME DEV PROJECT...\n"
    "DIDN'T HAVE THAT ON MY 2026 BINGO CARD. O_____O",

    "THANKS TO: TARA COLIN (ARCHIESDK), SARAH W (ARCULATOR)\n"
    "STEVE HARRISON (QTM PLAYER), THE BITSHIFTERS CREW\n"
    "STARDOT (DEV NIGHTS), MARK MOXON (ELITE DEEP DIVE)",

    "THANKS (CONT...): PAOLO BAERLOCHER (ALDEBARAN)\n"
    "ZOOPERDAN (ZOOPERTRACKER!), IAN JEFFRAY (PS1 JOYPAD\n"
    "SUPPORT ON ARCHIMEDES), THE ELY HOTEL :P",  

    "TIP: - THE BIGGEST DANGER IS BEING FOLLOWED BY\n"
    "MULTIPLE SHIPS. SPEED UP AND CHANGE COURSE TO\n"
    "BREAK THEIR FIRING LOCKS",
    
    "TIP: - SAVE THE MISSILES FOR THOSE SMALL\n"
    "GREEN & RED INTERCEPTOR SHIPS AS THEY ARE\n"  
    "THE HARDEST TO HIT ACCURATELY WITH LASERS.",

    "TIP: - TRY TO GET SOME SHOTS IN ON THE SUSPECT AS\n"
    "SOON AS YOU ARRIVE IN A SYSTEM, BUT BEFORE THEIR\n"    
    "BACKUP HAS A CHANCE TO ARRIVE."
  };

static const unsigned char g_intro_text_colours[] = {20, 86, 119};

static void intro_wait_for_key_release(void)
{
  /* Do not carry the game-over dismissal into start/quit on this screen. */
  while (key_press(KEY_RETURN) || key_press(KEY_ESCAPE))
  {
  }
}

static void intro_clear_text(void)
{
  clear_screen(0, SCREEN_STRIDE * INTRO_TEXT_AREA_H,
               SCREEN_STRIDE * INTRO_TEXT_Y);
}

void intro_text_init(intro_text_state_t *state,
                     intro_text_draw_state_t *draw_states,
                     const char *const *texts, unsigned int text_count)
{
  state->texts = texts;
  state->text_count = text_count;
  state->text_index = 0;
  state->page_id = 1;
  state->revealed = 0;
  state->type_remaining = INTRO_TEXT_TYPE_VSYNCS;
  state->hold_remaining = INTRO_TEXT_HOLD_VSYNCS;
  /* Page 0 never occurs, so each bank clears and types from scratch. */
  draw_states[0].page_id = 0;
  draw_states[1].page_id = 0;
}

void intro_update_text(intro_text_state_t *state)
{
  const char *text;

  text = state->texts[state->text_index];
  if (text[state->revealed] != '\0')
  {
    --state->type_remaining;
    if (state->type_remaining != 0)
      return;

    ++state->revealed;
    state->type_remaining = INTRO_TEXT_TYPE_VSYNCS;
    return;
  }

  --state->hold_remaining;
  if (state->hold_remaining != 0)
    return;

  ++state->text_index;
  if (state->text_index == state->text_count)
    state->text_index = 0;

  ++state->page_id;
  if (state->page_id == 0)
    state->page_id = 1;
  state->revealed = 0;
  state->type_remaining = INTRO_TEXT_TYPE_VSYNCS;
  state->hold_remaining = INTRO_TEXT_HOLD_VSYNCS;
}

void intro_draw_text(const intro_text_state_t *state,
                     intro_text_draw_state_t *draw_state)
{
  const char *text;
  char c;

  if (draw_state->page_id != state->page_id)
  {
    intro_clear_text();
    draw_state->page_id = state->page_id;
    draw_state->revealed = 0;
    draw_state->colour_index = 0;
    draw_state->line_offset = INTRO_TEXT_Y * SCREEN_STRIDE + INTRO_TEXT_X;
    draw_state->cursor_offset = draw_state->line_offset;
  }

  text = state->texts[state->text_index];
  while (draw_state->revealed != state->revealed)
  {
    c = text[draw_state->revealed];
    if (c == '\n')
    {
      draw_state->line_offset += INTRO_TEXT_LINE_ADVANCE;
      draw_state->cursor_offset = draw_state->line_offset;
      ++draw_state->colour_index;
      if (draw_state->colour_index == sizeof(g_intro_text_colours))
        draw_state->colour_index = 0;
    }
    else
    {
      draw_text_char_opaque(
          (unsigned char *)screen_start + draw_state->cursor_offset, c,
          g_intro_text_colours[draw_state->colour_index]);
      draw_state->cursor_offset += INTRO_TEXT_CHAR_ADVANCE;
    }

    ++draw_state->revealed;
  }
}

int intro_run(void)
{
  int i;
  int draw_bank;
  int heading;
  int roll;
  unsigned int ship_index;
  int ship_remaining;
  int zoom_frame;
  fix ship_distance;
  fix ship_zoom_scale;
  entity_t display_ship = {0};
  intro_text_state_t text_state;
  intro_text_draw_state_t text_draw_state[2];
  v3d_t eye_pos;
  v3d_t cam_right;
  v3d_t cam_up;
  v3d_t cam_forward;
  mat43_t mat;

  eye_pos.x = 0;
  eye_pos.y = 0;
  eye_pos.z = g_intro_ships[0].distance << INTRO_SHIP_FAR_SHIFT;

  cam_right.x = -int2fix(1);
  cam_right.y = 0;
  cam_right.z = 0;
  cam_up.x = 0;
  cam_up.y = int2fix(1);
  cam_up.z = 0;
  cam_forward.x = 0;
  cam_forward.y = 0;
  cam_forward.z = -int2fix(1);

  mat.m11 = cam_right.x;
  mat.m12 = cam_right.y;
  mat.m13 = cam_right.z;
  mat.m21 = cam_up.x;
  mat.m22 = cam_up.y;
  mat.m23 = cam_up.z;
  mat.m31 = cam_forward.x;
  mat.m32 = cam_forward.y;
  mat.m33 = cam_forward.z;
  mat.tx = -dot_product(&cam_right, &eye_pos);
  mat.ty = -dot_product(&cam_up, &eye_pos);
  mat.tz = -dot_product(&cam_forward, &eye_pos);

  for (i = 0; i < 2; ++i)
  {
    switch_screen_bank();
    clear_screen(0, 0, 0);
    blit_logo();
    draw_text((unsigned char *)screen_start, 30, 205, "CONTROLS: ", 172);
    draw_text((unsigned char *)screen_start, 30, 215,
              "   CURSOR KEYS: LEFT/RIGHT ROLL, UP/DOWN PITCH", 173);
    draw_text((unsigned char *)screen_start, 30, 225,
              "   A/Z: SPEED UP/DOWN, T: TARGET NEAREST SHIP", 174);
    draw_text((unsigned char *)screen_start, 30, 235, "   SPACE: FIRE LASER, M: LAUNCH MISSILE",
              175);
    draw_text((unsigned char *)screen_start, 100, 245,
              "PRESS ENTER TO START GAME", 119);
  }

  intro_wait_for_key_release();

  qtm_select_tune(0);

  intro_text_init(&text_state, text_draw_state, g_intro_texts,
                  sizeof(g_intro_texts) / sizeof(g_intro_texts[0]));
  draw_bank = 0;
  heading = 0;
  roll = 0;
  ship_index = 0;
  ship_remaining = INTRO_SHIP_CYCLE_FRAMES;
  display_ship.mesh = g_intro_ships[0].mesh;
  ship_distance = g_intro_ships[0].distance;
  ship_zoom_scale = (mat.tz - ship_distance) >> (2 * INTRO_SHIP_ZOOM_SHIFT);
  while (!key_press(KEY_RETURN))
  {
    if (key_press(KEY_ESCAPE))
      return GAME_STAGE_QUIT;

    switch_screen_bank();
    draw_bank ^= 1;
    intro_update_text(&text_state);
    clear_screen(0, SCREEN_STRIDE * INTRO_SHIP_AREA_H,
                 SCREEN_STRIDE * INTRO_SHIP_AREA_Y);
    render_starfield_intro(SCREEN_W >> 1,
                           INTRO_SHIP_AREA_Y + (INTRO_SHIP_AREA_H >> 1),
                           SCREEN_W, INTRO_SHIP_AREA_H, INTRO_STARFIELD_SPEED,
                           (unsigned char *)screen_start);
    /* Squared time softens arrival/departure; no division or float per frame. */
    if (ship_remaining > INTRO_SHIP_CYCLE_FRAMES - INTRO_SHIP_ZOOM_FRAMES)
    {
      zoom_frame = ship_remaining -
                   (INTRO_SHIP_CYCLE_FRAMES - INTRO_SHIP_ZOOM_FRAMES) - 1;
      mat.tz = ship_distance + ship_zoom_scale * (zoom_frame * zoom_frame);
    }
    else if (ship_remaining <= INTRO_SHIP_ZOOM_FRAMES)
    {
      zoom_frame = INTRO_SHIP_ZOOM_FRAMES - ship_remaining + 1;
      mat.tz = ship_distance + ship_zoom_scale * (zoom_frame * zoom_frame);
    }

    euler_to_mat(&display_ship.model_mat, 0, heading << 1, roll << 1);
    entity_prepass(&mat, &display_ship);
    /* The zoom starts 32x farther out; keep the showcase ship at full detail
     * instead of popping from dot to LOD mesh to full as it arrives. */
    display_ship.lod = ENTITY_LOD_FULL;
    render_model(&display_ship, 0, 0);
    intro_draw_text(&text_state, &text_draw_state[draw_bank]);
    heading = (heading + 4) & _SINETABLE_SIZE;
    roll = (roll + 6) & _SINETABLE_SIZE;

    if (--ship_remaining == 0)
    {
      ++ship_index;
      if (ship_index == sizeof(g_intro_ships) / sizeof(g_intro_ships[0]))
        ship_index = 0;
      display_ship.mesh = g_intro_ships[ship_index].mesh;
      /* Fixed camera axes: changing distance only changes view translation Z. */
      ship_distance = g_intro_ships[ship_index].distance;
      mat.tz = ship_distance << INTRO_SHIP_FAR_SHIFT;
      ship_zoom_scale = (mat.tz - ship_distance) >> (2 * INTRO_SHIP_ZOOM_SHIFT);
      ship_remaining = INTRO_SHIP_CYCLE_FRAMES;
    }
  }

  return GAME_STAGE_NEXT;
}
