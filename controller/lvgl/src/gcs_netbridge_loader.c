#define _POSIX_C_SOURCE 200809L
#include "gcs_netbridge_loader.h"
#include <dlfcn.h>
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void (*connection_cb)(uint64_t, bool);
static bool (*sample_cb)(uint64_t, const gcs_sample_t *);
static void (*cloud_cb)(int, const gcs_live_cloud_frame_t *);
static pthread_once_t once=PTHREAD_ONCE_INIT;
static void *receive(void *unused)
{
    (void)unused;
    const char *library=getenv("GCS_NETBRIDGE_LIBRARY"), *config=getenv("GCS_NETBRIDGE_CONFIG");
    if (!library || !*library || !config || !*config) return NULL;
    void *module=dlopen(library,RTLD_NOW | RTLD_LOCAL);
    if (!module) { fprintf(stderr,"GCS: cannot load native NetBridge runtime: %s\n",dlerror()); return NULL; }
    unsigned (*abi)(void)=dlsym(module,"gcs_netbridge_abi");
    unsigned (*sample_size)(void)=dlsym(module,"gcs_netbridge_sample_size");
    const char *(*version)(void)=dlsym(module,"gcs_netbridge_sdk_version");
    unsigned (*cloud_size)(void)=dlsym(module,"gcs_netbridge_cloud_size");
    int (*poll_cloud)(void*,gcs_live_cloud_frame_t*)=dlsym(module,"gcs_netbridge_poll_cloud");
    void *(*open_client)(const char*,char*,unsigned)=dlsym(module,"gcs_netbridge_open");
    int (*poll_client)(void*,gcs_sample_t*,bool*)=dlsym(module,"gcs_netbridge_poll");
    void (*close_client)(void*)=dlsym(module,"gcs_netbridge_close");
    bool compatible_sample=abi && sample_size &&
        ((abi()==2 && sample_size()==sizeof(gcs_sample_t)) ||
         (abi()==1 && sample_size()==offsetof(gcs_sample_t,position_frame)));
    if (!compatible_sample || !open_client || !poll_client || !close_client || !version || !version() ||
        strcmp(version(),GCS_NETBRIDGE_SDK_VERSION_REQUIRED)) {
        fprintf(stderr,"GCS: incompatible native NetBridge UI ABI\n"); dlclose(module); return NULL;
    }
    char error[256]={0};
    void *client=open_client(config,error,sizeof(error));
    if (!client) { fprintf(stderr,"GCS: NetBridge initialization failed; check transport config and native dependencies\n"); dlclose(module); return NULL; }
    uint64_t epoch=1;
    bool previous=false;
    gcs_live_cloud_frame_t *cloud=NULL;
    if (cloud_cb && poll_cloud && cloud_size && cloud_size()==sizeof(*cloud)) cloud=malloc(sizeof(*cloud));
    /* The vendor application owns process shutdown. One detached read-only thread,
     * one latest sample slot, 5 Hz presentation; SDK subscriptions remain 30/1/5 Hz. */
    for (;;) {
        bool connected=false;
        gcs_sample_t sample={0};
        if (poll_client(client,&sample,&connected)!=0) break;
        if (connected!=previous) {
            if (connected) ++epoch;
            connection_cb(epoch,connected); previous=connected;
        }
        if (connected) sample_cb(epoch,&sample);
        if (cloud) {
            int result=poll_cloud(client,cloud);
            cloud_cb(result,result==2 ? cloud : NULL);
        }
        struct timespec wait={0,200000000}; nanosleep(&wait,NULL);
    }
    connection_cb(epoch,false);
    if (cloud_cb) cloud_cb(0,NULL);
    free(cloud);
    close_client(client); dlclose(module);
    return NULL;
}
static void start_once(void)
{
    if (!getenv("GCS_NETBRIDGE_LIBRARY") || !getenv("GCS_NETBRIDGE_CONFIG")) return;
    pthread_t thread;
    if (!pthread_create(&thread,NULL,receive,NULL)) pthread_detach(thread);
    else fprintf(stderr,"GCS: cannot start native state receiver\n");
}
void gcs_netbridge_start(void (*connection)(uint64_t,bool),bool (*submit)(uint64_t,const gcs_sample_t*),
                         void (*cloud)(int,const gcs_live_cloud_frame_t*))
{
    connection_cb=connection; sample_cb=submit; cloud_cb=cloud;
    pthread_once(&once,start_once);
}
