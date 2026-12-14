#ifndef GCS_CLOUD_H
#define GCS_CLOUD_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

/* The local asset and visible point budgets are independent of the B wire format. */
#define GCS_CLOUD_MAX 200000u
#define GCS_CLOUD_DRAW_MAX 100000u
#define GCS_CLOUD_CELL_PIXELS_DEFAULT 1u
#define GCS_CLOUD_ZOOM_MIN 0.5f
#define GCS_CLOUD_ZOOM_MAX 48.0f
#define GCS_CLOUD_CANDIDATES 16u
#define GCS_CLOUD_ROUTE_MAX 64u
#define GCS_TOPO_NODES 256u
#define GCS_TOPO_EDGES 1024u
typedef struct { float x, y, z; } gcs_cloud_point_t;
typedef struct { int16_t x, y; int32_t index; } gcs_cloud_pixel_t;
typedef struct { gcs_cloud_point_t right, up, depth; } gcs_cloud_camera_t;
typedef struct {
    gcs_cloud_point_t *points;
    gcs_cloud_pixel_t *pixels;
    uint8_t *occupied;
    uint8_t *color_indices;
    uint32_t color_palette[256];
    size_t occupied_bytes;
    unsigned point_capacity, pixel_capacity, draw_limit, cell_pixels, input_limit;
    gcs_cloud_point_t topo_nodes[GCS_TOPO_NODES];
    uint16_t topo_edges[GCS_TOPO_EDGES][2];
    int16_t topo_pixels[GCS_TOPO_NODES][2];
    unsigned topo_node_count, topo_edge_count;
    int32_t candidates[GCS_CLOUD_CANDIDATES];
    int32_t route[GCS_CLOUD_ROUTE_MAX];
    int16_t route_pixels[GCS_CLOUD_ROUTE_MAX][2];
    unsigned route_count, projected_route_count;
    unsigned count, drawn, candidate_count, candidate_cursor, view;
    int selected, confirmed, width, height, cursor_x, cursor_y;
    float center[3], lower[3], upper[3], stick_target[3], span, zoom, pan_x, pan_y;
    gcs_cloud_camera_t camera;
    bool moving, cursor_mode, stick_centered;
    char frame[64], error[120];
} gcs_cloud_t;

void gcs_cloud_init(gcs_cloud_t *cloud);
void gcs_cloud_release(gcs_cloud_t *cloud);
bool gcs_cloud_reserve_points(gcs_cloud_t *cloud, unsigned count);
bool gcs_cloud_load(gcs_cloud_t *cloud, const char *path);
bool gcs_cloud_load_topology(gcs_cloud_t *cloud, const char *path);
void gcs_cloud_fit(gcs_cloud_t *cloud);
void gcs_cloud_fit_view(gcs_cloud_t *cloud, int width, int height, bool include_topology);
void gcs_cloud_project(gcs_cloud_t *cloud, int width, int height, bool moving);
void gcs_cloud_pan(gcs_cloud_t *cloud, float dx, float dy);
void gcs_cloud_screen_position(const gcs_cloud_t *cloud, gcs_cloud_point_t point, float *x, float *y);
void gcs_cloud_set_camera(gcs_cloud_t *cloud, float yaw, float pitch);
void gcs_cloud_orbit(gcs_cloud_t *cloud, float dx, float dy);
void gcs_cloud_zoom(gcs_cloud_t *cloud, float factor);
bool gcs_cloud_pick(gcs_cloud_t *cloud, int x, int y, int radius);
bool gcs_cloud_cycle(gcs_cloud_t *cloud);
bool gcs_cloud_confirm(gcs_cloud_t *cloud);
bool gcs_cloud_can_append_route(const gcs_cloud_t *cloud);
bool gcs_cloud_append_route(gcs_cloud_t *cloud);
void gcs_cloud_undo_route(gcs_cloud_t *cloud);
/* Normalized axes -1000..1000; a fresh center is required after interruption. */
void gcs_cloud_start_stick(gcs_cloud_t *cloud);
bool gcs_cloud_stick(gcs_cloud_t *cloud, int x, int y, int z, bool fresh);
#endif
