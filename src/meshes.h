#ifndef MESHES_H
#define MESHES_H

#include "math3d.h"

typedef enum {
    MESH_SHIP = 0,
    MESH_INTERCEPTOR,
    MESH_ADVANCED_INTERCEPTOR,
    MESH_MISSILE,
    MESH_STATION, /* Keep Stations 1-4 consecutive: game3d adds level_index. */
    MESH_STATION_2,
    MESH_STATION_3,
    MESH_STATION_4,
    MESH_MISSILE_BOAT,
    MESH_COP, /* Police ship: intro and outro only, never spawned in levels. */
    MESH_COUNT
} mesh_id_t;

/* Must be >= largest vertex count among all meshes in meshes_data.c */
#define MESH_MAX_VERTS 64
#define MESH_MAX_LINES 256

typedef struct mesh_line {
    unsigned char a, b, colour, reserved;
} mesh_line_t;

/* Also returned by ai_update when an aimed shot is due. */
#define SHIP_WEAPON_NONE 0
#define SHIP_WEAPON_LASER 1
#define SHIP_WEAPON_MISSILE 2

typedef struct mesh_part {
    unsigned int first_face;
    unsigned int face_count;
    unsigned int first_line;
    unsigned int line_count;
    unsigned int first_quad;
    unsigned int quad_count;
} mesh_part_t;

typedef struct mesh_plane {
    v3d_t normal; /* 16.16, quantised to multiples of 256 for fixmult */
    fix distance; /* dot(normal, model-space camera) > distance selects bit 1 */
} mesh_plane_t;

typedef struct mesh_asset {
    const v3d_t *verts;
    unsigned int vert_count;
    tri_t *faces; /* writable: lighting low bits of d, depth, next per frame */
    unsigned int face_count;
    fix detection_radius;
    int laser_radius_squared; /* (detection_radius >> 8)^2; radius < 128 units */
    const struct mesh_asset *lod; /* low-poly stand-in for small screen radii; NULL if none */
    unsigned char dot_colour; /* fixed palette index; bypasses face/fog lookups */
    unsigned char roll_max; /* sine-table angle steps per VSync tick */
    unsigned char pitch_max;
    unsigned char fire_interval; /* VSync ticks; timer reload is interval - 1 */
    unsigned char weapon; /* SHIP_WEAPON_*; NONE for non-ship assets */
    unsigned char fire_range_shift; /* exclusive 16.16 nose range: 1 << shift */
    unsigned char speed_shift; /* halve forward speed and pursuit per bit */
    unsigned char part_count; /* 0/1: legacy path; occupies the old padding byte */
    const mesh_part_t *parts; /* contiguous face/line ranges; NULL for one part */
    const mesh_plane_t *planes;
    const unsigned char *part_orders; /* [1 << plane_count][part_count], far to near */
    unsigned int plane_count;
    const mesh_line_t *lines;
    unsigned int line_count;
    /* Optional, three words per triangle. Word 0: bits 0..2 enable AB/BC/CA;
     * high bytes hold their palette indices. Words 1..2: one partner
     * halfword per edge (p0 | p1 << 16, p2), see FACE_LINE_*. Drawn only
     * with visible owner triangles. */
    const unsigned int *face_lines;
    quad_t *quads; /* writable like faces; NULL if none */
    unsigned int quad_count;
    /* Optional, four words per quad: enables (bits 0..3) and colours 0..2,
     * p0 | p1 << 16, p2 | p3 << 16, colour 3. */
    const unsigned int *quad_lines;
} mesh_asset_t;

/* Face-line partner halfword: bits 0..5 are the vertex after the shared edge
 * in the one opposite-wound partner face, bits 6..11 the next one when the
 * partner is a quad. The edge is drawn once, by the later-painted visible
 * owner; TIE marks the owner painted later when both share a depth bucket
 * (triangles drain before quads, each kind by descending index).
 * UNSHARED edges draw with every visible owner. ODD marks a quad partner
 * whose shared edge starts at its corner 1 or 3, so its queue_quads a-c
 * split is the diagonal from the edge end rather than the edge start. */
#define FACE_LINE_VERTEX       0x3Fu
#define FACE_LINE_PARTNER_D    6
#define FACE_LINE_PARTNER_QUAD 0x1000u
#define FACE_LINE_TIE          0x2000u
#define FACE_LINE_UNSHARED     0x4000u
#define FACE_LINE_PARTNER_ODD  0x8000u

extern const mesh_asset_t g_mesh_assets[MESH_COUNT];

#endif /* MESHES_H */
