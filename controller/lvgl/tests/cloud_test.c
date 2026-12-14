#include "gcs_cloud.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static void check_map_colors(gcs_cloud_t *cloud, const char *path, const float points[12])
{
    char color_path[176];
    snprintf(color_path,sizeof(color_path),"%s.ground",path);
    FILE *file=fopen(color_path,"wb");
    assert(file);
    const uint8_t *bytes=(const uint8_t *)points;
    uint32_t fingerprint=2166136261u;
    for (size_t i=0;i<12*sizeof(*points);++i)
        fingerprint=(fingerprint^bytes[i])*16777619u;
    fprintf(file,"GCSGROUND1 4 %08x\n",fingerprint);
    uint8_t palette[256][3]={{0},{16,32,64}};
    const uint8_t indices[]={0,1,0,1};
    assert(fwrite(palette,3,256,file)==256);
    assert(fwrite(indices,1,4,file)==4);
    assert(fclose(file)==0);
    assert(gcs_cloud_load(cloud,path));
    assert(cloud->color_indices && !memcmp(cloud->color_indices,indices,4));
    assert(cloud->color_palette[1]==0x102040);

    file=fopen(color_path,"r+b");
    assert(file);
    fprintf(file,"GCSGROUND1 4 %08x\n",fingerprint^1u);
    assert(fclose(file)==0);
    assert(gcs_cloud_load(cloud,path));
    assert(!cloud->color_indices && cloud->count==4);
    assert(unlink(color_path)==0);
}

int main(void)
{
    static gcs_cloud_t c;
    gcs_cloud_init(&c);
    assert(sizeof(c)<160*1024);
    assert(!gcs_cloud_confirm(&c));
    char path[160];snprintf(path,sizeof(path),"/tmp/gcs-cloud-test-%ld.gcp",(long)getpid());
    FILE *f=fopen(path,"wb");assert(f);
    fprintf(f,"GCSPOINTS1 4 local_test\n");
    const float points[]={-1,0,2, 1,0,3, 0,1,4, 0,-1,5};
    assert(fwrite(points,sizeof(points),1,f)==1);fclose(f);
    assert(gcs_cloud_load(&c,path));assert(c.count==4);
    assert(!c.color_indices);
    check_map_colors(&c,path,points);
    assert(c.view==1);
    assert(c.draw_limit==100000 && c.cell_pixels==1);
    c.view=0;
    gcs_cloud_project(&c,1080,460,false);assert(c.drawn==4);
    gcs_cloud_pixel_t p=c.pixels[0];
    assert(gcs_cloud_pick(&c,p.x,p.y,48));assert(c.selected==p.index);
    assert(gcs_cloud_confirm(&c));assert(c.confirmed==p.index);
    assert(gcs_cloud_cycle(&c));
    assert(!gcs_cloud_pick(&c,0,0,8));assert(!gcs_cloud_confirm(&c));
    gcs_cloud_start_stick(&c);
    gcs_cloud_project(&c,1080,460,false);
    assert(!gcs_cloud_stick(&c,900,0,0,true));
    assert(!gcs_cloud_stick(&c,0,0,0,true));
    int previous=c.cursor_x;
    assert(gcs_cloud_stick(&c,900,0,0,true));assert(c.cursor_x>previous);
    float z=c.stick_target[2], x=c.stick_target[0], y=c.stick_target[1];
    assert(gcs_cloud_stick(&c,0,0,900,true));
    assert(c.stick_target[2]>z && c.stick_target[0]==x && c.stick_target[1]==y);
    assert(!gcs_cloud_stick(&c,0,0,0,false));assert(!gcs_cloud_stick(&c,900,0,0,true));
    c.cursor_mode=false;
    c.zoom=2.4f;
    for(int i=0;i<8;++i) gcs_cloud_zoom(&c,1.4f);
    assert(c.zoom>35 && c.zoom<GCS_CLOUD_ZOOM_MAX);
    gcs_cloud_zoom(&c,1.4f);
    assert(c.zoom==GCS_CLOUD_ZOOM_MAX);
    gcs_cloud_zoom(&c,NAN);assert(c.zoom==GCS_CLOUD_ZOOM_MAX);
    gcs_cloud_pan(&c,0,c.height*12);
    assert(c.pan_y==c.height*12);
    c.view=1;
    gcs_cloud_orbit(&c,50,-40);
    gcs_cloud_camera_t camera=c.camera;
    gcs_cloud_pan(&c,20,30);
    gcs_cloud_fit(&c);
    assert(c.zoom==1 && c.pan_x==0 && c.pan_y==0 && c.selected==-1);
    assert(c.view==1 && memcmp(&c.camera,&camera,sizeof(camera))==0 && c.confirmed==p.index);
    for (unsigned view=0;view<3;++view) {
        c.view=view;
        gcs_cloud_fit_view(&c,1080,460,false);
        assert(c.view==view && memcmp(&c.camera,&camera,sizeof(camera))==0);
        gcs_cloud_project(&c,1080,460,false);
        assert(c.drawn==4);
        int left=1080,right=0,top=460,bottom=0;
        for (unsigned i=0;i<c.drawn;++i) {
            const gcs_cloud_pixel_t px=c.pixels[i];
            if (px.x<left) left=px.x;
            if (px.x>right) right=px.x;
            if (px.y<top) top=px.y;
            if (px.y>bottom) bottom=px.y;
        }
        assert(left>=31 && right<=1049 && top>=13 && bottom<=447);
        assert(abs(left+right-1080)<=2 && abs(top+bottom-460)<=2);
        assert(right-left>=1000 || bottom-top>=430);
    }
    c.view=0;
    gcs_cloud_fit_view(&c,1080,460,false);
    float cloud_only_zoom=c.zoom;
    c.topo_node_count=1;
    c.topo_nodes[0]=(gcs_cloud_point_t){9,4,3};
    gcs_cloud_fit_view(&c,1080,460,true);
    assert(c.zoom<cloud_only_zoom);
    gcs_cloud_project(&c,1080,460,false);
    assert(c.topo_pixels[0][0]<=1049 && c.topo_pixels[0][1]>=13);
    c.topo_node_count=0;
    c.view=1;
    gcs_cloud_fit(&c);
    c.selected=0;
    assert(gcs_cloud_append_route(&c) && !gcs_cloud_append_route(&c));
    c.selected=2;
    assert(gcs_cloud_append_route(&c));
    c.selected=1;
    assert(gcs_cloud_append_route(&c) && c.route_count==3);
    assert(c.route[0]==0 && c.route[1]==2 && c.route[2]==1);
    assert(c.projected_route_count==0);
    gcs_cloud_project(&c,1080,460,false);
    assert(c.projected_route_count==3);
    int x_before=c.route_pixels[1][0], y_before=c.route_pixels[1][1];
    gcs_cloud_pan(&c,30,20);
    gcs_cloud_project(&c,1080,460,false);
    assert(c.route_pixels[1][0]==x_before+30 && c.route_pixels[1][1]==y_before+20);
    gcs_cloud_undo_route(&c);
    assert(c.route_count==2 && c.projected_route_count==2 && c.confirmed==2);
    c.selected=3;
    assert(gcs_cloud_append_route(&c) && c.route_count==3 && c.projected_route_count==2);
    gcs_cloud_undo_route(&c);
    gcs_cloud_fit(&c);
    assert(c.route_count==2 && c.projected_route_count==0);
    f=fopen(path,"wb");assert(f);fprintf(f,"GCSPOINTS1 %u frame\n",GCS_CLOUD_MAX+1);fclose(f);
    assert(!gcs_cloud_load(&c,path));assert(c.count==4);
    f=fopen(path,"wb");assert(f);fputs("GCSPOINTS1 1 frame\n",f);
    const float invalid[]={NAN,0,0};assert(fwrite(invalid,sizeof(invalid),1,f)==1);fclose(f);
    assert(!gcs_cloud_load(&c,path));assert(c.count==4);
    f=fopen(path,"wb");assert(f);fputs("GCSPOINTS1 1 frame\n",f);fclose(f);
    assert(!gcs_cloud_load(&c,path));assert(c.count==4 && c.route_count==2);remove(path);
    gcs_cloud_undo_route(&c);
    gcs_cloud_undo_route(&c);
    assert(c.route_count==0 && c.confirmed==-1);
    assert(gcs_cloud_reserve_points(&c,GCS_CLOUD_MAX));
    c.count=GCS_CLOUD_MAX;c.span=500;
    for(unsigned i=0;i<c.count;++i) c.points[i]=(gcs_cloud_point_t){(float)(i%91)-45,(float)(i/91)-45,(float)(i%7)};
    clock_t start=clock();
    for(int i=0;i<200;++i) {c.zoom=1+(i%10);gcs_cloud_project(&c,1080,460,false);assert(c.drawn<=GCS_CLOUD_DRAW_MAX);}
    double ms=(double)(clock()-start)*1000/CLOCKS_PER_SEC/200;
    static gcs_cloud_pixel_t resting[GCS_CLOUD_DRAW_MAX];
    c.zoom=1;
    gcs_cloud_project(&c,1080,460,false);
    unsigned resting_count=c.drawn;
    assert(resting_count>900);
    memcpy(resting,c.pixels,resting_count*sizeof(*resting));
    gcs_cloud_project(&c,1080,460,true);
    assert(c.moving && c.drawn==resting_count);
    assert(memcmp(resting,c.pixels,resting_count*sizeof(*resting))==0);
    c.count=1;
    c.span=1;
    c.view=1;
    memset(c.center,0,sizeof(c.center));
    for (int side=-1;side<=1;side+=2) {
        gcs_cloud_set_camera(&c,0.61f,side*1.4f);
        c.points[0]=c.camera.depth;
        gcs_cloud_project(&c,1080,460,false);
        assert(c.drawn==1);
        gcs_cloud_pixel_t before=c.pixels[0];
        gcs_cloud_orbit(&c,24,0);
        gcs_cloud_project(&c,1080,460,true);
        assert(c.drawn==1 && c.pixels[0].x>before.x+20 && abs(c.pixels[0].y-before.y)<=1);
        int after_x=c.pixels[0].x;
        gcs_cloud_orbit(&c,0,24);
        gcs_cloud_project(&c,1080,460,true);
        assert(c.drawn==1 && c.pixels[0].y>before.y+20 && abs(c.pixels[0].x-after_x)<=1);
    }
    gcs_cloud_release(&c);
    printf("PASS cloud bounds/load/reject/pick/XYZ/joystick/LOD; state_bytes=%zu projection_mean_ms=%.3f (host only)\n",sizeof(c),ms);
    return 0;
}
