#include "../src/probe/daytona_calibrated_camera.hpp"
#include <sstream>
#include <cmath>
using namespace m2vr::daytona;
int main(){
    const std::string digest(64,'a');
    std::istringstream in("MODEL2VR_CAMERA_V1 "+digest+
        " 1 0 0 0 1 0 0 0 -1 10 .05 1000 4 1 10 1 2 20 2 3 30 3 4 40 4");
    CameraProfile p{};
    if(!ReadCameraProfile(in,p)||p.Find(1,10)!=CalibratedPass::World||
       p.Find(2,20)!=CalibratedPass::Sky||p.Find(3,30)!=CalibratedPass::Hud||
       p.Find(4,40)!=CalibratedPass::Auxiliary||p.Find(1,30)!=CalibratedPass::Unknown)return 1;
    std::istringstream bad("MODEL2VR_CAMERA_V1 "+digest+
        " 1 0 0 0 1 0 0 0 -1 10 .05 1000 2 1 10 1 1 10 3");
    if(ReadCameraProfile(bad,p)||p.count!=4)return 2;
    CameraMatrix identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    m2vr::pose::EyeView a{},b{};
    for(auto* e:{&a,&b}){
        e->fov_left_right_up_down[0]=-.7f;e->fov_left_right_up_down[1]=.9f;
        e->fov_left_right_up_down[2]=.8f;e->fov_left_right_up_down[3]=-.6f;
    }
    EyeMatrices left{},right{},sky{};
    a.position_m[0]=-.032f;b.position_m[0]=.032f;
    if(!BuildCalibratedEye(identity,p,a,CalibratedPass::World,left)||
       !BuildCalibratedEye(identity,p,b,CalibratedPass::World,right)||
       !BuildCalibratedEye(identity,p,b,CalibratedPass::Sky,sky))return 3;
    const auto close=[](float x,float y){return std::abs(x-y)<1.e-5f;};
    if(!close(left.view[12],.032f)||!close(right.view[12],-.032f)||
       !close(left.view[10],.1f)||!close(sky.view[12],0.f)||
       close(left.projection[8],0.f)||!close(left.projection[11],1.f))return 4;
    b.orientation_xyzw[1]=std::sqrt(.5f);b.orientation_xyzw[3]=std::sqrt(.5f);
    if(!BuildCalibratedEye(identity,p,b,CalibratedPass::Sky,sky)||
       !close(sky.view[10],0.f)||!close(std::abs(sky.view[8]),.1f))return 5;
    const auto prior=sky;
    if(BuildCalibratedEye(identity,p,b,CalibratedPass::Hud,sky)||sky.view!=prior.view)return 6;
    return 0;
}
