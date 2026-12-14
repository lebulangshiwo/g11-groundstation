#define _POSIX_C_SOURCE 200809L
#include "gcs_cloud_view.h"
#include "gcs_palette.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

LV_FONT_DECLARE(gcs_font_32);
enum { CANVAS_WIDTH = 1392, CANVAS_HEIGHT = 560, TOOL_X = 1440, TOOL_WIDTH = 424 };
enum { STICK_NEUTRAL, STICK_LEFT_X, STICK_LEFT_Y, STICK_RIGHT_Z, STICK_READY };
typedef struct {
    uint16_t neutral[GCS_STICK_CHANNELS];
    struct { unsigned channel; int direction, extent; } axes[3];
    unsigned step, steady, pending_channel;
    int pending_delta;
    int position[3];
    bool returning, sampled;
    uint64_t last_sample;
} stick_map_t;

static void load_stick_map(stick_map_t *map)
{
    const char *config=getenv("GCS_STICK_LAYOUT");
    int channels[3], neutral, extent;
    char extra;
    if (!config || sscanf(config,"%d,%d,%d,%d,%d%c",
            &channels[0],&channels[1],&channels[2],&neutral,&extent,&extra)!=5 ||
        extent<80 || neutral<extent || neutral>65535-extent) return;
    for (unsigned i=0;i<3;i++) {
        if (channels[i]<-GCS_STICK_CHANNELS || channels[i]>GCS_STICK_CHANNELS || !channels[i]) return;
        for (unsigned previous=0;previous<i;previous++)
            if (abs(channels[i])==abs(channels[previous])) return;
    }
    for (unsigned i=0;i<3;i++) {
        unsigned channel=(unsigned)abs(channels[i])-1;
        map->axes[i].channel=channel;
        map->axes[i].direction=channels[i]>0 ? 1 : -1;
        map->axes[i].extent=extent;
        map->neutral[channel]=(uint16_t)neutral;
    }
    map->step=STICK_READY;
}

struct gcs_cloud_view {
    gcs_cloud_t cloud;
    gcs_cloud_t *local_cloud;
    gcs_cloud_point_t aircraft;
    bool ground_faded, follow, aircraft_valid, aircraft_demo;
    stick_map_t stick;
    char live_frame[129];
    uint64_t live_sequence;
    unsigned live_source_points;
    bool live, live_available, live_fresh, live_simulated;
    gcs_model_t *model;
    lv_obj_t *parent, *canvas, *status, *coords, *hint, *route_status, *buttons[CLOUD_CONTROLS];
    lv_timer_t *timer;
    bool pan_mode, show_topology;
    bool visible, picking, pressed, dragged, dirty, pressed_on_loupe;
    int start_x, start_y, last_x, last_y;
    float pinch_span, pinch_x, pinch_y;
    FILE *benchmark;
    unsigned benchmark_frame;
    uint64_t benchmark_previous;
};
static lv_obj_t *text(lv_obj_t *parent, const char *value, int x, int y, int width)
{
    lv_obj_t *o=lv_label_create(parent);
    lv_obj_set_pos(o,x,y); lv_obj_set_width(o,width);
    lv_obj_set_style_text_font(o,&gcs_font_32,0);
    lv_obj_set_style_text_color(o,lv_color_hex(GCS_COLOR_TEXT),0);
    lv_label_set_text(o,value);
    return o;
}
static void set_text(lv_obj_t *o, const char *value)
{
    if (strcmp(lv_label_get_text(o),value)) lv_label_set_text(o,value);
}
static void enabled(lv_obj_t *o, bool yes)
{
    if (yes) lv_obj_clear_state(o,LV_STATE_DISABLED); else lv_obj_add_state(o,LV_STATE_DISABLED);
}
static void checked(lv_obj_t *o, bool active)
{
    if (active && !lv_obj_has_state(o, LV_STATE_CHECKED)) lv_obj_add_state(o, LV_STATE_CHECKED);
    if (!active && lv_obj_has_state(o, LV_STATE_CHECKED)) lv_obj_clear_state(o, LV_STATE_CHECKED);
}
static void update_labels(gcs_cloud_view_t *v)
{
    gcs_cloud_t *c=&v->cloud;
    char buf[256];
    const char *views[]={"俯视 XY","三维 XYZ","侧视 XZ"};
    snprintf(buf,sizeof(buf),"本地点云 / %s / %u 点 / 显示 %u / %.1fx / 坐标待核验",
        views[c->view],c->count,c->drawn,(double)c->zoom);
    if (v->live) snprintf(buf,sizeof(buf),"%s / %s / %u 点 / %.1fx",
        v->live_simulated ? "B 路模拟点云" : "B 路实时点云", v->live_fresh && c->count ? views[c->view] : "等待有效数据",
        c->drawn,(double)c->zoom);
    if (v->aircraft_demo && v->aircraft_valid) {
        size_t used=strlen(buf);
        snprintf(buf+used,sizeof(buf)-used," / 模拟飞机");
    }
    set_text(v->status,buf);
    set_text(lv_obj_get_child(v->buttons[CLOUD_FOLLOW],0),
        v->follow ? (v->aircraft_valid ? "退出跟随" : "等待定位") : "跟随飞机");
    checked(v->buttons[CLOUD_FOLLOW],v->follow);
    checked(v->buttons[CLOUD_GROUND],v->ground_faded && c->color_indices);
    enabled(v->buttons[CLOUD_GROUND],c->color_indices!=NULL);
    enabled(v->buttons[CLOUD_FOLLOW],c->count>0);
    if (v->live) snprintf(buf,sizeof(buf),"只读预览\n坐标系 %.80s\n接收 %u 点",c->count ? v->live_frame : "--",c->count ? v->live_source_points : 0);
    else if (!c->count) snprintf(buf,sizeof(buf),"%s\n请先在电脑生成遥控器点云预览文件。",c->error);
    else if(c->selected<0 && c->confirmed<0) snprintf(buf,sizeof(buf),"X --    Y --    Z --\n坐标系 %s",c->frame);
    else {
        int index=c->selected>=0 ? c->selected : c->confirmed;
        gcs_cloud_point_t p=c->points[index];
        snprintf(buf,sizeof(buf),"X  %.3f m\nY  %.3f m\nZ  %.3f m\n%s",(double)p.x,(double)p.y,(double)p.z,
            c->confirmed==index ? "已加入路线" : "待加入");
        if (c->selected>=0 && c->candidate_count>1) {
            size_t used=strlen(buf);
            snprintf(buf+used,sizeof(buf)-used,"  ·  候选 %u/%u",c->candidate_cursor+1,c->candidate_count);
        }
    }
    set_text(v->coords,buf);
    snprintf(buf,sizeof(buf),"路线 %u/%u",c->route_count,GCS_CLOUD_ROUTE_MAX);
    set_text(v->route_status,buf);
    if (v->live) lv_obj_add_flag(v->route_status,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(v->route_status,LV_OBJ_FLAG_HIDDEN);
    const char *stick_steps[]={"双杆回中并保持", "左摇杆向右推到底并保持",
        "左摇杆向前推到底并保持", "右摇杆向上推到底并保持", "左杆移动 XY，右杆升降 Z"};
    const char *stick_hint=!v->stick.sampled ? "等待摇杆数据" :
        v->stick.returning ? "将刚才的摇杆移回中位" : stick_steps[v->stick.step];
    char stick_values[256];
    if (v->stick.sampled && v->stick.step==STICK_READY) {
        snprintf(stick_values,sizeof(stick_values),
            "目标 X %.2f    Y %.2f    Z %.2f m\n左杆 X %+d%%    Y %+d%%    右杆 Z %+d%%",
            (double)c->stick_target[0],(double)c->stick_target[1],(double)c->stick_target[2],
            v->stick.position[0]/10,v->stick.position[1]/10,v->stick.position[2]/10);
        stick_hint=stick_values;
    }
    set_text(v->hint,c->cursor_mode ? stick_hint :
        c->view==1 && !v->pan_mode ? (v->picking ? "轻点选点，双指平移和缩放" : "单指旋转，双指平移和缩放") :
        (v->picking ? "拖动平移，轻点吸附选点" : "拖动平移，切换视角可进入三维"));
    const char *pick_label=v->picking ? "选点中" : "触屏选点";
    set_text(lv_obj_get_child(v->buttons[CLOUD_PICK_MODE],0),pick_label);
    set_text(lv_obj_get_child(v->buttons[CLOUD_CURSOR_MODE],0),c->cursor_mode ? "退出摇杆" : "摇杆选点");
    checked(v->buttons[CLOUD_PICK_MODE],v->picking);
    checked(v->buttons[CLOUD_CURSOR_MODE],c->cursor_mode);
    checked(v->buttons[CLOUD_TOPOLOGY],v->show_topology);
    set_text(lv_obj_get_child(v->buttons[CLOUD_SOURCE],0),v->live ? "本地点云" : "实时点云");
    enabled(v->buttons[CLOUD_SOURCE],v->live_available || v->live);
    enabled(v->buttons[CLOUD_ZOOM_IN],c->zoom<GCS_CLOUD_ZOOM_MAX);
    enabled(v->buttons[CLOUD_ZOOM_OUT],c->zoom>GCS_CLOUD_ZOOM_MIN);
    enabled(v->buttons[CLOUD_TOPOLOGY],!v->live && c->topo_node_count>0);
    enabled(v->buttons[CLOUD_PICK_MODE],!v->live);
    bool can_pick=!c->cursor_mode || v->stick.step==STICK_READY;
    enabled(v->buttons[CLOUD_CURSOR_MODE],!v->live && c->count && v->model->source!=GCS_EXTERNAL);
    enabled(v->buttons[CLOUD_NEXT],!v->live && can_pick && c->candidate_count>1);
    enabled(v->buttons[CLOUD_CONFIRM],!v->live && can_pick && gcs_cloud_can_append_route(c));
    if (v->live) lv_obj_add_flag(v->buttons[CLOUD_ROUTE_UNDO],LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(v->buttons[CLOUD_ROUTE_UNDO],LV_OBJ_FLAG_HIDDEN);
    enabled(v->buttons[CLOUD_ROUTE_UNDO],!v->live && c->route_count>0);
    if (c->cursor_mode && v->model->source!=GCS_EXTERNAL) lv_obj_clear_flag(v->buttons[CLOUD_CALIBRATE],LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(v->buttons[CLOUD_CALIBRATE],LV_OBJ_FLAG_HIDDEN);
}
static void cross(lv_draw_ctx_t *ctx, int x, int y, int radius, uint32_t color)
{
    lv_draw_line_dsc_t d; lv_draw_line_dsc_init(&d);
    d.color=lv_color_hex(color); d.width=2;
    lv_point_t a={(lv_coord_t)(x-radius),(lv_coord_t)y},b={(lv_coord_t)(x+radius),(lv_coord_t)y};
    lv_draw_line(ctx,&d,&a,&b);
    a.x=b.x=(lv_coord_t)x; a.y=(lv_coord_t)(y-radius); b.y=(lv_coord_t)(y+radius);
    lv_draw_line(ctx,&d,&a,&b);
}

static void draw_route(lv_draw_ctx_t *ctx, const lv_area_t *area, const gcs_cloud_t *cloud)
{
    lv_area_t clip;
    /* LVGL may redraw after a tap and before the next projection tick. */
    unsigned count=cloud->projected_route_count;
    if (!count || !_lv_area_intersect(&clip,area,ctx->clip_area)) return;
    const lv_area_t *previous_clip=ctx->clip_area;
    ctx->clip_area=&clip;
    const lv_color_t route_color=lv_color_hex(0xffc65e);
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color=route_color;
    line.width=3;
    lv_point_t positions[GCS_CLOUD_ROUTE_MAX];
    for (unsigned i=0;i<count;++i) {
        positions[i]=(lv_point_t){area->x1+cloud->route_pixels[i][0],area->y1+cloud->route_pixels[i][1]};
        if (i && (positions[i-1].x!=positions[i].x || positions[i-1].y!=positions[i].y))
            lv_draw_line(ctx,&line,&positions[i-1],&positions[i]);
    }
    lv_draw_rect_dsc_t node;
    lv_draw_rect_dsc_init(&node);
    node.bg_color=lv_color_hex(GCS_COLOR_BACKGROUND);
    node.border_color=route_color;
    node.border_width=2;
    node.radius=LV_RADIUS_CIRCLE;
    lv_draw_label_dsc_t caption;
    lv_draw_label_dsc_init(&caption);
    caption.font=&gcs_font_32;
    caption.color=route_color;
    caption.align=LV_TEXT_ALIGN_CENTER;
    for (unsigned i=0;i<count;++i) {
        lv_point_t p=positions[i];
        lv_area_t rect={p.x-22,p.y-22,p.x+22,p.y+22};
        lv_area_t intersection;
        if (!_lv_area_intersect(&intersection,&rect,&clip)) continue;
        lv_draw_rect(ctx,&node,&rect);
        rect.y1=p.y-caption.font->line_height/2;
        char ordinal[8];
        snprintf(ordinal,sizeof(ordinal),"%u",i+1);
        lv_draw_label(ctx,&caption,&rect,ordinal,NULL);
    }
    ctx->clip_area=previous_clip;
}

static unsigned point_shade(const gcs_cloud_t *cloud, uint32_t index, float scale)
{
    int shade=(int)(2.0f+(cloud->points[index].z-cloud->center[2])*scale);
    return (unsigned)(shade<0 ? 0 : shade>3 ? 3 : shade);
}

static void draw_aircraft(lv_draw_ctx_t *ctx, const lv_area_t *area, const gcs_cloud_view_t *v)
{
    if (!v->aircraft_valid) return;
    float x,y;
    gcs_cloud_screen_position(&v->cloud,v->aircraft,&x,&y);
    if (x<21 || y<21 || x>CANVAS_WIDTH-21 || y>CANVAS_HEIGHT-21) return;
    int px=area->x1+(int)x, py=area->y1+(int)y;
    lv_area_t marker={px-20,py-20,px+20,py+20};
    lv_draw_rect_dsc_t style;
    lv_draw_rect_dsc_init(&style);
    style.radius=LV_RADIUS_CIRCLE;
    style.bg_color=lv_color_hex(GCS_COLOR_BACKGROUND);
    style.border_width=2;
    style.border_color=lv_color_hex(v->aircraft_demo ? 0xe8be78 : 0x5ee3a2);
    lv_draw_rect(ctx,&style,&marker);
    lv_draw_label_dsc_t symbol;
    lv_draw_label_dsc_init(&symbol);
    symbol.font=&lv_font_montserrat_28;
    symbol.color=style.border_color;
    symbol.align=LV_TEXT_ALIGN_CENTER;
    marker.y1=py-symbol.font->line_height/2;
    lv_draw_label(ctx,&symbol,&marker,LV_SYMBOL_GPS,NULL);
}

static void draw_cloud(lv_event_t *e)
{
    gcs_cloud_view_t *v=lv_event_get_user_data(e);
    gcs_cloud_t *c=&v->cloud;
    lv_draw_ctx_t *ctx=lv_event_get_draw_ctx(e);
    lv_area_t area; lv_obj_get_coords(v->canvas,&area);
    lv_draw_rect_dsc_t d; lv_draw_rect_dsc_init(&d);
    /* Use the same point colors in the map and in the point-selection loupe. */
    const lv_color_t colors[]={lv_color_hex(0x5386a7),lv_color_hex(0x60aece),
        lv_color_hex(0x8ccdc3),lv_color_hex(0xe5c78c)};
    float shade_scale=4.0f/fmaxf(0.01f,c->span);
    const uint8_t *color_indices=v->ground_faded ? c->color_indices : NULL;
    lv_area_t clip;
    if (_lv_area_intersect(&clip,&area,ctx->clip_area)) {
        /* This opaque canvas uses the SDK's native 32-bit software draw buffer.
         * Plot small dots directly to avoid a rectangle blend for every point. */
        const int stride=lv_area_get_width(ctx->buf_area);
        lv_color_t *buffer=ctx->buf;
        const int dot_size=c->count<=8192 ? 3 : c->cell_pixels==1 ? 1 : 2;
        for (unsigned i=0;i<c->drawn;i++) {
            const gcs_cloud_pixel_t point=c->pixels[i];
            int x=area.x1+point.x, y=area.y1+point.y;
            if (x>clip.x2 || x+dot_size-1<clip.x1 || y>clip.y2 || y+dot_size-1<clip.y1) continue;
            lv_color_t color=color_indices ? lv_color_hex(c->color_palette[color_indices[point.index]]) :
                colors[point_shade(c,point.index,shade_scale)];
            int min_x=x>clip.x1 ? x : clip.x1;
            int max_x=x+dot_size-1<clip.x2 ? x+dot_size-1 : clip.x2;
            int min_y=y>clip.y1 ? y : clip.y1;
            int max_y=y+dot_size-1<clip.y2 ? y+dot_size-1 : clip.y2;
            for (int row=min_y;row<=max_y;row++) {
                lv_color_t *pixel=buffer+(row-ctx->buf_area->y1)*stride+min_x-ctx->buf_area->x1;
                for (int column=min_x;column<=max_x;column++) *pixel++=color;
            }
        }
    }
    if (v->show_topology) {
        lv_area_t clip;
        const lv_area_t *previous_clip=ctx->clip_area;
        if (_lv_area_intersect(&clip, &area, previous_clip)) {
            ctx->clip_area=&clip;
            lv_draw_line_dsc_t edge;
            lv_draw_line_dsc_init(&edge);
            edge.color=lv_color_hex(0x9e9e9e);
            edge.width=2;
            for (unsigned i=0; i<c->topo_edge_count; ++i) {
                const int16_t *a=c->topo_pixels[c->topo_edges[i][0]];
                const int16_t *b=c->topo_pixels[c->topo_edges[i][1]];
                lv_point_t start={area.x1+a[0],area.y1+a[1]};
                lv_point_t end={area.x1+b[0],area.y1+b[1]};
                if (start.x!=end.x || start.y!=end.y) lv_draw_line(ctx,&edge,&start,&end);
            }
            d.bg_color=lv_color_hex(GCS_COLOR_ACCENT);
            for (unsigned i=0; i<c->topo_node_count; ++i) {
                int x=area.x1+c->topo_pixels[i][0],y=area.y1+c->topo_pixels[i][1];
                lv_area_t node={x-2,y-2,x+2,y+2};
                lv_draw_rect(ctx,&d,&node);
            }
            ctx->clip_area=previous_clip;
        }
    }
    draw_route(ctx,&area,c);
    draw_aircraft(ctx,&area,v);
    if(c->cursor_mode || (c->selected>=0 && c->selected!=c->confirmed)) {
        cross(ctx,area.x1+c->cursor_x,area.y1+c->cursor_y,24,0xffffff);
        /* Offset 4x loupe: 180x120, drawn directly, no additional image buffer. */
        int lx=area.x2-194,ly=area.y1+14;
        lv_area_t r={(lv_coord_t)lx,(lv_coord_t)ly,(lv_coord_t)(lx+180),(lv_coord_t)(ly+120)};
        d.bg_color=lv_color_hex(GCS_COLOR_PANEL); d.border_width=1; d.border_color=lv_color_hex(GCS_COLOR_MUTED);
        lv_draw_rect(ctx,&d,&r); d.border_width=0;
        for(unsigned i=0;i<c->drawn;++i) {
            int dx=(c->pixels[i].x-c->cursor_x)*4,dy=(c->pixels[i].y-c->cursor_y)*4;
            if(abs(dx)>86 || abs(dy)>56) continue;
            uint32_t index=c->pixels[i].index;
            d.bg_color=color_indices ? lv_color_hex(c->color_palette[color_indices[index]]) :
                colors[point_shade(c,index,shade_scale)];
            lv_area_t dot={(lv_coord_t)(lx+90+dx-2),(lv_coord_t)(ly+60+dy-2),(lv_coord_t)(lx+90+dx+2),(lv_coord_t)(ly+60+dy+2)};
            lv_draw_rect(ctx,&d,&dot);
        }
        cross(ctx,lx+90,ly+60,14,0xffffff);
    }
    if(c->selected>=0 && c->selected!=c->confirmed) for(unsigned i=0;i<c->drawn;++i) if(c->pixels[i].index==c->selected) {
        cross(ctx,area.x1+c->pixels[i].x,area.y1+c->pixels[i].y,16,GCS_COLOR_WARNING); break;
    }
}
bool gcs_cloud_view_pinch(gcs_cloud_view_t *v, const lv_point_t points[2], bool starting)
{
    if (!v || !v->visible || !v->cloud.count) return false;
    lv_area_t area;
    lv_obj_get_coords(v->canvas,&area);
    if (starting && (!_lv_area_is_point_on(&area,&points[0],0) ||
                     !_lv_area_is_point_on(&area,&points[1],0))) return false;

    float span=fmaxf(20.0f,hypotf(points[1].x-points[0].x,points[1].y-points[0].y));
    float x=(points[0].x+points[1].x)*0.5f-area.x1-CANVAS_WIDTH*0.5f;
    float y=(points[0].y+points[1].y)*0.5f-area.y1-CANVAS_HEIGHT*0.5f;
    if (starting) {
        v->pressed=false;
    } else {
        float motion=fmaxf(fabsf(x-v->pinch_x),fabsf(y-v->pinch_y));
        float spread=fabsf(span-v->pinch_span);
        bool translating=motion>=2 && motion>2.0f*spread;
        bool scaling=!translating && spread>=fmaxf(8.0f,0.025f*v->pinch_span);
        if (motion<2 && !scaling) return true;
        gcs_cloud_t *cloud=&v->cloud;
        float before=cloud->zoom;
        if (motion>=2) v->follow=false;
        if (scaling) gcs_cloud_zoom(cloud,span/v->pinch_span);
        float applied=cloud->zoom/before;
        gcs_cloud_pan(cloud,x-v->pinch_x*applied,y-v->pinch_y*applied);
        if (scaling || translating) v->pinch_span=span;
        v->dirty=true;
    }
    if (starting) v->pinch_span=span;
    v->pinch_x=x;
    v->pinch_y=y;
    return true;
}

static void canvas_event(lv_event_t *e)
{
    gcs_cloud_view_t *v=lv_event_get_user_data(e);
    lv_event_code_t code=lv_event_get_code(e);
    if(code==LV_EVENT_DRAW_MAIN) { draw_cloud(e); return; }
    lv_indev_t *input=lv_indev_get_act();
    if(!input) return;
    lv_point_t p; lv_indev_get_point(input,&p);
    lv_area_t a; lv_obj_get_coords(v->canvas,&a);
    int x=p.x-a.x1,y=p.y-a.y1;
    if(code==LV_EVENT_PRESSED) {
        /* The loupe blocks taps, but a drag can start anywhere on the canvas. */
        int loupe_x=lv_area_get_width(&a)-195;
        v->pressed_on_loupe=(v->cloud.cursor_mode || v->cloud.selected>=0) &&
            x>=loupe_x && x<=loupe_x+180 && y>=14 && y<=134;
        v->pressed=true; v->dragged=false;
        v->start_x=v->last_x=x; v->start_y=v->last_y=y;
    } else if((code==LV_EVENT_PRESSING || code==LV_EVENT_RELEASED) && v->pressed) {
        if(!v->dragged && abs(x-v->start_x)+abs(y-v->start_y)>10) v->dragged=true;
        int dx=x-v->last_x,dy=y-v->last_y;
        if(v->dragged && (dx || dy)) {
            if(v->cloud.view==1 && !v->pan_mode)
                gcs_cloud_orbit(&v->cloud,(float)dx,(float)dy);
            else {
                v->follow=false;
                gcs_cloud_pan(&v->cloud,(float)dx,(float)dy);
            }
            v->last_x=x;v->last_y=y;
            v->dirty=true;
        }
        if(code==LV_EVENT_RELEASED) {
            if(!v->dragged && !v->pressed_on_loupe && (v->picking || v->cloud.cursor_mode))
                gcs_cloud_pick(&v->cloud,x,y,48);
            v->pressed=false; v->dirty=true;
        }
    } else if(code==LV_EVENT_PRESS_LOST) {
        v->pressed=false; v->dirty=true;
    }
}
static void control(lv_event_t *e)
{
    gcs_cloud_view_t *v=lv_event_get_user_data(e);
    lv_obj_t *o=lv_event_get_target(e);
    int id=0; for(;id<CLOUD_CONTROLS;++id) if(v->buttons[id]==o) break;
    switch(id) {
    case CLOUD_SOURCE:
        v->follow=false;
        v->aircraft_valid=false;
        if (v->live) {
            gcs_cloud_release(&v->cloud);
            v->cloud=*v->local_cloud;
            free(v->local_cloud);v->local_cloud=NULL;
        } else {
            v->local_cloud=malloc(sizeof(*v->local_cloud));
            if (!v->local_cloud) return;
            v->local_cloud[0]=v->cloud;
            gcs_cloud_init(&v->cloud);
            v->cloud.cell_pixels=4;
        }
        v->live=!v->live;
        v->live_sequence=0;v->live_frame[0]='\0';v->live_simulated=false;
        v->picking=false;v->cloud.cursor_mode=false;v->show_topology=false;
        break;
    case CLOUD_TOPOLOGY: v->show_topology=!v->show_topology; break;
    case CLOUD_ZOOM_IN: gcs_cloud_zoom(&v->cloud,1.4f); break;
    case CLOUD_ZOOM_OUT: gcs_cloud_zoom(&v->cloud,1/1.4f); break;
    case CLOUD_GROUND: v->ground_faded=!v->ground_faded; break;
    case CLOUD_FOLLOW: v->follow=!v->follow; break;
    case CLOUD_FIT:
        v->follow=false;
        gcs_cloud_fit_view(&v->cloud,CANVAS_WIDTH,CANVAS_HEIGHT,v->show_topology);
        break;
    case CLOUD_VIEW: v->cloud.view=(v->cloud.view+1)%3; v->cloud.selected=-1;v->cloud.candidate_count=0;break;
    case CLOUD_PAN_MODE:
        v->pan_mode=!v->pan_mode;
        if(v->pan_mode) lv_obj_add_state(o,LV_STATE_CHECKED);
        else lv_obj_clear_state(o,LV_STATE_CHECKED);
        break;
    case CLOUD_PICK_MODE: v->picking=!v->picking;v->cloud.cursor_mode=false;break;
    case CLOUD_CURSOR_MODE:
        if (v->model->source==GCS_EXTERNAL || v->live) return;
        if (v->cloud.cursor_mode) v->cloud.cursor_mode=false;
        else {
            if (v->stick.step!=STICK_READY) memset(&v->stick,0,sizeof(v->stick));
            v->cloud.view=1;
            gcs_cloud_camera_t camera=v->cloud.camera;
            if (camera.up.z<0.3f || fabsf(camera.depth.z)<0.34f || fabsf(camera.depth.z)>0.94f)
                gcs_cloud_set_camera(&v->cloud,atan2f(-camera.right.y,camera.right.x),0.523599f);
            gcs_cloud_start_stick(&v->cloud);
        }
        v->stick.sampled=false;
        v->picking=false;
        break;
    case CLOUD_NEXT: gcs_cloud_cycle(&v->cloud); break;
    case CLOUD_CALIBRATE:
        memset(&v->stick,0,sizeof(v->stick));
        v->cloud.stick_centered=false;
        break;
    case CLOUD_ROUTE_UNDO:
        gcs_cloud_undo_route(&v->cloud);
        break;
    case CLOUD_CONFIRM:
        if (!v->live && gcs_cloud_append_route(&v->cloud)) {
            gcs_cloud_point_t p=v->cloud.points[v->cloud.confirmed];char note[160];
            snprintf(note,sizeof(note),"路线第 %u 点 X %.3f Y %.3f Z %.3f；未下发。",
                v->cloud.route_count,(double)p.x,(double)p.y,(double)p.z);
            gcs_model_notice(v->model,note);
        }
        break;
    default:break;
    }
    v->dirty=true;
}
static uint64_t monotonic_us(void)
{
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC,&time);
    return (uint64_t)time.tv_sec*1000000+(unsigned)time.tv_nsec/1000;
}

static const struct {
    unsigned points, limit, spacing;
    float zoom;
} bench_cases[]={
    {8192,6144,4,1}, {8192,6144,4,3.8f},
    {32768,24000,2,1}, {32768,24000,2,3.8f},
    {65536,40000,2,1}, {65536,40000,2,3.8f},
    {120000,40000,2,1}, {120000,40000,2,3.8f},
    {200000,40000,2,1}, {200000,40000,2,3.8f},
    {200000,100000,1,1}, {200000,100000,1,3.8f}
};
enum { BENCH_FRAMES_PER_CASE=48 };

static void run_benchmark_frame(gcs_cloud_view_t *v)
{
    gcs_cloud_t *c=&v->cloud;
    unsigned test_case=v->benchmark_frame/BENCH_FRAMES_PER_CASE;
    unsigned frame=v->benchmark_frame%BENCH_FRAMES_PER_CASE;
    if (frame==0) {
        gcs_cloud_fit(c);
        c->input_limit=bench_cases[test_case].points;
        c->draw_limit=bench_cases[test_case].limit;
        c->cell_pixels=bench_cases[test_case].spacing;
        c->zoom=bench_cases[test_case].zoom;
        v->benchmark_previous=0;
    }
    gcs_cloud_set_camera(c,0.785398f+0.55f*sinf(frame*0.073f),
        0.523599f+0.22f*sinf(frame*0.098f));
    c->pan_x=30*sinf(frame*0.105f);
    c->pan_y=22*sinf(frame*0.123f);
    uint64_t started=monotonic_us();
    gcs_cloud_project(c,CANVAS_WIDTH,CANVAS_HEIGHT,true);
    uint64_t projected=monotonic_us();
    lv_obj_invalidate(v->canvas);
    update_labels(v);
    lv_refr_now(lv_obj_get_disp(v->canvas));
    uint64_t done=monotonic_us();
    fprintf(v->benchmark,"%u,%u,%u,%u,%.1f,%u,%llu,%llu,%llu\n",test_case,frame,
        c->input_limit,c->draw_limit,(double)c->zoom,c->drawn,
        (unsigned long long)(projected-started),(unsigned long long)(done-projected),
        (unsigned long long)(v->benchmark_previous ? done-v->benchmark_previous : 0));
    v->benchmark_previous=done;
    if (++v->benchmark_frame==sizeof(bench_cases)/sizeof(*bench_cases)*BENCH_FRAMES_PER_CASE) {
        fclose(v->benchmark);
        v->benchmark=NULL;
        c->input_limit=0;
        c->draw_limit=GCS_CLOUD_DRAW_MAX;
        c->cell_pixels=GCS_CLOUD_CELL_PIXELS_DEFAULT;
        gcs_cloud_fit(c);
        v->dirty=true;
    } else if (frame%8==0) fflush(v->benchmark);
}

static void tick(lv_timer_t *t)
{
    gcs_cloud_view_t *v=t->user_data;
    if (v->benchmark && v->visible && lv_scr_act()==lv_obj_get_screen(v->canvas)) {
        run_benchmark_frame(v);
        return;
    }
    if(!v->visible || !v->dirty) return;
    gcs_cloud_t *cloud=&v->cloud;
    if (v->follow && v->aircraft_valid) {
        float x,y;
        gcs_cloud_screen_position(cloud,v->aircraft,&x,&y);
        cloud->pan_x+=CANVAS_WIDTH*0.5f-x;
        cloud->pan_y+=CANVAS_HEIGHT*0.5f-y;
    }
    gcs_cloud_project(cloud,CANVAS_WIDTH,CANVAS_HEIGHT,v->pressed && v->dragged);
    lv_obj_invalidate(v->canvas); update_labels(v);
    v->dirty=false;
}
gcs_cloud_view_t *gcs_cloud_view_create(lv_obj_t *parent,gcs_model_t *model)
{
    gcs_cloud_view_t *v=calloc(1,sizeof(*v)); if(!v) return NULL;
    v->parent=parent;v->model=model;v->dirty=true;
    gcs_cloud_init(&v->cloud);
    load_stick_map(&v->stick);
    const char *path=getenv("GCS_CLOUD_PATH");
    if(path && *path) {
        if (gcs_cloud_load(&v->cloud,path)) {
            char topology[1024];
            int length=snprintf(topology,sizeof(topology),"%s.topo",path);
            if (length>0 && (size_t)length<sizeof(topology)) gcs_cloud_load_topology(&v->cloud,topology);
            if (v->cloud.count>8192) v->cloud.zoom=2.4f;
        }
    } else snprintf(v->cloud.error,sizeof(v->cloud.error),"未配置本地点云");
    v->status=text(parent,"本地点云",16,18,CANVAS_WIDTH);
    lv_label_set_long_mode(v->status,LV_LABEL_LONG_DOT);
    lv_obj_t *heading=text(parent,"点云工具",TOOL_X,20,TOOL_WIDTH);
    lv_obj_set_style_text_color(heading,lv_color_hex(GCS_COLOR_ACCENT),0);
    lv_obj_t *divider=lv_obj_create(parent);
    lv_obj_remove_style_all(divider);
    lv_obj_clear_flag(divider,LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(divider,1418,16);
    lv_obj_set_size(divider,1,712);
    lv_obj_set_style_bg_color(divider,lv_color_hex(GCS_COLOR_BORDER),0);
    lv_obj_set_style_bg_opa(divider,LV_OPA_COVER,0);
    v->canvas=lv_obj_create(parent);
    lv_obj_remove_style_all(v->canvas);
    lv_obj_set_pos(v->canvas,16,70);
    lv_obj_set_size(v->canvas,CANVAS_WIDTH,CANVAS_HEIGHT);
    lv_obj_set_style_bg_color(v->canvas,lv_color_hex(GCS_COLOR_BACKGROUND),0);
    lv_obj_set_style_bg_opa(v->canvas,LV_OPA_COVER,0);
    lv_obj_clear_flag(v->canvas,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(v->canvas,LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_add_event_cb(v->canvas,canvas_event,LV_EVENT_ALL,v);
    const char *names[]={LV_SYMBOL_PLUS,LV_SYMBOL_MINUS,"适应全图","切换视角","触屏选点","摇杆选点",
        "切换候选","加入路线","拖动平移","拓扑参考","实时点云","重校摇杆","撤销上一点",
        "跟随飞机","地面淡化"};
    for(int i=0;i<CLOUD_CONTROLS;++i) {
        lv_obj_t *b=lv_btn_create(parent);v->buttons[i]=b;
        lv_obj_remove_style_all(b);
        lv_obj_set_pos(b,TOOL_X+(i%2)*216,78+(i/2)*91);
        lv_obj_set_size(b,208,80);
        if(i==CLOUD_PAN_MODE) {
            lv_obj_set_pos(b,TOOL_X+216,8);
            lv_obj_set_height(b,62);
        }
        if (i==CLOUD_FOLLOW || i==CLOUD_GROUND) {
            lv_obj_set_pos(b,i==CLOUD_FOLLOW ? 620 : 802,640);
            lv_obj_set_size(b,174,62);
        }
        if(i==CLOUD_TOPOLOGY) {
            lv_obj_set_pos(b,1200,640);
            lv_obj_set_height(b,62);
        }
        if(i==CLOUD_SOURCE) {
            lv_obj_set_pos(b,984,640);
            lv_obj_set_height(b,62);
        }
        if(i==CLOUD_ROUTE_UNDO) {
            lv_obj_set_pos(b,TOOL_X+216,439);
            lv_obj_set_height(b,60);
        }
        if(i==CLOUD_CALIBRATE) {
            lv_obj_set_pos(b,TOOL_X+280,620);
            lv_obj_set_size(b,144,60);
        }
        lv_obj_set_style_radius(b,7,0);
        lv_obj_set_style_bg_opa(b,LV_OPA_COVER,0);
        lv_obj_set_style_bg_color(b,lv_color_hex(i==CLOUD_CONFIRM ? GCS_COLOR_ACTIVE : GCS_COLOR_CONTROL),0);
        lv_obj_set_style_bg_color(b,lv_color_hex(GCS_COLOR_ACTIVE),LV_STATE_CHECKED);
        lv_obj_set_style_bg_color(b,lv_color_hex(GCS_COLOR_PRESSED),LV_STATE_PRESSED);
        lv_obj_set_style_bg_color(b,lv_color_hex(GCS_COLOR_DISABLED),LV_STATE_DISABLED);
        lv_obj_set_style_border_width(b,1,0);
        lv_obj_set_style_border_color(b,lv_color_hex(GCS_COLOR_BORDER),0);
        lv_obj_set_style_border_color(b,lv_color_hex(GCS_COLOR_ACCENT),LV_STATE_CHECKED);
        lv_obj_set_style_text_color(b,lv_color_hex(GCS_COLOR_TEXT),0);
        lv_obj_set_style_text_color(b,lv_color_hex(GCS_COLOR_INACTIVE),LV_STATE_DISABLED);
        int label_width=184;
        if (i==CLOUD_CALIBRATE) label_width=136;
        if (i==CLOUD_FOLLOW || i==CLOUD_GROUND) label_width=166;
        lv_obj_t *l=text(b,names[i],0,0,label_width);
        if (i==CLOUD_ZOOM_IN || i==CLOUD_ZOOM_OUT) lv_obj_set_style_text_font(l,&lv_font_montserrat_32,0);
        lv_obj_remove_local_style_prop(l,LV_STYLE_TEXT_COLOR,0);
        lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);
        lv_obj_center(l);
        lv_obj_add_event_cb(b,control,LV_EVENT_CLICKED,v);
    }
    v->route_status=text(parent,"路线 0/64",TOOL_X,454,208);
    heading=text(parent,"采样点坐标",TOOL_X,511,208);
    lv_obj_set_style_text_color(heading,lv_color_hex(GCS_COLOR_ACCENT),0);
    v->coords=text(parent,"X --    Y --    Z --",TOOL_X,571,TOOL_WIDTH);
    v->hint=text(parent,"",16,644,600);
    const char *benchmark=getenv("GCS_CLOUD_BENCHMARK");
    if (benchmark && v->cloud.count==GCS_CLOUD_MAX) {
        v->benchmark=fopen(benchmark,"w");
        if (v->benchmark) fputs("case,frame,input_points,draw_budget,zoom,drawn,project_us,render_us,interval_us\n",v->benchmark);
    }
    v->timer=lv_timer_create(tick,50,v);
    update_labels(v);
    return v;
}
void gcs_cloud_view_destroy(gcs_cloud_view_t *v)
{
    if (!v) return;
    lv_timer_del(v->timer);
    if (v->benchmark) fclose(v->benchmark);
    gcs_cloud_release(&v->cloud);
    if (v->local_cloud) {
        gcs_cloud_release(v->local_cloud);
        free(v->local_cloud);
    }
    free(v);
}
void gcs_cloud_view_set_now(gcs_cloud_view_t *v, uint64_t now)
{
    const gcs_cloud_t *c=&v->cloud;
    const gcs_sample_t *sample=&v->model->sample;
    bool demo=!v->live && gcs_model_can_rehearse(v->model,now);
    const char *frame=v->live ? v->live_frame : c->frame;
    bool real=v->model->source==GCS_EXTERNAL && !sample->test_source &&
        gcs_model_field_valid(v->model,GCS_POSITION,now) && *frame &&
        strcmp(frame,"unverified_local")!=0 && strcmp(frame,sample->position_frame)==0;
    bool valid=false;
    gcs_cloud_point_t point={0};
    if (c->count && demo) {
        float phase=v->model->sequence%360*0.12f;
        point=(gcs_cloud_point_t){c->center[0]+0.12f*(c->upper[0]-c->lower[0])*cosf(phase),
            c->center[1]+0.12f*(c->upper[1]-c->lower[1])*sinf(phase),c->upper[2]};
        valid=true;
    } else if (c->count && real && (!v->live || (v->live_fresh && !v->live_simulated))) {
        point=(gcs_cloud_point_t){sample->position_m[0],sample->position_m[1],sample->position_m[2]};
        valid=fabsf(point.x)<=1000000 && fabsf(point.y)<=1000000 && fabsf(point.z)<=1000000;
    }
    if (valid!=v->aircraft_valid || demo!=v->aircraft_demo ||
        (valid && (point.x!=v->aircraft.x || point.y!=v->aircraft.y || point.z!=v->aircraft.z)))
        v->dirty=true;
    v->aircraft=point;
    v->aircraft_valid=valid;
    v->aircraft_demo=demo;
}

void gcs_cloud_view_visible(gcs_cloud_view_t *v,bool visible)
{
    if(!v) return;
    v->visible=visible;v->pressed=false;v->cloud.stick_centered=false;
    if(!visible) v->cloud.cursor_mode=false;
    v->dirty=visible;
}

static void calibrate_stick(stick_map_t *map,const uint16_t *channels)
{
    if (map->step==STICK_NEUTRAL) {
        bool steady=map->steady!=0;
        for (unsigned i=0;i<GCS_STICK_CHANNELS;i++) {
            if (abs((int)channels[i]-map->neutral[i])>24) steady=false;
        }
        memcpy(map->neutral,channels,sizeof(map->neutral));
        map->steady=steady ? map->steady+1 : 1;
        if (map->steady>=5) { map->step=STICK_LEFT_X; map->steady=0; }
        return;
    }

    unsigned axis=map->step-STICK_LEFT_X;
    if (map->returning) {
        unsigned channel=map->axes[axis].channel;
        int delta=((int)channels[channel]-map->neutral[channel])*map->axes[axis].direction;
        if (delta>map->axes[axis].extent) map->axes[axis].extent=delta;
        if (abs(delta)>map->axes[axis].extent/7) map->steady=0;
        else if (++map->steady>=3) {
            map->returning=false;
            map->steady=0;
            map->step++;
        }
        return;
    }
    unsigned channel=0;
    int strongest=0, second=0;
    for (unsigned i=0;i<GCS_STICK_CHANNELS;i++) {
        int delta=abs((int)channels[i]-map->neutral[i]);
        if (delta>strongest) { second=strongest; strongest=delta; channel=i; }
        else if (delta>second) second=delta;
    }
    bool eligible=strongest>=80 && strongest>=2*second;
    for (unsigned i=0;i<axis;i++) if (map->axes[i].channel==channel) eligible=false;
    int delta=(int)channels[channel]-map->neutral[channel];
    bool stable=map->steady && map->pending_channel==channel &&
        abs(delta-map->pending_delta)<=strongest/8;
    map->steady=eligible ? (stable ? map->steady+1 : 1) : 0;
    map->pending_channel=channel;
    map->pending_delta=delta;
    if (map->steady<3) return;
    map->axes[axis].channel=channel;
    map->axes[axis].direction=channels[channel]>map->neutral[channel] ? 1 : -1;
    map->axes[axis].extent=strongest;
    map->steady=0;
    map->returning=true;
}

void gcs_cloud_view_input(gcs_cloud_view_t *v,const uint16_t *channels,uint64_t sample)
{
    if (!v || !v->visible) return;
    gcs_cloud_t *cloud=&v->cloud;
    if (!cloud->cursor_mode) return;
    if (!channels) {
        cloud->stick_centered=false;
        if (v->stick.sampled) {
            v->stick.sampled=false;
            v->stick.steady=0;
            update_labels(v);
        }
        return;
    }
    if (v->stick.sampled && v->stick.last_sample==sample) return;
    v->stick.sampled=true;
    v->stick.last_sample=sample;
    if (v->stick.step!=STICK_READY) {
        calibrate_stick(&v->stick,channels);
        update_labels(v);
        return;
    }
    int *position=v->stick.position;
    for (unsigned axis=0;axis<3;axis++) {
        unsigned channel=v->stick.axes[axis].channel;
        int delta=(int)channels[channel]-v->stick.neutral[channel];
        int value=delta*v->stick.axes[axis].direction*1000/v->stick.axes[axis].extent;
        position[axis]=value<-1000 ? -1000 : value>1000 ? 1000 : value;
    }
    if (gcs_cloud_stick(cloud,position[0],position[1],position[2],true)) lv_obj_invalidate(v->canvas);
    update_labels(v);
}
gcs_cloud_t *gcs_cloud_view_data(gcs_cloud_view_t *v) { return &v->cloud; }
void gcs_cloud_view_set_live(gcs_cloud_view_t *v, bool available, bool fresh,
                            const gcs_live_cloud_frame_t *update, uint64_t sequence)
{
    if (!v) return;
    if (v->live_available!=available || v->live_fresh!=fresh) v->dirty=true;
    v->live_available=available;v->live_fresh=fresh;
    if (!v->live) return;
    gcs_cloud_t *cloud=&v->cloud;
    if (!fresh) {
        if (cloud->count) {cloud->count=0;v->dirty=true;}
        v->live_sequence=0;
        return;
    }
    if (!v->visible || !update || !sequence || sequence==v->live_sequence ||
        update->count>GCS_LIVE_MAX_POINTS) return;
    if (!gcs_cloud_reserve_points(cloud,update->count)) return;
    const bool first=strcmp(v->live_frame,update->frame)!=0;
    float lo[3]={0},hi[3]={0};
    cloud->count=0;
    for (unsigned i=0;i<update->count;++i) {
        const float *p=update->xyz[i];
        if (!(fabsf(p[0])<=1000000 && fabsf(p[1])<=1000000 && fabsf(p[2])<=1000000)) continue;
        cloud->points[cloud->count]=(gcs_cloud_point_t){p[0],p[1],p[2]};
        for (unsigned j=0;j<3 && first;++j) {
            if (!cloud->count || p[j]<lo[j]) lo[j]=p[j];
            if (!cloud->count || p[j]>hi[j]) hi[j]=p[j];
        }
        cloud->count++;
    }
    if (first && cloud->count) {
        cloud->span=.01f;
        for (unsigned j=0;j<3;++j) {
            cloud->center[j]=(lo[j]+hi[j])*.5f;
            cloud->lower[j]=lo[j];
            cloud->upper[j]=hi[j];
            cloud->span=fmaxf(cloud->span,hi[j]-lo[j]);
        }
        snprintf(v->live_frame,sizeof(v->live_frame),"%s",update->frame);
        gcs_cloud_fit(cloud);
    }
    v->live_sequence=sequence;
    v->live_source_points=update->source_points;
    v->live_simulated=update->simulated;
    v->dirty=true;
}
lv_obj_t *gcs_cloud_view_control(gcs_cloud_view_t *v,gcs_cloud_control_t id) { return v->buttons[id]; }
lv_obj_t *gcs_cloud_view_canvas(gcs_cloud_view_t *v) { return v->canvas; }
