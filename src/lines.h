#ifndef LINES_H
#define LINES_H

#include "meshes.h"

/* Four screen coordinates: x0, y0, x1, y1. Inclusive endpoints. */
int clip_line(int *xy);
void draw_line_unclipped(const int *xy, unsigned int colour);
void render_mesh_lines(const mesh_asset_t *asset, const v3d_t *projected,
                       const mat43_t *matrix, const mesh_part_t *part);
void render_mixed_mesh(const mesh_asset_t *asset, const v3d_t *projected,
                       const mat43_t *model, const mat43_t *view,
                       const mesh_part_t *part, int needs_clip);

#endif
