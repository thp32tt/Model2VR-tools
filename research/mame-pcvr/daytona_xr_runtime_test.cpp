// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_xr_runtime.hpp"
using namespace model2vr_mame;
int main(){
    if(std::strcmp(DaytonaXrSessionStateLabel(XR_SESSION_STATE_FOCUSED),"FOCUSED")||
       std::strcmp(DaytonaXrSessionStateLabel(XR_SESSION_STATE_VISIBLE),"VISIBLE")||
       std::strcmp(DaytonaXrSessionStateLabel(XR_SESSION_STATE_UNKNOWN),"UNKNOWN"))return 9;
    if(SessionAction(XR_SESSION_STATE_READY,false)!=DaytonaSessionAction::Begin||
       SessionAction(XR_SESSION_STATE_READY,true)!=DaytonaSessionAction::None||
       SessionAction(XR_SESSION_STATE_STOPPING,true)!=DaytonaSessionAction::End||
       SessionAction(XR_SESSION_STATE_STOPPING,false)!=DaytonaSessionAction::None||
       SessionAction(XR_SESSION_STATE_FOCUSED,true)!=DaytonaSessionAction::None||
       SessionAction(XR_SESSION_STATE_LOSS_PENDING,true)!=DaytonaSessionAction::Lost||
       SessionAction(XR_SESSION_STATE_LOSS_PENDING,false)!=DaytonaSessionAction::Lost||
       SessionAction(XR_SESSION_STATE_EXITING,false)!=DaytonaSessionAction::Exit)return 1;
    if(!DaytonaMayGrantSceneEpoch(true,false,false,0)||
       DaytonaMayGrantSceneEpoch(false,false,false,0)||
       DaytonaMayGrantSceneEpoch(true,true,false,0)||
       DaytonaMayGrantSceneEpoch(true,false,true,0)||
       DaytonaMayGrantSceneEpoch(true,false,false,1)||
       DaytonaMayGrantSceneEpoch(true,false,false,0,true))return 3;
    // Two focus events in one poll pass must close the old menu and
    // suppress a held key even when the final state is FOCUSED again.
    DaytonaControlBoundary boundary;
    DaytonaVrMenuState menu;
    bool flat=false,visible=false,pressed=false;
    unsigned denied=0;
    const DaytonaFrameControls controls=[&](bool focused,bool& f,bool& v){
        if(!focused)++denied;
        menu.Poll(focused,pressed,false,false);
        f=menu.FlatTiles();v=menu.Visible();
    };
    boundary.Dispatch(true,flat,visible,controls);pressed=true;
    boundary.Dispatch(true,flat,visible,controls);if(!visible)return 4;
    pressed=false;boundary.Dispatch(true,flat,visible,controls);pressed=true;
    boundary.Observe(XR_SESSION_STATE_VISIBLE);
    boundary.Observe(XR_SESSION_STATE_FOCUSED);
    boundary.Dispatch(true,flat,visible,controls);
    if(visible||denied!=1)return 5;
    boundary.Dispatch(true,flat,visible,controls);if(visible)return 6;
    pressed=false;boundary.Dispatch(true,flat,visible,controls);pressed=true;
    boundary.Dispatch(true,flat,visible,controls);if(!visible)return 7;
    boundary.Invalidate();boundary.Dispatch(false,flat,visible,controls);
    if(visible||denied!=2)return 8;
    std::atomic<bool> stop{false};
    if(!DaytonaMayBeginSession(false,nullptr)||!DaytonaMayBeginSession(false,&stop)||
       DaytonaMayBeginSession(true,&stop))return 11;
    stop.store(true);
    if(DaytonaMayBeginSession(false,&stop))return 12;
    // A pre-cancelled real Open must return before contacting a runtime.
    DaytonaSceneMailbox cancelled_box;
    DaytonaXrRuntime cancelled(cancelled_box);
    if(cancelled.OpenMenuOnly(&stop)||!cancelled.StartupCancelled()||cancelled.SceneReady()||
       cancelled.MenuReady()||cancelled_box.ProducerEpoch())return 13;
    stop.store(false);
    if(cancelled.OpenMenuOnly()||cancelled.SceneReady()||cancelled.MenuReady())return 14;
    DaytonaSceneMailbox mailbox;
    DaytonaXrRuntime runtime(mailbox);
    if(runtime.Open(DaytonaViewProfile{})||runtime.SceneReady()||runtime.MenuReady()||runtime.MenuAvailable()||runtime.Focused()||runtime.RequestRecenter()||
       runtime.RequestExit()||runtime.Tick()!=DaytonaRuntimeTick::Error||mailbox.ProducerEpoch()!=0)return 2;
    runtime.Close();runtime.Close();
    // Close is terminal for this owner object. Reopening requires a fresh runtime.
    if(runtime.OpenMenuOnly()||runtime.SceneReady()||runtime.MenuReady())return 10;
    return 0;
}
