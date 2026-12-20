#ifndef RENDER_H
#define RENDER_H

#define SCREEN_STRIDE 320
#define SCREEN_W 320
#define SCREEN_H 200
#define PLAYFIELD_X0 32
#define PLAYFIELD_RIGHT 287
#define PLAYFIELD_RIGHT_EXCL 288
#define PLAYFIELD_CX 160
#define PLAYFIELD_CY 100
#define MAXDEPTH 256

#include "math3d.h"
#include "entity.h"

void setup_render(void);
/* Steering and speed arguments are already integrated over the frame delta. */
void render_starfield(int roll_step, int pitch_step, int speed_step, unsigned char *ptr);
void render_starfield_intro(int cx, int cy, int w, int h, int speed_step, unsigned char *ptr);
/* Outro: stars fall into (cx, cy); only rows top..top+h-1 are drawn. */
void render_starfield_receding(int cx, int cy, int top, int h, int speed_step, unsigned char *ptr);
void entity_prepass(mat43_t *view_mat, entity_t *entity);
void render_model(entity_t *entity, int flash, const entity_t *hit_flash_target);
void exploding_model(entity_t *entity, int offset);
/* C reference for the queue_faces assembly; see asmdefs.h. */
int queue_faces_reference(tri_t *faces, unsigned int count, const v3d_t *verts,
                          const mat43_t *model_mat);
/* C reference for queue_quads; pushes onto g_quad_queue. */
int queue_quads_reference(quad_t *quads, unsigned int count, const v3d_t *verts,
                          const mat43_t *model_mat);
extern quad_t *g_quad_queue[MAXDEPTH];

extern int g_flash;

#endif /* RENDER_H */
