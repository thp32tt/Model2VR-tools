/* SPDX-License-Identifier: GPL-2.0-or-later
 * DaytonaVR local process ABI v1. No STL, allocator or borrowed lifetime crosses
 * the boundary. All pointers are caller-owned and valid only until return.
 * This is NOT the private Port0r ABI. Windows x64 only for DLL transport.
 */
#ifndef DAYTONA_BRIDGE_ABI_H
#define DAYTONA_BRIDGE_ABI_H
#include <stdint.h>
#define DAYTONA_BRIDGE_VERSION 1u
#ifdef _WIN32
#define DAYTONA_BRIDGE_CALL __cdecl
#else
#define DAYTONA_BRIDGE_CALL
#endif
#ifdef __cplusplus
extern "C" {
#endif
typedef struct DaytonaBridgeProfile {
    uint32_t size,version;
    int32_t window,viewport[4],center[2];
    float focus[2];
    int32_t axes[3];
    double units_per_m,near_m,far_m;
} DaytonaBridgeProfile;
/* Additive calibrated start. The original profile/frame ABI v1 is unchanged.
 * Origin is an explicitly measured point in source coordinates AFTER inverse
 * focus and BEFORE signed axis mapping or conversion to metres. */
#define DAYTONA_BRIDGE_CALIBRATION_VERSION 1u
typedef struct DaytonaBridgeCalibration {
    uint32_t size,version;
    DaytonaBridgeProfile base;
    double origin_source[3];
} DaytonaBridgeCalibration;
typedef struct DaytonaBridgePolygon {
    int32_t bucket,window,lod;
    uint32_t luma,corners,texture[4];
    int32_t viewport[4],center[2];
    uint32_t kind;
    float focus[2],matrix[12],vertices[8][5];
} DaytonaBridgePolygon;
typedef struct DaytonaBridgeFrame {
    uint32_t size,version;
    uint64_t frame;
    int32_t crtc[2],clip[4];
    uint32_t polygon_count,material_bytes,plane_bytes,reserved;
    const DaytonaBridgePolygon* polygons;
    const uint8_t* material;
    const uint8_t* background;
    const uint8_t* foreground;
} DaytonaBridgeFrame;
typedef int (DAYTONA_BRIDGE_CALL *DaytonaBridgeStart)(const DaytonaBridgeProfile*);
typedef int (DAYTONA_BRIDGE_CALL *DaytonaBridgeStartCalibrated)(const DaytonaBridgeCalibration*);
/* Explicit settings-only session, no camera, game scene or force admission. */
typedef int (DAYTONA_BRIDGE_CALL *DaytonaBridgeStartMenuOnly)(void);
typedef int (DAYTONA_BRIDGE_CALL *DaytonaBridgePublish)(const DaytonaBridgeFrame*);
typedef void (DAYTONA_BRIDGE_CALL *DaytonaBridgeStop)(void);
/* Terminal non-joining cancellation from the synchronous frontend owner.
 * Stop remains required before DLL unload or a subsequent Start. */
typedef void (DAYTONA_BRIDGE_CALL *DaytonaBridgeRequestStop)(void);
typedef int (DAYTONA_BRIDGE_CALL *DaytonaBridgeStatus)(void);
/* Additive lifecycle export. Exact packaged client/renderer pairing is
 * required; v1 profile/frame layout and status numbers are unchanged. */
typedef void (DAYTONA_BRIDGE_CALL *DaytonaBridgeInvalidate)(void);
/* Additive session-bound publication. The token is an opaque DLL mailbox
 * epoch, not an emulated frame number. Zero never admits a frame. */
typedef uint64_t (DAYTONA_BRIDGE_CALL *DaytonaBridgeSceneEpoch)(void);
typedef int (DAYTONA_BRIDGE_CALL *DaytonaBridgePublishEpoch)(const DaytonaBridgeFrame*,uint64_t);
/* Deadline is an absolute Windows QueryPerformanceCounter tick in this
 * process, not a C++ steady_clock epoch or a renewed relative timeout. */
typedef int (DAYTONA_BRIDGE_CALL *DaytonaBridgePublishDeadline)(const DaytonaBridgeFrame*,uint64_t,uint64_t);
/* Additive read-only selected-input observation. No motor or device handle,
 * no cross-module C++ objects. Gear is the last committed emulation read. The caller
 * initializes size/version; the EXE fills one complete value synchronously.
 * The worker never retains an output pointer. A zero return discards it. */
#define DAYTONA_BRIDGE_WHEEL_VERSION 3u
#define DAYTONA_WHEEL_MAX_FRESH_NS 250000000u
enum {
    DAYTONA_WHEEL_UNOBSERVED=0, DAYTONA_WHEEL_NATIVE=1,
    DAYTONA_WHEEL_WAITING=2, DAYTONA_WHEEL_LIVE=3,
    DAYTONA_WHEEL_INVALID=4, DAYTONA_WHEEL_LOST=5,
    DAYTONA_WHEEL_PAUSED=6, DAYTONA_WHEEL_PROVIDER_CLOSED=7,
    DAYTONA_WHEEL_RESET=8, DAYTONA_WHEEL_FINISHED=9,
    DAYTONA_WHEEL_SAMPLE_EXPIRED=10, DAYTONA_WHEEL_GEAR_EXPIRED=11,
    DAYTONA_WHEEL_POLL_REJECTED=12, DAYTONA_WHEEL_CAPABILITY_CHANGED=13,
    DAYTONA_WHEEL_MAPPING_REJECTED=14, DAYTONA_WHEEL_REARM=15,
    DAYTONA_WHEEL_JOURNAL_OVERFLOW=16,
    /* Actual native main-board reads, not DirectInput/device admission. */
    DAYTONA_WHEEL_NATIVE_ADC=17, DAYTONA_WHEEL_CALIBRATED_ADC=18,
    DAYTONA_WHEEL_NATIVE_CAL_INVALID=19, DAYTONA_WHEEL_SELECTED_ADC=20, DAYTONA_WHEEL_SELECTED_GEAR=21
};
typedef struct DaytonaBridgeWheelTelemetry {
    uint32_t size,version,state,rearm_mask,steering,gas,brake;
    /* Remaining ADC or native calibration-rejection evidence lifetime. */
    uint32_t fresh_for_ns;
    /* 0 unknown, 1 neutral, 2..5 first..fourth; independent remaining life.
     * Native states may report a committed gear independently of ADC. */
    uint32_t gear_latch,gear_fresh_for_ns;
} DaytonaBridgeWheelTelemetry;
typedef int (DAYTONA_BRIDGE_CALL *DaytonaBridgeWheelRead)(DaytonaBridgeWheelTelemetry*);
typedef int (DAYTONA_BRIDGE_CALL *DaytonaBridgeSetWheelReader)(DaytonaBridgeWheelRead);
/* STARTING is a nonterminal wait for XR readiness, including between sessions.
 * RUNNING alone permits live scene publication; MENU_ONLY never does.
 * STOPPED and ERROR disarm capture. Existing values are unchanged. */
enum { DAYTONA_BRIDGE_STOPPED=0, DAYTONA_BRIDGE_STARTING=1, DAYTONA_BRIDGE_RUNNING=2,
       DAYTONA_BRIDGE_MENU_ONLY=3, DAYTONA_BRIDGE_ERROR=-1 };
#ifdef __cplusplus
}
static_assert(sizeof(DaytonaBridgeWheelTelemetry)==40);
static_assert(sizeof(DaytonaBridgeProfile)==80);
static_assert(sizeof(DaytonaBridgeCalibration)==112);
static_assert(sizeof(DaytonaBridgePolygon)==280);
#if INTPTR_MAX==INT64_MAX
static_assert(sizeof(DaytonaBridgeFrame)==88);
#endif
#endif
#endif
