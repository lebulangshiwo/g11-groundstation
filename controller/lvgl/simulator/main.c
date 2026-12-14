#include "gcs_ui.h"
#include "gcs_palette.h"
#include <SDL.h>
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/resource.h>

#define WIDTH 1920
#define HEIGHT 1080
static lv_color_t pixels[WIDTH * HEIGHT], draw_buffer[WIDTH * 64];
static uint64_t simulated_clock;
static bool self_test, dirty;
static unsigned flush_calls;
static unsigned screenshot_count;
static int pointer_x, pointer_y;
static bool pointer_down;
static int stick_x, stick_y, stick_z, right_horizontal;
static gcs_ui_t *ui;
static gcs_model_t model;
static double cloud_frame_ms[60];
static uint64_t now_ms(void) { return self_test ? simulated_clock : SDL_GetTicks64(); }
static void local_input(gcs_model_t *m, gcs_local_status_t *local)
{
    (void)m;
    local->joystick_valid=true;
    local->joystick_sample=now_ms()/100;
    for (unsigned i=0;i<GCS_STICK_CHANNELS;i++) local->joystick[i]=1500;
    local->joystick[0]=(uint16_t)(1500+right_horizontal);
    local->joystick[1]=(uint16_t)(1500-stick_z);
    local->joystick[2]=(uint16_t)(1500+stick_y);
    local->joystick[3]=(uint16_t)(1500+stick_x);
}

static void flush(lv_disp_drv_t *driver, const lv_area_t *area, lv_color_t *colors)
{
    for (int y=area->y1; y<=area->y2; y++) {
        memcpy(&pixels[y * WIDTH + area->x1], colors, (size_t)(area->x2-area->x1+1) * sizeof(*colors));
        colors += area->x2-area->x1+1;
    }
    dirty = true;
    ++flush_calls;
    lv_disp_flush_ready(driver);
}

static void read_pointer(lv_indev_drv_t *driver, lv_indev_data_t *data)
{
    (void)driver;
    data->point.x = (lv_coord_t)pointer_x; data->point.y = (lv_coord_t)pointer_y;
    data->state = pointer_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void pump(unsigned elapsed)
{
    for (unsigned i=0; i<elapsed; i+=10) {
        if (self_test) simulated_clock += 10;
        lv_tick_inc(10);
        lv_timer_handler();
    }
}

static void click(gcs_control_t control)
{
    lv_obj_t *obj = gcs_ui_control(ui, control);
    assert(obj && !lv_obj_has_state(obj, LV_STATE_DISABLED));
    lv_obj_update_layout(gcs_ui_screen(ui));
    lv_area_t area; lv_obj_get_coords(obj, &area);
    pointer_x = (area.x1+area.x2)/2; pointer_y = (area.y1+area.y2)/2;
    pointer_down = true; pump(90);
    pointer_down = false; pump(90);
}
static void cloud_click(gcs_cloud_control_t id)
{
    lv_obj_t *o=gcs_cloud_view_control(gcs_ui_cloud(ui),id);
    assert(o && !lv_obj_has_state(o,LV_STATE_DISABLED));
    lv_obj_update_layout(gcs_ui_screen(ui));
    lv_area_t a;lv_obj_get_coords(o,&a);
    pointer_x=(a.x1+a.x2)/2;pointer_y=(a.y1+a.y2)/2;
    pointer_down=true;pump(90);pointer_down=false;pump(150);
}

static lv_area_t press_slider(void)
{
    lv_obj_t *slider = gcs_ui_control(ui, GCS_CONFIRM_SLIDER);
    assert(slider);
    lv_obj_update_layout(gcs_ui_screen(ui));
    lv_area_t area; lv_obj_get_coords(slider, &area);
    pointer_x = area.x1+34; pointer_y = (area.y1+area.y2)/2;
    pointer_down = true; pump(90);
    return area;
}

static void swipe_to_end(void)
{
    unsigned actions=model.simulated_actions;
    lv_area_t area=press_slider();
    pointer_x=area.x2-53;
    pointer_y=area.y2+22;
    pump(70);
    assert(gcs_ui_control(ui,GCS_CONFIRM_SLIDER) && model.pending!=GCS_ACTION_NONE);
    assert(model.simulated_actions==actions);
    assert((lv_color_to32(pixels[(area.y1+20)*WIDTH+area.x2-12]) & 0xffffff)==GCS_COLOR_ACCENT);
}

static void capture_frame(const char *directory, const char *name)
{
    char path[2048]; snprintf(path, sizeof(path), "%s/%s.bmp", directory, name);
    SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormatFrom(pixels, WIDTH, HEIGHT, 32, WIDTH*4, SDL_PIXELFORMAT_ARGB8888);
    assert(surface && SDL_SaveBMP(surface, path) == 0);
    SDL_FreeSurface(surface);
}

static void screenshot(const char *directory, const char *name)
{
    pump(120);
    capture_frame(directory,name);
    ++screenshot_count;
}

static void acceptance(const char *output)
{
    pump(180);
    assert((lv_color_to32(pixels[0]) & 0xffffff)==GCS_COLOR_BAR);
    assert((lv_color_to32(pixels[168*WIDTH]) & 0xffffff)==GCS_COLOR_BACKGROUND);
    assert((lv_color_to32(pixels[935*WIDTH+1919]) & 0xffffff)==GCS_COLOR_BACKGROUND);
    assert(lv_obj_has_state(gcs_ui_control(ui, GCS_BTN_TAKEOFF), LV_STATE_DISABLED));
    lv_obj_t *takeoff_label=lv_obj_get_child(gcs_ui_control(ui,GCS_BTN_TAKEOFF),0);
    assert((lv_color_to32(lv_obj_get_style_text_color(takeoff_label,0)) & 0xffffff)==GCS_COLOR_INACTIVE);
    screenshot(output, "01-offline");
    click(GCS_BTN_DEMO); click(GCS_BTN_START);
    assert(model.source == GCS_SIMULATION && gcs_model_fresh(&model, now_ms()));
    assert((lv_color_to32(lv_obj_get_style_text_color(takeoff_label,0)) & 0xffffff)==GCS_COLOR_TEXT);
    screenshot(output, "02-simulation");
    click(GCS_BTN_TAKEOFF);
    assert(model.pending == GCS_TAKEOFF);
    screenshot(output, "03-confirmation");
    lv_area_t half_slide=press_slider();
    pointer_x=(half_slide.x1+half_slide.x2)/2;
    pump(90);
    pointer_down=false; pump(90);
    assert(model.simulated_actions == 0 && model.pending == GCS_TAKEOFF);
    lv_area_t slider_area;
    lv_obj_get_coords(gcs_ui_control(ui,GCS_CONFIRM_SLIDER),&slider_area);
    pointer_x=slider_area.x2-24;pointer_y=slider_area.y1+50;
    pointer_down=true;pump(90);pointer_down=false;pump(90);
    assert(model.simulated_actions == 0 && model.pending == GCS_TAKEOFF);
    swipe_to_end();
    capture_frame(output,"12-confirmation-at-end");
    pointer_down=false; pump(220);
    assert(model.simulated_actions == 1 && model.pending == GCS_ACTION_NONE);
    click(GCS_BTN_INSPECT);
    lv_obj_update_layout(gcs_ui_screen(ui));
    lv_area_t cancel_area;
    lv_obj_get_coords(gcs_ui_control(ui,GCS_BTN_CANCEL),&cancel_area);
    pointer_x=cancel_area.x1-8;pointer_y=cancel_area.y2+8;
    pointer_down=true;pump(60);
    pointer_x-=30;pointer_y+=30;
    pointer_down=false;pump(60);
    assert(model.pending == GCS_ACTION_NONE && model.simulated_actions == 1);
    click(GCS_BTN_INSPECT);
    swipe_to_end();
    gcs_model_sim_connection(&model, false, now_ms());
    pointer_down=false; pump(220);
    assert(model.simulated_actions == 1);
    assert(!gcs_ui_control(ui, GCS_CONFIRM_SLIDER));
    assert(lv_obj_has_state(gcs_ui_control(ui, GCS_BTN_TAKEOFF), LV_STATE_DISABLED));
    click(GCS_BTN_DEMO); click(GCS_BTN_CONNECTION); click(GCS_BTN_PAUSE); click(GCS_BTN_CLOSE);
    pump(1600);
    assert(!gcs_model_fresh(&model, now_ms()));
    screenshot(output, "04-stale");
    click(GCS_BTN_DEMO); click(GCS_BTN_PAUSE); click(GCS_BTN_CLOSE);
    pump(600); assert(gcs_model_fresh(&model, now_ms()));
    click(GCS_BTN_MAP); screenshot(output, "05-map");
    assert((lv_color_to32(pixels[168*WIDTH]) & 0xffffff)==GCS_COLOR_PANEL);
    assert((lv_color_to32(pixels[935*WIDTH+1919]) & 0xffffff)==GCS_COLOR_PANEL);
    click(GCS_BTN_VIDEO);
    click(GCS_BTN_MESSAGES); screenshot(output, "06-messages"); click(GCS_BTN_CLOSE);
    click(GCS_BTN_DEMO); click(GCS_BTN_EXIT);
    assert(!model.has_sample && model.source == GCS_OFFLINE);
    gcs_model_external_connection(&model, 9, true);
    gcs_sample_t sample = {.sequence=1, .valid=GCS_ALTITUDE | GCS_BATTERY, .altitude_m=27.5f, .battery_pct=76};
    assert(gcs_model_receive(&model, 9, &sample, now_ms()));
    pump(200);
    assert(lv_obj_has_state(gcs_ui_control(ui, GCS_BTN_TAKEOFF), LV_STATE_DISABLED));
    screenshot(output, "07-external-readonly");
    gcs_model_stop(&model);
    click(GCS_BTN_MAP);pump(200);
    gcs_cloud_view_t *view=gcs_ui_cloud(ui);
    gcs_cloud_t *cloud=gcs_cloud_view_data(view);
    if(getenv("GCS_CLOUD_PATH")) {
        assert(cloud->count>0 && cloud->count<=GCS_CLOUD_MAX && cloud->drawn>0);
        unsigned rendered=cloud->drawn;
        lv_obj_t *ground=gcs_cloud_view_control(view,CLOUD_GROUND);
        assert(!lv_obj_has_state(ground,LV_STATE_CHECKED));
        assert(lv_obj_has_state(ground,LV_STATE_DISABLED)==(cloud->color_indices==NULL));
        screenshot(output,"14-cloud-original");
        if (cloud->color_indices) {
            cloud_click(CLOUD_GROUND);
            assert(rendered==cloud->drawn && lv_obj_has_state(ground,LV_STATE_CHECKED));
            screenshot(output,"15-cloud-ground");
            cloud_click(CLOUD_GROUND);
            assert(rendered==cloud->drawn && !lv_obj_has_state(ground,LV_STATE_CHECKED));
        }
        cloud_click(CLOUD_ZOOM_IN);assert(cloud->zoom>1);
        cloud_click(CLOUD_ZOOM_OUT);assert(cloud->view==1);
        const float map_zoom=cloud->zoom;
        click(GCS_BTN_INSTRUMENTS);
        assert(lv_obj_has_state(gcs_ui_control(ui, GCS_BTN_INSTRUMENTS), LV_STATE_CHECKED));
        assert(lv_obj_has_state(gcs_ui_control(ui, GCS_BTN_MAP), LV_STATE_CHECKED));
        screenshot(output, "11-cloud-instruments");
        click(GCS_BTN_MESSAGES);
        assert(!lv_obj_has_state(gcs_ui_control(ui, GCS_BTN_INSTRUMENTS), LV_STATE_CHECKED));
        assert(lv_obj_has_state(gcs_ui_control(ui, GCS_BTN_MESSAGES), LV_STATE_CHECKED));
        click(GCS_BTN_SETTINGS);
        assert(lv_obj_has_state(gcs_ui_control(ui, GCS_BTN_SETTINGS), LV_STATE_CHECKED));
        click(GCS_BTN_CLOSE);
        assert(cloud->view==1 && cloud->zoom==map_zoom);
        lv_area_t orbit_area;
        lv_obj_get_coords(gcs_cloud_view_canvas(view), &orbit_area);
        gcs_cloud_camera_t camera=cloud->camera;
        pointer_x=orbit_area.x1+320;pointer_y=orbit_area.y1+220;
        pointer_down=true;pump(90);
        pointer_x+=120;pointer_y+=75;pump(150);
        assert(memcmp(&cloud->camera,&camera,sizeof(camera))!=0 && cloud->moving && cloud->drawn<=GCS_CLOUD_DRAW_MAX);
        assert(cloud->pan_x==0 && cloud->pan_y==0);
        pointer_down=false;pump(160);
        assert(!cloud->moving && cloud->selected==-1);
        screenshot(output,"08-cloud-oblique");
        camera=cloud->camera;
        cloud_click(CLOUD_ZOOM_IN);
        cloud_click(CLOUD_FIT);cloud_click(CLOUD_PICK_MODE);
        assert(cloud->view==1 && memcmp(&cloud->camera,&camera,sizeof(camera))==0);
        const float fit_zoom=cloud->zoom, fit_x=cloud->pan_x, fit_y=cloud->pan_y;
        screenshot(output,"13-fit-current-view");
        cloud_click(CLOUD_PAN_MODE);
        pointer_x=orbit_area.x1+320;pointer_y=orbit_area.y1+220;
        pointer_down=true;pump(90);
        pointer_x+=60;pointer_y+=35;pump(150);
        pointer_down=false;pump(160);
        assert(cloud->pan_x==fit_x+60 && cloud->pan_y==fit_y+35 && memcmp(&cloud->camera,&camera,sizeof(camera))==0);
        cloud_click(CLOUD_PAN_MODE);cloud_click(CLOUD_FIT);
        lv_point_t touches[]={{orbit_area.x1+160,orbit_area.y1+120},
                             {orbit_area.x1+360,orbit_area.y1+120}};
        assert(gcs_ui_pinch(ui,touches,true));
        touches[0].x+=62;touches[1].x+=78;touches[0].y+=40;touches[1].y+=40;
        assert(gcs_ui_pinch(ui,touches,false));
        assert(cloud->pan_x==fit_x+70 && cloud->pan_y==fit_y+40 && cloud->zoom==fit_zoom);
        touches[0].x-=62;touches[1].x-=78;touches[0].y-=40;touches[1].y-=40;
        assert(gcs_ui_pinch(ui,touches,false));
        assert(fabsf(cloud->pan_x-fit_x)<0.001f && fabsf(cloud->pan_y-fit_y)<0.001f && cloud->zoom==fit_zoom);
        touches[0].x-=40;touches[1].x+=40;
        assert(gcs_ui_pinch(ui,touches,false));
        assert(cloud->zoom>fit_zoom && memcmp(&cloud->camera,&camera,sizeof(camera))==0);
        cloud_click(CLOUD_FIT);
        bool topology_loaded=cloud->topo_node_count>0;
        if (topology_loaded) {
            assert(cloud->topo_edge_count>0);
            cloud_click(CLOUD_TOPOLOGY);
            assert(lv_obj_has_state(gcs_cloud_view_control(view,CLOUD_TOPOLOGY),LV_STATE_CHECKED));
        }
        lv_area_t a;lv_obj_get_coords(gcs_cloud_view_canvas(view),&a);
        gcs_cloud_pixel_t p=cloud->pixels[cloud->drawn/2];
        pointer_x=a.x1+p.x;pointer_y=a.y1+p.y;
        pointer_down=true;pump(90);pointer_down=false;pump(160);
        assert(cloud->selected==p.index);
        if(cloud->candidate_count>1) {
            unsigned candidate=cloud->candidate_cursor;
            cloud_click(CLOUD_NEXT);assert(cloud->candidate_cursor!=candidate);
        }
        lv_obj_t *add_point=gcs_cloud_view_control(view,CLOUD_CONFIRM);
        lv_obj_t *cloud_canvas=gcs_cloud_view_canvas(view);
        assert(!lv_obj_has_state(add_point,LV_STATE_DISABLED));
        lv_event_send(add_point,LV_EVENT_CLICKED,NULL);
        assert(cloud->confirmed==cloud->selected && cloud->route_count==1);
        /* A canvas refresh can precede the next point-cloud projection tick. */
        lv_obj_invalidate(cloud_canvas);
        lv_refr_now(lv_obj_get_disp(cloud_canvas));
        for (int y=a.y1;y<a.y1+32;++y)
            for (int x=a.x1;x<a.x1+32;++x)
                assert((lv_color_to32(pixels[y*WIDTH+x])&0xffffff)!=0xffc65e);
        pump(150);
        assert(lv_obj_has_state(add_point,LV_STATE_DISABLED));
        screenshot(output,"09-cloud-touch-pick");
        if (topology_loaded) {
            cloud_click(CLOUD_TOPOLOGY);
            assert(!lv_obj_has_state(gcs_cloud_view_control(view,CLOUD_TOPOLOGY),LV_STATE_CHECKED));
        }
        unsigned selected=(unsigned)cloud->selected;
        pointer_x=a.x1+320;pointer_y=a.y1+220;
        pointer_down=true;pump(90);
        pointer_x+=80;pump(180);
        assert(memcmp(&cloud->camera.right,&camera.right,sizeof(camera.right))!=0 && memcmp(&cloud->camera.up,&camera.up,sizeof(camera.up))==0 && cloud->drawn<=GCS_CLOUD_DRAW_MAX);
        camera=cloud->camera;
        pointer_y-=45;pump(110);
        assert(memcmp(&cloud->camera.right,&camera.right,sizeof(camera.right))==0 && memcmp(&cloud->camera.up,&camera.up,sizeof(camera.up))!=0);
        camera=cloud->camera;
        pointer_x=a.x2+25;pump(110);
        assert(memcmp(&cloud->camera.right,&camera.right,sizeof(camera.right))!=0 && cloud->pan_x==fit_x && cloud->pan_y==fit_y);
        pointer_down=false;pump(160);assert(cloud->selected==-1);
        assert(cloud->confirmed==(int)selected && cloud->route_count==1);
        cloud_click(CLOUD_ROUTE_UNDO);
        assert(cloud->route_count==0 && cloud->confirmed==-1);
        cloud_click(CLOUD_VIEW);assert(cloud->view==2);
        cloud_click(CLOUD_ZOOM_IN);cloud_click(CLOUD_FIT);
        assert(cloud->view==2 && cloud->drawn>0);
        cloud_click(CLOUD_VIEW);assert(cloud->view==0);
        cloud_click(CLOUD_ZOOM_IN);cloud_click(CLOUD_FIT);
        assert(cloud->view==0 && cloud->drawn>0);
        cloud_click(CLOUD_FIT);cloud_click(CLOUD_CURSOR_MODE);pump(650);
        assert(cloud->view==1);
        if (!getenv("GCS_STICK_LAYOUT")) {
            stick_x=800;pump(400);stick_x=0;pump(400);
            stick_y=800;pump(400);stick_y=0;pump(400);
            stick_z=800;pump(400);stick_z=0;pump(400);
        }
        int old_x=cloud->cursor_x;stick_x=800;pump(300);stick_x=0;pump(200);
        assert(cloud->cursor_x>old_x);
        old_x=cloud->cursor_x;
        right_horizontal=450;pump(300);right_horizontal=0;pump(200);
        assert(cloud->cursor_x==old_x);
        float old_target_z=cloud->stick_target[2];
        float old_target_x=cloud->stick_target[0];
        float old_target_y=cloud->stick_target[1];
        stick_y=800;pump(300);stick_y=0;pump(200);
        float forward=-(cloud->stick_target[0]-old_target_x)*cloud->camera.right.y+
            (cloud->stick_target[1]-old_target_y)*cloud->camera.right.x;
        assert(forward>0 && cloud->stick_target[2]==old_target_z);
        stick_z=800;pump(300);stick_z=0;pump(200);
        assert(cloud->stick_target[2]>old_target_z);
        screenshot(output,"10-cloud-cursor");
        click(GCS_BTN_VIDEO);int closed_x=cloud->cursor_x;
        stick_x=900;pump(300);stick_x=0;pump(100);assert(cloud->cursor_x==closed_x);
        click(GCS_BTN_MAP);assert(!cloud->cursor_mode);click(GCS_BTN_VIDEO);
        printf("PASS cloud UI touch/XYZ/confirm/drag/LOD/views/cursor/hidden stop; state_bytes=%zu\n",sizeof(*cloud));
        click(GCS_BTN_MAP);cloud_click(CLOUD_FIT);
        lv_obj_get_coords(gcs_cloud_view_canvas(view),&a);
        pointer_x=a.x1+300;pointer_y=a.y1+250;pointer_down=true;pump(100);
        for(int i=0;i<60;++i) {
            pointer_x+=i%2 ? -32 : 32;
            unsigned before=flush_calls;
            clock_t start=clock();pump(140);
            cloud_frame_ms[i]=(double)(clock()-start)*1000/CLOCKS_PER_SEC;
            assert(cloud->moving && cloud->drawn<=GCS_CLOUD_DRAW_MAX && flush_calls>before);
        }
        pointer_down=false;pump(200);
        double sum=0,max=0;
        for(int i=0;i<60;++i) {sum+=cloud_frame_ms[i];if(cloud_frame_ms[i]>max)max=cloud_frame_ms[i];}
        struct rusage usage;getrusage(RUSAGE_SELF,&usage);
        char perf_path[2048];snprintf(perf_path,sizeof(perf_path),"%s/cloud-performance.json",output);
        FILE *perf=fopen(perf_path,"w");assert(perf);
        fprintf(perf,"{\"host_only\":true,\"hardware_tested\":false,\"preview_points\":%u,\"cloud_state_bytes\":%zu,\"moving_point_limit\":%u,\"stationary_point_limit\":%u,\"update_limit_hz\":20,\"interaction_batches\":60,\"batch_simulated_ms\":140,\"mean_batch_cpu_ms\":%.3f,\"max_batch_cpu_ms\":%.3f,\"host_process_peak_rss_kib\":%ld,\"includes\":\"LVGL timers, drawing, labels and CPU framebuffer copy; excludes SDL presentation and video\"}\n",cloud->count,sizeof(*cloud),cloud->draw_limit,cloud->draw_limit,sum/60,max,usage.ru_maxrss);
        fclose(perf);click(GCS_BTN_VIDEO);
        click(GCS_BTN_MAP);
        static gcs_live_cloud_frame_t live={
            .count=2,.source_points=2,.frame="slam_map",.simulated=true,.xyz={{1,2,3},{2,3,4}}
        };
        gcs_model_start_simulation(&model,now_ms());
        pump(600);
        cloud_click(CLOUD_FOLLOW);
        assert(lv_obj_has_state(gcs_cloud_view_control(view,CLOUD_FOLLOW),LV_STATE_CHECKED));
        float last_pan=cloud->pan_x;
        pump(600);
        assert(cloud->pan_x!=last_pan);
        screenshot(output,"16-cloud-follow-demo");
        gcs_model_stop(&model);
        pump(250);
        last_pan=cloud->pan_x;
        pump(600);
        assert(cloud->pan_x==last_pan);
        assert(!strcmp(lv_label_get_text(lv_obj_get_child(gcs_cloud_view_control(view,CLOUD_FOLLOW),0)),"等待定位"));
        cloud_click(CLOUD_FIT);
        assert(!lv_obj_has_state(gcs_cloud_view_control(view,CLOUD_FOLLOW),LV_STATE_CHECKED));
        unsigned saved_route=cloud->route_count;
        camera=cloud->camera;
        cloud_click(CLOUD_ZOOM_OUT);
        cloud_click(CLOUD_FIT);
        assert(cloud->route_count==saved_route && memcmp(&cloud->camera,&camera,sizeof(camera))==0);
        screenshot(output,"17-cloud-fit");
        unsigned local_count=cloud->count;
        unsigned topology_count=cloud->topo_node_count;
        const uint8_t *local_colors=cloud->color_indices;
        gcs_cloud_view_set_live(view,true,true,&live,1);pump(160);
        cloud_click(CLOUD_SOURCE);
        gcs_cloud_view_set_live(view,true,true,&live,1);pump(160);
        assert(cloud->count==2 && cloud->points[0].z==3 && cloud->topo_node_count==0);
        assert(lv_obj_has_state(ground,LV_STATE_DISABLED) && !cloud->color_indices);
        assert(lv_obj_has_state(gcs_cloud_view_control(view,CLOUD_PICK_MODE),LV_STATE_DISABLED));
        live.simulated=false;
        gcs_cloud_view_set_live(view,true,true,&live,2);pump(150);
        gcs_model_external_connection(&model,10,true);
        gcs_sample_t local_position={.sequence=1,.valid=GCS_POSITION,.position_frame="other",.position_m={1,2,3}};
        assert(gcs_model_receive(&model,10,&local_position,now_ms()));
        cloud_click(CLOUD_FOLLOW);
        assert(!strcmp(lv_label_get_text(lv_obj_get_child(gcs_cloud_view_control(view,CLOUD_FOLLOW),0)),"等待定位"));
        local_position.sequence++;
        strcpy(local_position.position_frame,"slam_map");
        assert(gcs_model_receive(&model,10,&local_position,now_ms()));
        pump(250);
        float marker_x,marker_y;
        gcs_cloud_screen_position(cloud,(gcs_cloud_point_t){1,2,3},&marker_x,&marker_y);
        assert(fabsf(marker_x-cloud->width*0.5f)<0.01f && fabsf(marker_y-cloud->height*0.5f)<0.01f);
        gcs_model_stop(&model);
        gcs_cloud_view_set_live(view,true,false,NULL,1);pump(160);
        assert(cloud->count==0 && cloud->drawn==0);
        cloud_click(CLOUD_SOURCE);
        assert(cloud->count==local_count && cloud->topo_node_count==topology_count);
        assert(cloud->color_indices==local_colors);
        click(GCS_BTN_VIDEO);
    }
    FILE *file;
    char path[2048]; snprintf(path, sizeof(path), "%s/native-ui-checks.json", output);
    file = fopen(path, "w"); assert(file);
    fprintf(file, "{\"passed\":true,\"renderer\":\"official SDK LVGL\",\"pointer_input\":true,\"resolution\":[1920,1080],\"screenshots\":%u,\"cloud_checked\":%s,\"simulated_actions\":%u,\"checks\":[\"offline lock\",\"explicit simulation\",\"partial slide resets\",\"fast swipe visibly reaches the end before confirming once\",\"cancel\",\"disconnect during slider feedback cancels\",\"reconnect\",\"stale lock\",\"resume\",\"video and cloud tabs\",\"messages\",\"exit\",\"external read-only\",\"context-preserving drawer checks when cloud configured\"],\"G11_hardware_tested\":false}\n", screenshot_count,getenv("GCS_CLOUD_PATH") ? "true" : "false", model.simulated_actions);
    fclose(file);
    puts("PASS: native LVGL pointer-driven acceptance; see native-ui-checks.json");
}

int main(int argc, char **argv)
{
    self_test = argc == 3 && !strcmp(argv[1], "--self-test");
    if (self_test) SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) { fprintf(stderr, "%s\n", SDL_GetError()); return 1; }
    lv_init();
    static lv_disp_draw_buf_t buffer;
    lv_disp_draw_buf_init(&buffer, draw_buffer, NULL, WIDTH*64);
    static lv_disp_drv_t driver;
    lv_disp_drv_init(&driver); driver.hor_res = WIDTH; driver.ver_res = HEIGHT;
    driver.draw_buf = &buffer; driver.flush_cb = flush;
    lv_disp_t *display = lv_disp_drv_register(&driver);
    lv_disp_set_bg_color(display, lv_color_hex(GCS_COLOR_BACKGROUND));
    lv_disp_set_bg_opa(display, LV_OPA_COVER);
    static lv_indev_drv_t input;
    lv_indev_drv_init(&input); input.type = LV_INDEV_TYPE_POINTER; input.read_cb = read_pointer;
    lv_indev_drv_register(&input);
    gcs_model_init(&model);
    gcs_model_notice(&model, "电脑原生 LVGL 预览，未连接遥控器硬件。");
    gcs_ui_hooks_t hooks = {now_ms, local_input, NULL};
    ui = gcs_ui_create(&model, &hooks); assert(ui);
    lv_scr_load(gcs_ui_screen(ui));
    if (self_test) { acceptance(argv[2]); SDL_Quit(); return 0; }
    SDL_Window *window = SDL_CreateWindow("G11 Native LVGL Preview - PC", SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED, 1280, 720, SDL_WINDOW_RESIZABLE);
    if (!window) { fprintf(stderr, "%s\n", SDL_GetError()); return 1; }
    SDL_Renderer *renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    if (!renderer) { fprintf(stderr, "%s\n", SDL_GetError()); return 1; }
    SDL_RenderSetLogicalSize(renderer, WIDTH, HEIGHT);
    SDL_Texture *texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, WIDTH, HEIGHT);
    assert(texture);
    uint64_t last = SDL_GetTicks64();
    bool running = true;
    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT || (event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_ESCAPE)) running = false;
            if (event.type == SDL_MOUSEMOTION || event.type == SDL_MOUSEBUTTONDOWN || event.type == SDL_MOUSEBUTTONUP) {
                int x = event.type == SDL_MOUSEMOTION ? event.motion.x : event.button.x;
                int y = event.type == SDL_MOUSEMOTION ? event.motion.y : event.button.y;
                /* SDL_RenderSetLogicalSize already scales absolute mouse/touch events. */
                pointer_x = x; pointer_y = y;
                if (event.type != SDL_MOUSEMOTION && event.button.button == SDL_BUTTON_LEFT) pointer_down = event.type == SDL_MOUSEBUTTONDOWN;
            }
            if(event.type==SDL_KEYDOWN || event.type==SDL_KEYUP) {
                const Uint8 *keys=SDL_GetKeyboardState(NULL);
                stick_x=(keys[SDL_SCANCODE_RIGHT]-keys[SDL_SCANCODE_LEFT])*700;
                stick_y=(keys[SDL_SCANCODE_UP]-keys[SDL_SCANCODE_DOWN])*700;
                stick_z=(keys[SDL_SCANCODE_PAGEUP]-keys[SDL_SCANCODE_PAGEDOWN])*700;
            }
            if(event.type==SDL_WINDOWEVENT && event.window.event==SDL_WINDOWEVENT_FOCUS_LOST) {
                pointer_down=false;stick_x=stick_y=stick_z=0;
            }
        }
        uint64_t now = SDL_GetTicks64();
        lv_tick_inc((uint32_t)(now-last)); last = now;
        lv_timer_handler();
        if (dirty) {
            SDL_UpdateTexture(texture, NULL, pixels, WIDTH*4);
            SDL_RenderClear(renderer); SDL_RenderCopy(renderer, texture, NULL, NULL); SDL_RenderPresent(renderer);
            dirty = false;
        }
        SDL_Delay(5);
    }
    gcs_ui_destroy(ui);
    SDL_DestroyTexture(texture); SDL_DestroyRenderer(renderer); SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
