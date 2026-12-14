#include "gcs_cloud.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int bound(int value, int lo, int hi) { return value < lo ? lo : value > hi ? hi : value; }
void gcs_cloud_init(gcs_cloud_t *c)
{
    memset(c, 0, sizeof(*c));
    c->selected = c->confirmed = -1;
    c->zoom = 1;
    c->span = 1;
    c->view = 1;
    gcs_cloud_set_camera(c,0.785398f,0.523599f);
    c->draw_limit=GCS_CLOUD_DRAW_MAX;
    c->cell_pixels=GCS_CLOUD_CELL_PIXELS_DEFAULT;
}

void gcs_cloud_release(gcs_cloud_t *c)
{
    free(c->points);
    free(c->pixels);
    free(c->occupied);
    free(c->color_indices);
    gcs_cloud_init(c);
}

bool gcs_cloud_reserve_points(gcs_cloud_t *c, unsigned count)
{
    if (count>GCS_CLOUD_MAX) return false;
    if (count<=c->point_capacity) return true;
    gcs_cloud_point_t *points=realloc(c->points,count*sizeof(*points));
    if (!points) return false;
    c->points=points;
    c->point_capacity=count;
    return true;
}

/* Optional ground-layer colors are bound to the count and exact XYZ order of the GCP. */
static void load_ground_colors(gcs_cloud_t *c, const char *path)
{
    char color_path[1024];
    int length=snprintf(color_path,sizeof(color_path),"%s.ground",path);
    if (length<0 || (size_t)length>=sizeof(color_path)) return;
    FILE *f=fopen(color_path,"rb");
    if (!f) return;

    char header[96], extra;
    unsigned count, fingerprint;
    uint8_t palette[256][3];
    if (!fgets(header,sizeof(header),f) ||
        sscanf(header,"GCSGROUND1 %u %8x %c",&count,&fingerprint,&extra)!=2 ||
        count!=c->count || fread(palette,3,256,f)!=256) {
        fclose(f);
        return;
    }
    const uint8_t *xyz=(const uint8_t *)c->points;
    uint32_t actual=2166136261u;
    for (size_t i=0;i<(size_t)count*12;++i)
        actual=(actual^xyz[i])*16777619u;
    if (actual!=fingerprint) {
        fclose(f);
        return;
    }

    uint8_t *indices=malloc(count);
    bool ok=indices && fread(indices,1,count,f)==count && fgetc(f)==EOF && !ferror(f);
    fclose(f);
    if (!ok) {
        free(indices);
        return;
    }
    for (unsigned i=0;i<256;++i)
        c->color_palette[i]=((uint32_t)palette[i][0]<<16)|((uint32_t)palette[i][1]<<8)|palette[i][2];
    c->color_indices=indices;
}

/* ASCII header + little-endian float32 XYZ. Checked before any publish to UI. */
bool gcs_cloud_load(gcs_cloud_t *c, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(c->error, sizeof(c->error), "点云文件未找到"); return false; }
    char header[192], frame[64], extra;
    unsigned count;
    bool ok = fgets(header, sizeof(header), f) &&
        sscanf(header, "GCSPOINTS1 %u %63s %c", &count, frame, &extra) == 2 &&
        count > 0 && count <= GCS_CLOUD_MAX;
    long offset = ftell(f);
    if (ok) {
        fseek(f, 0, SEEK_END);
        ok = ftell(f) == offset + (long)count * 12;
        fseek(f, offset, SEEK_SET);
    }
    /* Stage at most 2.4 MB and publish only after full validation. */
    gcs_cloud_point_t *staged=ok ? malloc(count*sizeof(*staged)) : NULL;
    if(ok && !staged) ok=false;
    unsigned char *payload=(unsigned char *)staged;
    if (ok) ok=fread(payload,12,count,f)==count;
    float lo[3] = {0}, hi[3] = {0};
    for (unsigned i = 0; ok && i < count; ++i) {
        const unsigned char *bytes=payload+12*i;
        float values[3]={0};
        for (int axis = 0; ok && axis < 3; ++axis) {
            uint32_t bits = (uint32_t)bytes[axis*4] | (uint32_t)bytes[axis*4+1]<<8 |
                (uint32_t)bytes[axis*4+2]<<16 | (uint32_t)bytes[axis*4+3]<<24;
            float v; memcpy(&v, &bits, 4);
            values[axis]=v;
            ok = isfinite(v) && fabsf(v) <= 1000000;
            if (!i || v < lo[axis]) lo[axis] = v;
            if (!i || v > hi[axis]) hi[axis] = v;
        }
        if(ok) staged[i]=(gcs_cloud_point_t){values[0],values[1],values[2]};
    }
    fclose(f);
    if (!ok) { free(staged);snprintf(c->error, sizeof(c->error), "点云格式错误或超过点数上限"); return false; }
    free(c->points);
    free(c->color_indices);
    c->color_indices=NULL;
    c->points=staged;
    c->point_capacity=count;
    c->count = count;
    load_ground_colors(c,path);
    c->topo_node_count = c->topo_edge_count = 0;
    c->route_count=0;
    snprintf(c->frame, sizeof(c->frame), "%s", frame);
    c->span = 0.01f;
    for (int axis=0; axis<3; ++axis) {
        c->lower[axis]=lo[axis];
        c->upper[axis]=hi[axis];
        c->center[axis]=(lo[axis]+hi[axis])*0.5f;
        if (hi[axis]-lo[axis] > c->span) c->span=hi[axis]-lo[axis];
    }
    c->error[0]=0;
    c->view = 1;
    gcs_cloud_set_camera(c,0.785398f,0.523599f);
    c->confirmed = -1;
    gcs_cloud_fit(c);
    return true;
}

bool gcs_cloud_load_topology(gcs_cloud_t *c, const char *path)
{
    c->topo_node_count = c->topo_edge_count = 0;
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    unsigned nodes, edges;
    bool ok = fscanf(file, "GCSTOPO1 %u %u", &nodes, &edges) == 2 &&
        nodes > 0 && nodes <= GCS_TOPO_NODES && edges <= GCS_TOPO_EDGES;
    for (unsigned i=0; ok && i<nodes; ++i) {
        gcs_cloud_point_t *p = &c->topo_nodes[i];
        ok = fscanf(file, "%f %f %f", &p->x, &p->y, &p->z) == 3 &&
            fabsf(p->x)<=1000000 && fabsf(p->y)<=1000000 && fabsf(p->z)<=1000000;
    }
    for (unsigned i=0; ok && i<edges; ++i) {
        unsigned a, b;
        ok = fscanf(file, "%u %u", &a, &b) == 2 && a<nodes && b<nodes && a!=b;
        if (ok) { c->topo_edges[i][0]=(uint16_t)a; c->topo_edges[i][1]=(uint16_t)b; }
    }
    char extra;
    ok = ok && fscanf(file, " %c", &extra) == EOF;
    fclose(file);
    if (ok) { c->topo_node_count=nodes; c->topo_edge_count=edges; }
    return ok;
}

void gcs_cloud_fit(gcs_cloud_t *c)
{
    c->zoom=1; c->pan_x=c->pan_y=0;
    c->selected=-1; c->candidate_count=0;
    c->drawn=0;
    c->projected_route_count=0;
    c->cursor_x=c->width/2; c->cursor_y=c->height/2;
    c->stick_centered=false;
}
void gcs_cloud_pan(gcs_cloud_t *c, float dx, float dy)
{
    float pan_screens=fmaxf(8.0f,c->zoom*0.6f);
    float max_x=c->width*pan_screens, max_y=c->height*pan_screens;
    c->pan_x=fmaxf(-max_x, fminf(max_x,c->pan_x+dx));
    c->pan_y=fmaxf(-max_y, fminf(max_y,c->pan_y+dy));
    c->selected=-1; c->candidate_count=0;
}
void gcs_cloud_zoom(gcs_cloud_t *c, float factor)
{
    if (!isfinite(factor) || factor<=0) return;
    float next=fmaxf(GCS_CLOUD_ZOOM_MIN,fminf(GCS_CLOUD_ZOOM_MAX,c->zoom*factor));
    c->pan_x*=next/c->zoom; c->pan_y*=next/c->zoom; c->zoom=next;
    c->selected=-1; c->candidate_count=0;
}

void gcs_cloud_set_camera(gcs_cloud_t *c, float yaw, float pitch)
{
    float cy=cosf(yaw), sy=sinf(yaw), cp=cosf(pitch), sp=sinf(pitch);
    c->camera=(gcs_cloud_camera_t){{cy,-sy,0},{sy*sp,cy*sp,cp},{-sy*cp,-cy*cp,sp}};
}

static void rotate_axes(gcs_cloud_point_t *axis,gcs_cloud_point_t *depth,float angle)
{
    float cosine=cosf(angle), sine=sinf(angle);
    gcs_cloud_point_t a=*axis, d=*depth;
    *axis=(gcs_cloud_point_t){a.x*cosine+d.x*sine,a.y*cosine+d.y*sine,a.z*cosine+d.z*sine};
    *depth=(gcs_cloud_point_t){d.x*cosine-a.x*sine,d.y*cosine-a.y*sine,d.z*cosine-a.z*sine};
}

void gcs_cloud_orbit(gcs_cloud_t *c, float dx, float dy)
{
    /* Rotate around the current screen axes, including when viewing from below. */
    if (dx) rotate_axes(&c->camera.right,&c->camera.depth,dx*0.008f);
    if (dy) rotate_axes(&c->camera.up,&c->camera.depth,-dy*0.008f);
    c->selected=-1;
    c->candidate_count=0;
}

static float projection_scale(const gcs_cloud_t *c)
{
    float scale=fminf(c->width,c->height)*0.78f/c->span*c->zoom;
    return c->view==1 ? scale*0.707107f : scale;
}

static void screen_position(const gcs_cloud_t *c, float scale, gcs_cloud_point_t point,
                            float *sx, float *sy)
{
    float x=point.x-c->center[0], y=point.y-c->center[1], z=point.z-c->center[2];
    float u=x, v=y;
    if (c->view==1) {
        gcs_cloud_point_t right=c->camera.right, up=c->camera.up;
        u=right.x*x+right.y*y+right.z*z;
        v=up.x*x+up.y*y+up.z*z;
    }
    if (c->view==2) v=z;
    *sx=c->width*0.5f+c->pan_x+u*scale;
    *sy=c->height*0.5f+c->pan_y-v*scale;
}

void gcs_cloud_screen_position(const gcs_cloud_t *c, gcs_cloud_point_t point, float *x, float *y)
{
    screen_position(c,projection_scale(c),point,x,y);
}

typedef struct { float low[2], high[2]; } gcs_view_bounds_t;

static void include_point(gcs_view_bounds_t *bounds, float x, float y)
{
    bounds->low[0]=fminf(bounds->low[0],x);
    bounds->high[0]=fmaxf(bounds->high[0],x);
    bounds->low[1]=fminf(bounds->low[1],y);
    bounds->high[1]=fmaxf(bounds->high[1],y);
}

static gcs_view_bounds_t fit_point_bounds(const gcs_cloud_t *c, float scale, gcs_view_bounds_t full)
{
    if (c->count<2000) return full;
    enum { BINS=128 };
    unsigned histogram[2][BINS]={{0}};
    float step[2]={(full.high[0]-full.low[0])/BINS,(full.high[1]-full.low[1])/BINS};
    for (unsigned i=0;i<c->count;++i) {
        float xy[2];
        screen_position(c,scale,c->points[i],&xy[0],&xy[1]);
        for (unsigned axis=0;axis<2;++axis) {
            if (step[axis]<=0) continue;
            int bin=bound((int)((xy[axis]-full.low[axis])/step[axis]),0,BINS-1);
            ++histogram[axis][bin];
        }
    }
    /* Estimate the dense extent using 0.5% at each end of each axis.
     * Only the camera changes. The full map is still available when zooming out. */
    unsigned tail=c->count/200;
    gcs_view_bounds_t fitted=full;
    for (unsigned axis=0;axis<2;++axis) {
        int first=0, last=BINS-1;
        unsigned count=tail;
        while (first<last && histogram[axis][first]<=count) count-=histogram[axis][first++];
        count=tail;
        while (last>first && histogram[axis][last]<=count) count-=histogram[axis][last--];
        fitted.low[axis]=full.low[axis]+first*step[axis];
        fitted.high[axis]=full.high[axis]-(BINS-1-last)*step[axis];
    }
    return fitted;
}

void gcs_cloud_fit_view(gcs_cloud_t *c, int width, int height, bool include_topology)
{
    gcs_cloud_fit(c);
    if (!c->count || width<=0 || height<=0) return;

    c->width=width;
    c->height=height;
    float scale=projection_scale(c);
    gcs_view_bounds_t full={{INFINITY,INFINITY},{-INFINITY,-INFINITY}};
    for (unsigned i=0;i<c->count;++i) {
        float x,y;
        screen_position(c,scale,c->points[i],&x,&y);
        include_point(&full,x,y);
    }
    gcs_view_bounds_t fitted=fit_point_bounds(c,scale,full);
    unsigned topology=include_topology ? c->topo_node_count : 0;
    for (unsigned i=0;i<topology+c->route_count;++i) {
        gcs_cloud_point_t point=i<topology ? c->topo_nodes[i] : c->points[c->route[i-topology]];
        float x,y;
        screen_position(c,scale,point,&x,&y);
        include_point(&fitted,x,y);
    }
    /* Cap the framing gain from sparse edges and leave room for route markers. */
    float full_extent=fmaxf((full.high[0]-full.low[0])/width,(full.high[1]-full.low[1])/height);
    float extent=fmaxf((fitted.high[0]-fitted.low[0])/width,(fitted.high[1]-fitted.low[1])/height);
    extent=fmaxf(extent,full_extent/1.30f);
    float fill=c->route_count ? 0.90f : 0.94f;
    if (extent>0) c->zoom=fmaxf(GCS_CLOUD_ZOOM_MIN,fminf(GCS_CLOUD_ZOOM_MAX,fill/extent));
    c->pan_x=(width-fitted.low[0]-fitted.high[0])*0.5f*c->zoom;
    c->pan_y=(height-fitted.low[1]-fitted.high[1])*0.5f*c->zoom;
}

static void pick_stick(gcs_cloud_t *c);

void gcs_cloud_project(gcs_cloud_t *c, int width, int height, bool moving)
{
    c->width=width; c->height=height; c->moving=moving; c->drawn=0;
    c->projected_route_count=0;
    if (width<=0 || height<=0) return;
    c->cursor_x=bound(c->cursor_x,0,width-1); c->cursor_y=bound(c->cursor_y,0,height-1);
    /* Use the same grid and budget during and after a drag. */
    unsigned shift=c->cell_pixels==1 ? 0 : c->cell_pixels==4 ? 2 : 1;
    unsigned cell=1u<<shift;
    unsigned columns=((unsigned)width+cell-1)/cell, rows=((unsigned)height+cell-1)/cell;
    size_t occupied_bytes=((size_t)columns*rows+7)/8;
    if (occupied_bytes>c->occupied_bytes) {
        uint8_t *occupied=realloc(c->occupied,occupied_bytes);
        if (!occupied) return;
        c->occupied=occupied;
        c->occupied_bytes=occupied_bytes;
    }
    memset(c->occupied,0,occupied_bytes);
    unsigned count=c->input_limit && c->input_limit<c->count ? c->input_limit : c->count;
    unsigned budget=c->draw_limit<GCS_CLOUD_DRAW_MAX ? c->draw_limit : GCS_CLOUD_DRAW_MAX;
    if (budget>count) budget=count;
    if (budget>c->pixel_capacity) {
        gcs_cloud_pixel_t *pixels=realloc(c->pixels,budget*sizeof(*pixels));
        if (pixels) { c->pixels=pixels; c->pixel_capacity=budget; }
        else budget=c->pixel_capacity;
    }
    float scale=projection_scale(c);
    /* Route markers use the exact selected XYZ, independently of display sampling. */
    for (unsigned i=0;i<c->route_count;++i) {
        float x,y;
        screen_position(c,scale,c->points[c->route[i]],&x,&y);
        c->route_pixels[i][0]=(int16_t)fmaxf(-30000,fminf(30000,x));
        c->route_pixels[i][1]=(int16_t)fmaxf(-30000,fminf(30000,y));
    }
    c->projected_route_count=c->route_count;
    /* Project both layers with the same camera. Only cloud pixels enter the picker. */
    for (unsigned i=0; i<c->topo_node_count+count; ++i) {
        bool topology=i<c->topo_node_count;
        unsigned index=topology ? i : i-c->topo_node_count;
        if (!topology && c->drawn>=budget) break;
        gcs_cloud_point_t point=topology ? c->topo_nodes[index] : c->points[index];
        float fx,fy;
        screen_position(c,scale,point,&fx,&fy);
        if (topology) {
            c->topo_pixels[index][0]=(int16_t)fmaxf(-30000,fminf(30000,fx));
            c->topo_pixels[index][1]=(int16_t)fmaxf(-30000,fminf(30000,fy));
            continue;
        }
        if (fx<2 || fy<2 || fx>width-3 || fy>height-3) continue;
        int sx=(int)fx, sy=(int)fy;
        unsigned slot=((unsigned)sy>>shift)*columns+((unsigned)sx>>shift);
        if (c->occupied[slot/8] & (1u<<(slot%8))) continue;
        c->occupied[slot/8]|=(uint8_t)(1u<<(slot%8));
        c->pixels[c->drawn++]=(gcs_cloud_pixel_t){(int16_t)sx,(int16_t)sy,(int32_t)index};
    }
    if (c->cursor_mode) pick_stick(c);
}

static bool pick(gcs_cloud_t *c, int x, int y, int radius, bool world_space)
{
    float distances[GCS_CLOUD_CANDIDATES];
    c->candidate_count=0; c->candidate_cursor=0; c->selected=-1;
    c->cursor_x=bound(x,0,c->width-1); c->cursor_y=bound(y,0,c->height-1);
    for (unsigned i=0; i<c->drawn; ++i) {
        int dx=c->pixels[i].x-x, dy=c->pixels[i].y-y;
        float d=(float)(dx*dx+dy*dy);
        if (d>radius*radius) continue;
        if (world_space) {
            gcs_cloud_point_t p=c->points[c->pixels[i].index];
            float a=p.x-c->stick_target[0], b=p.y-c->stick_target[1], z=p.z-c->stick_target[2];
            d=a*a+b*b+z*z;
        }
        unsigned pos=0;
        while (pos<c->candidate_count && distances[pos]<=d) ++pos;
        if (pos>=GCS_CLOUD_CANDIDATES) continue;
        unsigned end=c->candidate_count<GCS_CLOUD_CANDIDATES ? c->candidate_count++ : GCS_CLOUD_CANDIDATES-1;
        for (unsigned j=end;j>pos;--j) { distances[j]=distances[j-1]; c->candidates[j]=c->candidates[j-1]; }
        distances[pos]=d; c->candidates[pos]=c->pixels[i].index;
    }
    if (c->candidate_count) c->selected=c->candidates[0];
    return c->selected>=0;
}
bool gcs_cloud_pick(gcs_cloud_t *c, int x, int y, int radius)
{
    return pick(c,x,y,radius,false);
}

static void pick_stick(gcs_cloud_t *c)
{
    int selected=c->candidate_cursor ? c->selected : -1;
    float x,y;
    gcs_cloud_point_t p={c->stick_target[0],c->stick_target[1],c->stick_target[2]};
    screen_position(c,projection_scale(c),p,&x,&y);
    pick(c,(int)x,(int)y,48,true);
    for (unsigned i=0;i<c->candidate_count;i++) {
        if (c->candidates[i]!=selected) continue;
        c->candidate_cursor=i;
        c->selected=selected;
        break;
    }
}

void gcs_cloud_start_stick(gcs_cloud_t *c)
{
    if (c->selected>=0) {
        gcs_cloud_point_t p=c->points[c->selected];
        c->stick_target[0]=p.x; c->stick_target[1]=p.y; c->stick_target[2]=p.z;
    } else {
        memcpy(c->stick_target,c->center,sizeof(c->stick_target));
    }
    c->cursor_mode=true;
    c->stick_centered=false;
}
bool gcs_cloud_cycle(gcs_cloud_t *c)
{
    if (!c->candidate_count) return false;
    c->candidate_cursor=(c->candidate_cursor+1)%c->candidate_count;
    c->selected=c->candidates[c->candidate_cursor];
    return true;
}
bool gcs_cloud_confirm(gcs_cloud_t *c)
{
    if (c->selected<0 || (unsigned)c->selected>=c->count) return false;
    c->confirmed=c->selected;
    return true;
}
bool gcs_cloud_can_append_route(const gcs_cloud_t *c)
{
    return c->selected>=0 && (unsigned)c->selected<c->count && c->route_count<GCS_CLOUD_ROUTE_MAX &&
        (!c->route_count || c->route[c->route_count-1]!=c->selected);
}

bool gcs_cloud_append_route(gcs_cloud_t *c)
{
    if (!gcs_cloud_can_append_route(c) || !gcs_cloud_confirm(c)) return false;
    c->route[c->route_count++]=c->confirmed;
    return true;
}

void gcs_cloud_undo_route(gcs_cloud_t *c)
{
    if (!c->route_count) return;
    c->route_count--;
    if (c->projected_route_count>c->route_count) c->projected_route_count=c->route_count;
    c->confirmed=c->route_count ? c->route[c->route_count-1] : -1;
    c->selected=-1;
    c->candidate_count=0;
}

bool gcs_cloud_stick(gcs_cloud_t *c, int x, int y, int z, bool fresh)
{
    if (!fresh || !c->cursor_mode) { c->stick_centered=false; return false; }
    x=bound(x,-1000,1000); y=bound(y,-1000,1000); z=bound(z,-1000,1000);
    if (abs(x)<150 && abs(y)<150 && abs(z)<150) { c->stick_centered=true; return false; }
    if (!c->stick_centered) return false;
    float scale=projection_scale(c);
    if (scale<=0) return false;
    float step=0.016f*fminf(c->width,c->height)/(1000*scale);
    float right=abs(x)<150 ? 0 : x*step;
    float forward=abs(y)<150 ? 0 : y*step;
    float vertical=abs(z)<150 ? 0 : z*step;
    gcs_cloud_point_t horizontal=c->view==1 ? c->camera.right : (gcs_cloud_point_t){1,0,0};
    float length=hypotf(horizontal.x,horizontal.y);
    if (length<0.001f) horizontal=(gcs_cloud_point_t){1,0,0};
    else { horizontal.x/=length; horizontal.y/=length; }
    float change[]={horizontal.x*right-horizontal.y*forward,
        horizontal.y*right+horizontal.x*forward,vertical};
    for (unsigned axis=0;axis<3;axis++)
        c->stick_target[axis]=fmaxf(c->lower[axis],fminf(c->upper[axis],c->stick_target[axis]+change[axis]));
    c->candidate_cursor=0;
    pick_stick(c);
    return true;
}
