// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_xr_runtime.hpp"
using namespace model2vr_mame;
int main(){
    // Exercise the exact startup metadata helpers used before creating
    // an instance or either eye. Unterminated fields never reach strcmp.
    XrExtensionProperties extension{XR_TYPE_EXTENSION_PROPERTIES};
    std::strcpy(extension.extensionName,XR_KHR_D3D11_ENABLE_EXTENSION_NAME);
    if(!DaytonaXrD3D11Extension({extension}))return 15;
    auto malformed=extension;malformed.type=XR_TYPE_UNKNOWN;
    if(DaytonaXrD3D11Extension({extension,malformed}))return 16;
    malformed=extension;std::memset(malformed.extensionName,'A',sizeof(malformed.extensionName));
    if(DaytonaXrD3D11Extension({extension,malformed}))return 17;
    std::string_view name;
    if(DaytonaXrText(malformed.extensionName,name)||!name.empty())return 18;
    XrViewConfigurationView eye{XR_TYPE_VIEW_CONFIGURATION_VIEW};
    eye.recommendedImageRectWidth=160;eye.maxImageRectWidth=256;
    eye.recommendedImageRectHeight=96;eye.maxImageRectHeight=128;
    eye.recommendedSwapchainSampleCount=eye.maxSwapchainSampleCount=1;
    XrSystemGraphicsProperties limits{};limits.maxSwapchainImageWidth=128;limits.maxSwapchainImageHeight=128;
    unsigned w=0,h=0;
    if(!DaytonaXrEyeExtent(eye,limits,DiagnosticD3D11Renderer::MaxEyeDimension,w,h)||w!=128||h!=77)return 19;
    auto bad=eye;bad.type=XR_TYPE_UNKNOWN;
    if(DaytonaXrEyeExtent(bad,limits,DiagnosticD3D11Renderer::MaxEyeDimension,w,h)||w||h)return 20;
    bad=eye;bad.recommendedImageRectWidth=257;
    if(DaytonaXrEyeExtent(bad,limits,DiagnosticD3D11Renderer::MaxEyeDimension,w,h))return 21;
    bad=eye;bad.maxSwapchainSampleCount=0;
    if(DaytonaXrEyeExtent(bad,limits,DiagnosticD3D11Renderer::MaxEyeDimension,w,h))return 22;
    bad=eye;bad.recommendedSwapchainSampleCount=0;
    if(DaytonaXrEyeExtent(bad,limits,DiagnosticD3D11Renderer::MaxEyeDimension,w,h))return 23;
    for(auto state:{XR_SESSION_STATE_IDLE,XR_SESSION_STATE_READY,XR_SESSION_STATE_SYNCHRONIZED,
        XR_SESSION_STATE_VISIBLE,XR_SESSION_STATE_FOCUSED,XR_SESSION_STATE_STOPPING,
        XR_SESSION_STATE_LOSS_PENDING,XR_SESSION_STATE_EXITING})
        if(!DaytonaXrSessionEventValid(state))return 24;
    if(DaytonaXrSessionEventValid(XR_SESSION_STATE_UNKNOWN)||
       DaytonaXrSessionEventValid(static_cast<XrSessionState>(999)))return 25;
    if(DaytonaXrEventEnvelopeValid(XR_TYPE_UNKNOWN)||DaytonaXrEventEnvelopeValid(XR_TYPE_EVENT_DATA_BUFFER)||
       !DaytonaXrEventEnvelopeValid(XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)||
       !DaytonaXrEventEnvelopeValid(XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING))return 26;
    // The same session's lifecycle clock survives Begin/End, unlike the
    // per-running-frame timeline. Invalid events cannot overwrite it.
    DaytonaXrSessionEventTimeline chronology;
    if(chronology.Observe(0)||chronology.Observe(-1)||!chronology.Observe(100)||
       chronology.Observe(99)||!chronology.Observe(100)||!chronology.Observe(101)||
       chronology.Observe(100))return 34;
    DaytonaXrSessionEventTimeline fresh_session;
    if(!fresh_session.Observe(1))return 35;
    // Native event admission depends on actual begin/end ownership.
    for(auto state:{XR_SESSION_STATE_SYNCHRONIZED,XR_SESSION_STATE_VISIBLE,XR_SESSION_STATE_FOCUSED})
        if(DaytonaXrSessionRunningConsistent(state,false)||!DaytonaXrSessionRunningConsistent(state,true))return 31;
    if(!DaytonaXrSessionRunningConsistent(XR_SESSION_STATE_IDLE,false)||
       DaytonaXrSessionRunningConsistent(XR_SESSION_STATE_IDLE,true))return 32;
    for(auto state:{XR_SESSION_STATE_READY,XR_SESSION_STATE_STOPPING,XR_SESSION_STATE_LOSS_PENDING,XR_SESSION_STATE_EXITING})
        if(!DaytonaXrSessionRunningConsistent(state,false)||!DaytonaXrSessionRunningConsistent(state,true))return 33;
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
    // Actual owner dispatch must never re-grant F11 focus when a loss
    // reset callback requests stop. Preserve the pending reset until the
    // terminal denied callback; also reject a pre-cancelled focus grant.
    DaytonaControlBoundary stopping_boundary;
    unsigned focused_calls=0,denied_calls=0;
    const DaytonaFrameControls stop_during_reset=[&](bool focused,bool&,bool&){
        if(focused)++focused_calls;
        else{++denied_calls;stop.store(true);}
    };
    stopping_boundary.Invalidate();
    if(stopping_boundary.Dispatch(true,flat,visible,stop_during_reset,&stop)||
       focused_calls||denied_calls!=1)return 27;
    if(stopping_boundary.Dispatch(true,flat,visible,stop_during_reset,&stop)||
       focused_calls||denied_calls!=1)return 28;
    if(!stopping_boundary.Dispatch(false,flat,visible,stop_during_reset,&stop)||
       focused_calls||denied_calls!=2)return 29;
    stop.store(false);
    if(!stopping_boundary.Dispatch(true,flat,visible,stop_during_reset,&stop)||
       focused_calls!=1||denied_calls!=2)return 30;
    if(!DaytonaMayBeginSession(false,nullptr)||!DaytonaMayBeginSession(false,&stop)||
       DaytonaMayBeginSession(true,&stop))return 11;
    stop.store(true);
    if(DaytonaMayBeginSession(false,&stop))return 12;
    // READY admission uses the actual owner graphics check and rechecks
    // cancellation after it. A pre-cancelled begin must not query the device.
    unsigned health_queries=0;
    const auto healthy=[&](){++health_queries;return true;};
    if(DaytonaXrAdmitBegin(false,&stop,healthy)!=DaytonaXrBeginAdmission::Cancelled||health_queries)return 36;
    stop.store(false);
    if(DaytonaXrAdmitBegin(true,&stop,healthy)!=DaytonaXrBeginAdmission::Cancelled||health_queries)return 37;
    if(DaytonaXrAdmitBegin(false,&stop,healthy)!=DaytonaXrBeginAdmission::Ready||health_queries!=1)return 38;
    if(DaytonaXrAdmitBegin(false,&stop,[]{return false;})!=DaytonaXrBeginAdmission::GraphicsLost)return 39;
    if(DaytonaXrAdmitBegin(false,&stop,[&](){stop.store(true);return true;})!=DaytonaXrBeginAdmission::Cancelled)return 40;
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
