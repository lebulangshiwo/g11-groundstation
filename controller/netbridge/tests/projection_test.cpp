#include "projection.hpp"
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
using J=nlohmann::json;
static J fixture() {
    J source={{"status","VALID"},{"usable",true},{"age_s",.05},{"frame_id","local_map"}};
    J s={{"transmission_mode","split"},{"online",true},{"input_kind","live_snapshot"},
        {"source_mode","simulation"},{"boot_id","test-boot"},{"sources",J::object()},{"streams",J::object()},
        {"modules",J::array({{{"id","collector"},{"validity","VALID"},{"health","UNKNOWN"}},
                            {{"id","algorithm"},{"validity","STALE"},{"health","DEAD"}}})}};
    for(auto name:{"odometry","battery","gps_status","gps_fix","modules"})
        s["streams"][name]={{"stale_after_ms",name==std::string("odometry")?300:3000},{"message_age_s",.05},{"message_fresh",true}};
    source["data"]={{"position_m",{1,2,3}},{"orientation_xyzw",{0,0,0,1}},
        {"linear_velocity_mps",{3,4,-2}},{"linear_velocity_frame_id","local_map"}};
    s["sources"]["odometry"]=source;
    source["data"]={{"voltage_v",22.5},{"percentage",.9}}; s["sources"]["battery"]=source;
    source["data"]={{"latitude_deg",30},{"longitude_deg",120},{"altitude_wgs84_m",55},{"fix_status",0}};
    s["sources"]["gps"]=source;
    return s;
}
int main() {
    auto s=fixture(); auto a=gcs::project(s,J::object(),1);
    assert(a.valid&GCS_POSITION); assert(a.altitude_m==3 && a.local_coordinates && !a.position_frame[0]);
    assert(a.valid&GCS_VOLTAGE); assert(a.battery_voltage_v==22.5);
    assert(!(a.valid&(GCS_BATTERY|GCS_SATELLITES|GCS_MODE|GCS_DISTANCE|GCS_SPEED|GCS_VERTICAL)));
    assert(a.modules_known==2 && a.modules_unknown==2 && a.modules_dead==0);
    auto coordinates=J{{"confirmed",true},{"z_up",true},{"frame_id","local_map"}};
    a=gcs::project(s,coordinates,2); assert(a.speed_mps==5 && a.vertical_mps==-2 && (a.valid&GCS_SPEED));
    assert(!std::strcmp(a.position_frame,"local_map"));
    coordinates["frame_id"]="other"; a=gcs::project(s,coordinates,3);
    assert(!(a.valid&GCS_SPEED) && !a.position_frame[0]);
    // A fresh projection is not a new source sample. Battery can outlive odometry.
    a=gcs::project(s,J::object(),4); gcs_model_t m; gcs_model_init(&m);
    gcs_model_external_connection(&m,1,true); assert(gcs_model_receive(&m,1,&a,1000));
    assert(gcs_model_field_valid(&m,GCS_POSITION,1249)); assert(!gcs_model_field_valid(&m,GCS_POSITION,1250));
    assert(gcs_model_field_valid(&m,GCS_VOLTAGE,1250)); assert(!gcs_model_can_rehearse(&m,1000));
    s["sources"]["odometry"]["usable"]=false; a=gcs::project(s,J::object(),5); assert(!(a.valid&GCS_POSITION));
    s["sources"]["gps"]["usable"]=false; a=gcs::project(s,J::object(),6); assert(!(a.valid&GCS_GPS));
    s["sources"]["battery"]["age_s"]=4; a=gcs::project(s,J::object(),7); assert(!(a.valid&GCS_VOLTAGE));
    s["input_kind"]="historical_replay"; assert(gcs::project(s,J::object(),8).valid==0);
    s=fixture(); s["online"]=false; assert(gcs::project(s,J::object(),9).valid==0);
    s=fixture(); s["sources"]["odometry"]["data"]["orientation_xyzw"]={0,0,0,0};
    assert(!(gcs::project(s,J::object(),10).valid&GCS_HEADING));
    auto event=gcs::project_json(fixture(),J::object(),11);
    assert(event["values"]["battery"].is_null() && event["values"]["batteryVoltage"]==22.5);
    assert(event["altitudeLabel"]=="局部 Z" && event["valid_for_ms"]["altitude"]==250);
    std::cout<<"PASS: source expiry, independent battery, GPS pairing guard, unknown semantics, replay/offline lock, module authority, shared native/Qt projection\n";
}
