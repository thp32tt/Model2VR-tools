// SPDX-License-Identifier: GPL-2.0-or-later
#include "daytona_bridge_producer.hpp"
using namespace model2vr_mame;
struct TestMailbox {
    uint64_t active=0,last=0;unsigned subs=0,unsubs=0;
    uint64_t Subscribe(){++subs;if(active)return 0;return active=++last;}
    void Unsubscribe(uint64_t epoch){++unsubs;if(epoch==active)active=0;}
};
int main(){
    TestMailbox box;DaytonaBridgeProducer<TestMailbox> gate(box);
    if(gate.Admit(DAYTONA_BRIDGE_RUNNING)||box.subs)return 1;
    gate.Arm();
    if(gate.Admit(DAYTONA_BRIDGE_STARTING)||box.subs||!gate.Armed())return 2;
    if(!gate.Admit(DAYTONA_BRIDGE_RUNNING)||box.subs!=1||gate.Epoch()!=box.active)return 3;
    const auto old=gate.Epoch();
    if(!gate.Admit(DAYTONA_BRIDGE_RUNNING)||gate.Epoch()!=old||box.subs!=1)return 4;
    if(gate.Admit(DAYTONA_BRIDGE_ERROR)||gate.Armed()||box.active||box.unsubs!=1)return 5;
    if(gate.Admit(DAYTONA_BRIDGE_RUNNING)||box.subs!=1)return 6;
    gate.Arm();if(!gate.Admit(DAYTONA_BRIDGE_RUNNING)||gate.Epoch()==old)return 7;
    if(gate.Admit(DAYTONA_BRIDGE_STOPPED)||box.active||box.unsubs!=2)return 8;
    gate.Arm();if(gate.Admit(DAYTONA_BRIDGE_ERROR)||box.subs!=2||box.unsubs!=2)return 9;
    const auto foreign=box.Subscribe();gate.Arm();
    if(gate.Admit(DAYTONA_BRIDGE_RUNNING)||gate.Armed()||box.active!=foreign)return 10;
    gate.Stop();if(box.active!=foreign||box.unsubs!=2)return 11;
    box.Unsubscribe(foreign);gate.Arm();if(!gate.Admit(DAYTONA_BRIDGE_RUNNING))return 12;
    if(gate.Admit(12345)||box.active||gate.Armed())return 13;
    gate.Arm();if(!gate.Admit(DAYTONA_BRIDGE_RUNNING))return 14;
    const auto suspended=gate.Epoch();
    if(gate.Admit(DAYTONA_BRIDGE_STARTING)||box.active||!gate.Armed())return 15;
    if(gate.Admit(DAYTONA_BRIDGE_STARTING)||box.unsubs!=5)return 16;
    if(!gate.Admit(DAYTONA_BRIDGE_RUNNING)||gate.Epoch()==suspended||!gate.Armed())return 17;
    gate.Stop();gate.Stop();if(box.unsubs!=6)return 18;
    // Actual emulator pause is separate from transient XR STARTING.
    gate.Arm();if(!gate.Admit(DAYTONA_BRIDGE_RUNNING))return 19;
    const auto before_pause=gate.Epoch();
    if(!gate.SetPaused(true)||gate.SetPaused(true)||box.active||!gate.Armed())return 20;
    const auto subs=box.subs;
    if(gate.Admit(DAYTONA_BRIDGE_RUNNING)||gate.Admit(DAYTONA_BRIDGE_STARTING)||
       gate.Admit(DAYTONA_BRIDGE_RUNNING)||box.subs!=subs)return 21;
    // Reset/postload invalidation must not clear the actual paused state.
    gate.Suspend();if(gate.Admit(DAYTONA_BRIDGE_RUNNING))return 22;
    if(!gate.SetPaused(false)||gate.SetPaused(false)||!gate.Admit(DAYTONA_BRIDGE_RUNNING)||
       gate.Epoch()==before_pause||box.subs!=subs+1)return 23;
    gate.SetPaused(true);if(gate.Admit(DAYTONA_BRIDGE_ERROR)||gate.Armed())return 24;
    gate.Arm();if(!gate.Admit(DAYTONA_BRIDGE_RUNNING))return 25;
    gate.Stop();
    // No observable STARTING between remote sessions: old source epoch
    // still must be revoked. Zero token never creates ownership.
    gate.Arm();
    if(gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,0)||box.active)return 26;
    if(!gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,41)||gate.RemoteEpoch()!=41)return 27;
    const auto session_a=gate.Epoch();
    if(!gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,41)||gate.Epoch()!=session_a)return 28;
    if(!gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,42)||gate.Epoch()==session_a||gate.RemoteEpoch()!=42)return 29;
    if(gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,0)||box.active||gate.RemoteEpoch())return 30;
    if(!gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,42))return 31;
    gate.SetPaused(true);
    if(gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,43)||gate.RemoteEpoch()||box.active)return 32;
    gate.SetPaused(false);
    if(!gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,43)||gate.RemoteEpoch()!=43)return 33;
    // A lower remote token cannot resurrect a retired subscription,
    // even across an intervening zero or STARTING observation.
    const auto before_stale=gate.CaptureEpoch();
    if(gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,42)||gate.CaptureEpoch()||
       gate.MatchesCapture(before_stale)||!gate.Armed())return 49;
    if(gate.AdmitSession(DAYTONA_BRIDGE_STARTING,0)||
       gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,42)||gate.CaptureEpoch())return 50;
    if(!gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,43)||gate.MatchesCapture(before_stale))return 51;
    const auto capture=gate.CaptureEpoch();
    if(!capture||!gate.MatchesCapture(capture)||gate.MatchesCapture(0))return 35;
    if(!gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,44)||gate.MatchesCapture(capture))return 36;
    const auto second=gate.CaptureEpoch();
    if(!second||!gate.MatchesCapture(second))return 37;
    gate.SetPaused(true);if(gate.CaptureEpoch()||gate.MatchesCapture(second))return 38;
    gate.SetPaused(false);if(!gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,44)||gate.MatchesCapture(second))return 39;
    const auto third=gate.CaptureEpoch();gate.Suspend();
    if(gate.MatchesCapture(third)||gate.CaptureEpoch())return 40;
    if(!gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,44)||gate.MatchesCapture(third))return 41;
    if(gate.AdmitSession(DAYTONA_BRIDGE_ERROR,43)||gate.RemoteEpoch()||gate.Armed()||gate.CaptureEpoch())return 34;
    // Machine exit is not pause: late notifier events, status and reset
    // cannot restore local ownership, even when XR reports a new session.
    gate.Arm();if(!gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,45))return 42;
    const auto ending=gate.CaptureEpoch();const auto end_subs=box.subs;
    const auto end_unsubs=box.unsubs;
    if(!gate.EndMachine()||gate.EndMachine()||!gate.Ended()||gate.Armed()||
       box.active||box.unsubs!=end_unsubs+1||gate.MatchesCapture(ending))return 43;
    if(gate.SetPaused(true)||gate.SetPaused(false))return 44;
    gate.Suspend();gate.Stop();
    if(!gate.Ended()||gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,46)||
       box.subs!=end_subs||gate.RemoteEpoch()||gate.CaptureEpoch())return 45;
    // An explicit new Open/Arm is the only restart boundary.
    gate.Arm();if(gate.Ended()||!gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,46)||
       gate.MatchesCapture(ending))return 46;
    gate.SetPaused(true);if(!gate.EndMachine()||gate.SetPaused(false)||
       gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,47)||box.active)return 47;
    gate.Arm();if(!gate.EndMachine()||gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,48))return 48;
    // Only a new explicit arm permits a new DLL's smaller token space.
    gate.Arm();if(!gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,1))return 52;
    // Actual client uses separate DLL calls; no capture may be admitted
    // when the status changes or the two sampled epoch tokens disagree.
    int observed=0;unsigned status_reads=0,epoch_reads=0;
    auto running=[&](){++status_reads;return DAYTONA_BRIDGE_RUNNING;};
    auto stable=[&](){++epoch_reads;return uint64_t(1);};
    if(!gate.ObserveSession(running,stable,observed)||status_reads!=3||epoch_reads!=2)return 53;
    const auto stable_capture=gate.CaptureEpoch();
    epoch_reads=0;
    auto changing=[&](){return uint64_t(++epoch_reads+1);};
    if(gate.ObserveSession(running,changing,observed)||gate.CaptureEpoch()||
       gate.MatchesCapture(stable_capture)||!gate.Armed())return 54;
    if(gate.ObserveSession(running,stable,observed)||gate.CaptureEpoch())return 55;
    auto recovered=[&](){++epoch_reads;return uint64_t(3);};
    if(!gate.ObserveSession(running,recovered,observed)||gate.MatchesCapture(stable_capture))return 58;
    const auto recovered_capture=gate.CaptureEpoch();
    epoch_reads=0;
    auto zero_after_new=[&](){return ++epoch_reads==1?uint64_t(4):uint64_t(0);};
    if(gate.ObserveSession(running,zero_after_new,observed)||gate.MatchesCapture(recovered_capture)||
       gate.ObserveSession(running,recovered,observed)||gate.CaptureEpoch())return 59;
    auto latest=[&](){return uint64_t(4);};
    if(!gate.ObserveSession(running,latest,observed))return 60;
    status_reads=epoch_reads=0;
    auto ending_status=[&](){return ++status_reads==1?DAYTONA_BRIDGE_RUNNING:DAYTONA_BRIDGE_STOPPED;};
    if(gate.ObserveSession(ending_status,stable,observed)||gate.Armed()||
       observed!=DAYTONA_BRIDGE_STOPPED||epoch_reads!=1||box.active)return 56;
    gate.Arm();status_reads=epoch_reads=0;
    auto starting=[&](){++status_reads;return DAYTONA_BRIDGE_STARTING;};
    if(gate.ObserveSession(starting,stable,observed)||!gate.Armed()||
       status_reads!=1||epoch_reads||box.active)return 57;
    // A status transition inside the second token read must not grant
    // a capture, even when both tokens match. STARTING is recoverable;
    // a terminal final sample disarms and revokes.
    status_reads=epoch_reads=0;
    auto last_starting=[&](){return ++status_reads==3?DAYTONA_BRIDGE_STARTING:DAYTONA_BRIDGE_RUNNING;};
    if(gate.ObserveSession(last_starting,stable,observed)||!gate.Armed()||
       status_reads!=3||epoch_reads!=2||box.active)return 61;
    if(!gate.ObserveSession(running,stable,observed))return 62;
    const auto before_final=gate.CaptureEpoch();
    status_reads=epoch_reads=0;
    auto last_error=[&](){return ++status_reads==3?DAYTONA_BRIDGE_ERROR:DAYTONA_BRIDGE_RUNNING;};
    if(gate.ObserveSession(last_error,changing,observed)||gate.Armed()||
       observed!=DAYTONA_BRIDGE_ERROR||gate.MatchesCapture(before_final)||box.active)return 63;
    // Production export checkpoint is revoke-only. A newer observed token
    // retires the old capture even if a stale observation appears next.
    gate.Arm();if(!gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,10))return 64;
    const auto original=gate.CaptureEpoch();const auto original_subs=box.subs;
    status_reads=epoch_reads=0;
    auto ten=[&](){++epoch_reads;return uint64_t(10);};
    if(!gate.CheckCapture(original,10,running,ten)||status_reads!=2||
       epoch_reads!=1||box.subs!=original_subs)return 65;
    auto eleven=[](){return uint64_t(11);};
    if(gate.CheckCapture(original,10,running,eleven)||box.active||!gate.Armed()||
       box.subs!=original_subs||gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,10))return 66;
    if(!gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,11)||gate.MatchesCapture(original))return 67;
    const auto next=gate.CaptureEpoch();
    status_reads=0;
    if(gate.CheckCapture(next,11,ending_status,eleven)||gate.Armed()||box.active)return 68;
    gate.Arm();if(!gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,20))return 69;
    const auto last=gate.CaptureEpoch();status_reads=0;
    auto transient=[&](){return ++status_reads==1?DAYTONA_BRIDGE_RUNNING:DAYTONA_BRIDGE_STARTING;};
    auto twenty_one=[](){return uint64_t(21);};
    if(gate.CheckCapture(last,20,transient,twenty_one)||!gate.Armed()||box.active||
       gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,20))return 70;
    if(!gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,21)||gate.MatchesCapture(last))return 71;
    status_reads=epoch_reads=0;
    if(gate.CheckCapture(last,20,running,ten)||status_reads||epoch_reads)return 72;
    // Final publication is revoke-only even if the session changes
    // between the two observations. A new capture must be explicit.
    const auto final_capture=gate.CaptureEpoch();const auto final_subs=box.subs;
    status_reads=epoch_reads=0;
    auto stable_final=[&](){++epoch_reads;return uint64_t(21);};
    if(!gate.ConfirmCapture(final_capture,21,running,stable_final)||
       status_reads!=4||epoch_reads!=2||box.subs!=final_subs)return 73;
    status_reads=epoch_reads=0;
    auto torn_final=[&](){return ++epoch_reads==1?uint64_t(21):uint64_t(22);};
    if(gate.ConfirmCapture(final_capture,21,running,torn_final)||box.active||
       !gate.Armed()||box.subs!=final_subs||gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,21))return 74;
    if(!gate.AdmitSession(DAYTONA_BRIDGE_RUNNING,22)||gate.MatchesCapture(final_capture))return 75;
    const auto fresh=gate.CaptureEpoch();
    status_reads=0;
    auto terminal_final=[&](){return ++status_reads==4?DAYTONA_BRIDGE_STOPPED:DAYTONA_BRIDGE_RUNNING;};
    auto twenty_two=[](){return uint64_t(22);};
    if(gate.ConfirmCapture(fresh,22,terminal_final,twenty_two)||gate.Armed()||box.active)return 76;
    return 0;
}
