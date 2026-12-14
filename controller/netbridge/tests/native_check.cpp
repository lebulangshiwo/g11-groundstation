#include "native.h"
#include <chrono>
#include <iostream>
#include <thread>
#include <cstring>
int main(int argc,char** argv) {
    const bool verify_cloud=argc==3 && std::strcmp(argv[2],"--cloud")==0;
    if((argc!=2 && !verify_cloud) || gcs_netbridge_abi()!=2 || gcs_netbridge_sample_size()!=sizeof(gcs_sample_t) ||
        std::strcmp(gcs_netbridge_sdk_version(),GCS_NETBRIDGE_SDK_VERSION_REQUIRED)!=0 ||
        gcs_netbridge_cloud_size()!=sizeof(gcs_live_cloud_frame_t)) return 1;
    char error[256]={0}; auto client=gcs_netbridge_open(argv[1],error,sizeof(error));
    if(!client) { std::cerr<<"native open failed: "<<error<<'\n';return 2; }
    bool states=false,cloud_ok=!verify_cloud;
    gcs_live_cloud_frame_t cloud{};
    for(unsigned i=0;i<150 && !(states && cloud_ok);++i) {
        gcs_sample_t sample{}; bool router=false;
        if(gcs_netbridge_poll(client,&sample,&router)!=0) break;
        if(router && (sample.valid&GCS_POSITION) && (sample.valid&GCS_VOLTAGE)) {
            states=sample.test_source && sample.per_field_expiry && sample.local_coordinates &&
                !(sample.valid&(GCS_BATTERY|GCS_MODE|GCS_DISTANCE|GCS_SATELLITES));
        }
        if(verify_cloud && gcs_netbridge_poll_cloud(client,&cloud)==2)
            cloud_ok=cloud.simulated && cloud.count>0 && cloud.count<=GCS_LIVE_MAX_POINTS &&
                cloud.source_points>=cloud.count && std::strcmp(cloud.frame,"slam_map")==0;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    gcs_netbridge_close(client);
    std::cout<<((states && cloud_ok)?"PASS":"FAIL")<<": SDK native synthetic integration, A="<<states<<" B=";
    if(verify_cloud) std::cout<<cloud_ok<<" "<<cloud.count<<" points";
    else std::cout<<"not requested";
    std::cout<<"\n";
    return states && cloud_ok ? 0 : 3;
}
