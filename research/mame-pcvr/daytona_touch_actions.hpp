// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <openxr/openxr.h>
#include <array>
#include <atomic>
#include <cstring>
#include <optional>

namespace model2vr_mame {
// Optional input on the existing XR owner only. No pose, wheel, haptic,
// extension, extra session or second attach. Failure leaves F11 independent.
struct DaytonaTouchCalls {
    PFN_xrStringToPath path=xrStringToPath;
    PFN_xrCreateActionSet create_set=xrCreateActionSet;
    PFN_xrCreateAction create=xrCreateAction;
    PFN_xrSuggestInteractionProfileBindings suggest=xrSuggestInteractionProfileBindings;
    PFN_xrAttachSessionActionSets attach=xrAttachSessionActionSets;
    PFN_xrDestroyActionSet destroy=xrDestroyActionSet;
    PFN_xrSyncActions sync=xrSyncActions;
    PFN_xrGetActionStateBoolean state=xrGetActionStateBoolean;
};
class DaytonaTouchActions {
    DaytonaTouchCalls api_;
    XrActionSet set_=XR_NULL_HANDLE;
    std::array<XrAction,3> actions_{};
    XrSession session_=XR_NULL_HANDLE;
    bool boundary_=false;
public:
    explicit DaytonaTouchActions(DaytonaTouchCalls calls={}):api_(calls){}
    DaytonaTouchActions(const DaytonaTouchActions&)=delete;
    DaytonaTouchActions& operator=(const DaytonaTouchActions&)=delete;
    bool Open(XrInstance inst,XrSession session,const std::atomic<bool>* stop=nullptr){
        const auto cancelled=[&](){return stop&&stop->load();};
        if(!inst||!session||set_||cancelled())return false;
        XrActionSetCreateInfo sc{};sc.type=XR_TYPE_ACTION_SET_CREATE_INFO;
        std::strcpy(sc.actionSetName,"daytona_menu");std::strcpy(sc.localizedActionSetName,"Daytona VR menu");
        XrActionSet created=XR_NULL_HANDLE;
        if(api_.create_set(inst,&sc,&created)!=XR_SUCCESS||!created)return false;
        set_=created;
        // Closing the set also destroys all of its child actions.
        const auto failed=[&](){Close();return false;};
        const char* names[]={"menu_toggle","menu_next","menu_apply"};
        const char* labels[]={"Open or close menu","Next setting","Apply setting"};
        const char* paths[]={"/user/hand/right/input/b/click","/user/hand/right/input/thumbstick/click",
                            "/user/hand/right/input/a/click"};
        std::array<XrActionSuggestedBinding,3> binds{};
        for(unsigned j=0;j<binds.size();++j){
            XrActionCreateInfo ci{};ci.type=XR_TYPE_ACTION_CREATE_INFO;ci.actionType=XR_ACTION_TYPE_BOOLEAN_INPUT;
            std::strcpy(ci.actionName,names[j]);std::strcpy(ci.localizedActionName,labels[j]);
            if(cancelled()||api_.create(set_,&ci,&actions_[j])!=XR_SUCCESS||!actions_[j])return failed();
            binds[j].action=actions_[j];
            if(cancelled()||api_.path(inst,paths[j],&binds[j].binding)!=XR_SUCCESS||!binds[j].binding)return failed();
        }
        XrInteractionProfileSuggestedBinding suggest{};suggest.type=XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING;
        if(cancelled()||api_.path(inst,"/interaction_profiles/oculus/touch_controller",&suggest.interactionProfile)!=XR_SUCCESS||
           !suggest.interactionProfile)return failed();
        suggest.countSuggestedBindings=3;suggest.suggestedBindings=binds.data();
        if(cancelled()||api_.suggest(inst,&suggest)!=XR_SUCCESS)return failed();
        XrSessionActionSetsAttachInfo attach{};attach.type=XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO;
        attach.countActionSets=1;attach.actionSets=&set_;
        if(cancelled()||api_.attach(session,&attach)!=XR_SUCCESS)return failed();
        session_=session;
        return true;
    }
    void ProfileChanged() noexcept {boundary_=true;}
    std::optional<unsigned> Read(bool eligible,const std::atomic<bool>* stop=nullptr){
        if(boundary_){boundary_=false;return std::nullopt;}
        const auto cancelled=[&](){return stop&&stop->load();};
        if(!eligible||!session_||cancelled())return std::nullopt;
        XrActiveActionSet active{set_,XR_NULL_PATH};
        XrActionsSyncInfo sync{};sync.type=XR_TYPE_ACTIONS_SYNC_INFO;sync.countActiveActionSets=1;sync.activeActionSets=&active;
        if(api_.sync(session_,&sync)!=XR_SUCCESS)return std::nullopt; // includes SESSION_NOT_FOCUSED
        unsigned mask=0;
        for(unsigned j=0;j<actions_.size();++j){
            XrActionStateGetInfo info{};info.type=XR_TYPE_ACTION_STATE_GET_INFO;info.action=actions_[j];
            XrActionStateBoolean state{};state.type=XR_TYPE_ACTION_STATE_BOOLEAN;
            if(cancelled()||api_.state(session_,&info,&state)!=XR_SUCCESS||state.type!=XR_TYPE_ACTION_STATE_BOOLEAN||
               state.isActive!=XR_TRUE||state.currentState>XR_TRUE)return std::nullopt;
            if(state.currentState)mask|=1u<<j;
        }
        return cancelled()?std::nullopt:std::optional<unsigned>(mask);
    }
    void Close() noexcept {
        session_=XR_NULL_HANDLE;actions_={};boundary_=false;
        if(set_){api_.destroy(set_);set_=XR_NULL_HANDLE;}
    }
};
}
