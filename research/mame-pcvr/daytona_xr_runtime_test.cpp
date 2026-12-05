// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_xr_runtime.hpp"
using namespace model2vr_mame;
int main(){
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
       DaytonaMayGrantSceneEpoch(true,false,false,1))return 3;
    DaytonaSceneMailbox mailbox;
    DaytonaXrRuntime runtime(mailbox);
    if(runtime.Open(DaytonaViewProfile{})||runtime.SceneReady()||runtime.Focused()||runtime.RequestRecenter()||
       runtime.RequestExit()||runtime.Tick()!=DaytonaRuntimeTick::Error||mailbox.ProducerEpoch()!=0)return 2;
    runtime.Close();runtime.Close();
    return 0;
}
