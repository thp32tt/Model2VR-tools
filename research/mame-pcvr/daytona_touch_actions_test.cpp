// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_touch_actions.hpp"
#include "daytona_vr_menu.hpp"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
using namespace model2vr_mame;
namespace {
#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;} }while(false)
template<class T>T Handle(uintptr_t value){return reinterpret_cast<T>(value);}
const auto inst=Handle<XrInstance>(1),dummy_inst=Handle<XrInstance>(9);
const auto session=Handle<XrSession>(2);
const auto set=Handle<XrActionSet>(3);
std::vector<std::string> paths;
unsigned creates=0,destroys=0,attaches=0,syncs=0,states=0,down=0,active=7;
bool reject=false,valid=true;
std::atomic<bool>* stop_on_sync=nullptr;
XrResult sync_result=XR_SUCCESS;
XRAPI_ATTR XrResult XRAPI_CALL Path(XrInstance i,const char* p,XrPath* out){
    valid&=i==inst;paths.emplace_back(p);*out=paths.size();return XR_SUCCESS;
}
XRAPI_ATTR XrResult XRAPI_CALL CreateSet(XrInstance i,const XrActionSetCreateInfo* ci,XrActionSet* out){
    valid&=i==inst&&ci->type==XR_TYPE_ACTION_SET_CREATE_INFO;*out=set;return XR_SUCCESS;
}
XRAPI_ATTR XrResult XRAPI_CALL Create(XrActionSet s,const XrActionCreateInfo* ci,XrAction* out){
    valid&=s==set&&ci->type==XR_TYPE_ACTION_CREATE_INFO&&ci->actionType==XR_ACTION_TYPE_BOOLEAN_INPUT;
    *out=Handle<XrAction>(10+creates++);return XR_SUCCESS;
}
XRAPI_ATTR XrResult XRAPI_CALL Suggest(XrInstance i,const XrInteractionProfileSuggestedBinding* b){
    valid&=i==inst&&b->type==XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING&&
        paths.at(b->interactionProfile-1)=="/interaction_profiles/oculus/touch_controller"&&b->countSuggestedBindings==3;
    const char* buttons[]={"b/click","thumbstick/click","a/click"};
    for(unsigned j=0;j<3;++j)
        valid&=paths.at(b->suggestedBindings[j].binding-1)==std::string("/user/hand/right/input/")+buttons[j]&&
            b->suggestedBindings[j].action==Handle<XrAction>(10+j);
    return reject?XR_ERROR_PATH_UNSUPPORTED:XR_SUCCESS;
}
XRAPI_ATTR XrResult XRAPI_CALL Attach(XrSession s,const XrSessionActionSetsAttachInfo* a){
    valid&=s==session&&a->type==XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO&&a->countActionSets==1&&a->actionSets[0]==set;
    ++attaches;return XR_SUCCESS;
}
XRAPI_ATTR XrResult XRAPI_CALL Destroy(XrActionSet s){valid&=s==set;++destroys;return XR_SUCCESS;}
XRAPI_ATTR XrResult XRAPI_CALL Sync(XrSession s,const XrActionsSyncInfo* a){
    valid&=s==session&&a->type==XR_TYPE_ACTIONS_SYNC_INFO&&a->countActiveActionSets==1&&
        a->activeActionSets[0].actionSet==set&&a->activeActionSets[0].subactionPath==XR_NULL_PATH;
    ++syncs;if(stop_on_sync)stop_on_sync->store(true);return sync_result;
}
XRAPI_ATTR XrResult XRAPI_CALL State(XrSession s,const XrActionStateGetInfo* info,XrActionStateBoolean* b){
    valid&=s==session&&info->type==XR_TYPE_ACTION_STATE_GET_INFO&&info->subactionPath==XR_NULL_PATH&&b->type==XR_TYPE_ACTION_STATE_BOOLEAN;
    ++states;const auto mask=1u<<(reinterpret_cast<uintptr_t>(info->action)-10);
    b->currentState=bool(down&mask);b->isActive=bool(active&mask);return XR_SUCCESS;
}
}
int main(){
    DaytonaTouchCalls api{Path,CreateSet,Create,Suggest,Attach,Destroy,Sync,State};
    DaytonaTouchActions actions(api);
    CHECK(!actions.Read(false)&&!syncs);
    CHECK(actions.Open(inst,session)&&creates==3&&attaches==1);
    CHECK(!actions.Open(dummy_inst,session)&&attaches==1); // no second attachment
    down=4;CHECK(actions.Read(true)==4&&syncs==1&&states==3);
    active=3;CHECK(!actions.Read(true));active=7;
    sync_result=XR_SESSION_NOT_FOCUSED;const auto before=states;CHECK(!actions.Read(true)&&states==before);
    CHECK(!actions.Read(false)&&syncs==3);
    sync_result=XR_SUCCESS;actions.ProfileChanged();CHECK(!actions.Read(true));CHECK(actions.Read(true)==4);
    // Feed the actual XR action table into the actual menu, not simulated
    // commands: B opens, then A changes the displayed compositor size.
    DaytonaVrMenuState menu;
    auto poll=[&](unsigned buttons,bool submitted){down=buttons;return menu.PollTouch(actions.Read(true),submitted);};
    poll(0,false);CHECK(poll(1,false)==DaytonaMenuAction::Changed&&menu.Visible());
    poll(0,true);CHECK(poll(4,true)==DaytonaMenuAction::Changed&&menu.MenuSize()==DaytonaMenuSize::Large);
    // Stop observed inside the sync cannot read or apply recovered values.
    std::atomic<bool> stop{false};stop_on_sync=&stop;const auto prior=states;
    CHECK(!actions.Read(true,&stop)&&states==prior);stop_on_sync=nullptr;
    actions.Close();actions.Close();CHECK(destroys==1&&!actions.Read(true));
    creates=0;paths.clear();reject=true;
    CHECK(!actions.Open(inst,session)&&attaches==1&&!actions.Read(true));
    actions.Close();CHECK(destroys==2&&valid);
    return 0;
}
