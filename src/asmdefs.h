#ifndef ASMDEFS_H
#define ASMDEFS_H

struct v3d;
struct mat43;
struct tri;
struct quad;

/* ASM Routines */
extern void vdu_setup(void);
extern void reserve_screen_banks(void);
extern void switch_screen_bank(void);
extern void set_screen_start_to_current_bank(void);
extern void clear_screen(int color, int limit, int offset);
extern int key_press(int key_code);
/* One held-key snapshot per gameplay frame; bits match game_key_scan_table. */
#define GAME_KEY_LEFT   (1u << 0)
#define GAME_KEY_T      (1u << 1)
#define GAME_KEY_DOWN   (1u << 2)
#define GAME_KEY_UP     (1u << 3)
#define GAME_KEY_A      (1u << 4)
#define GAME_KEY_Z      (1u << 5)
#define GAME_KEY_SPACE  (1u << 6)
#define GAME_KEY_M      (1u << 7)
#define GAME_KEY_ESCAPE (1u << 8)
#define GAME_KEY_RIGHT  (1u << 9)
extern unsigned int game_key_poll(void);
extern void fill_edge_lists(int tri_list, int color);
extern void fill_triangle(int tri_list, int color);
extern void fill_circle_clipped(int x, int y, int radius, int color);
extern void project_vertex(int vertex_ptr);
extern void transform_project_vertices(const struct v3d *src, struct v3d *dst,
                                      unsigned int count,
                                      const struct mat43 *matrix);
/* Backface cull, light and push visible faces onto g_render_queue.
 * Returns (max_depth << 16) | min_depth; negative when nothing is visible. */
extern int queue_faces(struct tri *faces, unsigned int count,
                       const struct v3d *verts, const struct mat43 *model_mat);
/* Quad versions of the above: four v3d_t in cyclic order, convex. fill_quad
 * has fill_triangle's on-screen, bbox < 128 contract. queue_quads pushes
 * onto g_quad_queue with depth ((z0+z1+z2+z3)*3) >> 10. */
extern void fill_quad(int quad_list, int color);
extern void fill_quad_edge_lists(int quad_list, int color);
extern int queue_quads(struct quad *quads, unsigned int count,
                       const struct v3d *verts, const struct mat43 *model_mat);
extern void blit_radar(void);
extern void blit_hud(void);
/* NULL offsets restore white; otherwise cyan offsets, with red at half. */
extern void blit_jankfactor_rows(int row, int count, const int *row_offsets,
                                int x_offset);
extern void draw_player_shield(unsigned int shield);
extern void draw_player_hull(unsigned int hull);
extern void draw_player_speed(int speed);
/* Two pixels per hit, at most 16 hits; zero clears the slot. */
extern void draw_target_hull(unsigned int health);
extern void draw_player_target(unsigned int selected);
extern void clear_player_missile(unsigned int index);
extern void blit_logo(void);
extern void blit_crosshair(void);
extern void draw_target_box_unclipped(unsigned char *dst);
extern void add_signature(struct v3d *radarPos, unsigned int color);
#endif /* ASMDEFS_H */
