# SPDX-License-Identifier: GPL-2.0-or-later
cmake_minimum_required(VERSION 3.20)
project(MamePcvrResearch LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_executable(scene_tap_test scene_tap_test.cpp)
add_executable(stereo_packet_test stereo_packet_test.cpp)
add_executable(daytona_live_stereo_test daytona_live_stereo_test.cpp)
add_executable(daytona_wheel_input_test daytona_wheel_input_test.cpp)
add_executable(daytona_native_calibration_test daytona_native_calibration_test.cpp)
add_executable(daytona_vr_menu_test daytona_vr_menu_test.cpp)
add_executable(daytona_native_path_test daytona_native_path_test.cpp)
add_executable(daytona_vr_settings_test daytona_vr_settings_test.cpp)
add_executable(daytona_preclip_test daytona_preclip_test.cpp)
add_executable(daytona_selected_wheel_test daytona_selected_wheel_test.cpp)
add_executable(daytona_play_test daytona_play_test.cpp)
add_executable(daytona_dinput_effect_test daytona_dinput_effect_test.cpp)
if(WIN32)
  add_executable(DaytonaPlay daytona_play.cpp)
  target_compile_definitions(DaytonaPlay PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_link_libraries(DaytonaPlay PRIVATE bcrypt user32)
  target_compile_definitions(daytona_dinput_effect_test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_link_libraries(daytona_dinput_effect_test PRIVATE dinput8 dxguid user32)
endif()
add_executable(DaytonaWheelCalibrate daytona_wheel_calibrate.cpp)
add_executable(DaytonaCameraCheck daytona_camera_check.cpp)
add_executable(DaytonaDriveCheck daytona_drive_check.cpp)
add_executable(daytona_camera_probe_test daytona_camera_probe_test.cpp)
add_executable(daytona_rig_witness_test daytona_rig_witness_test.cpp)
add_executable(daytona_drive_bus_test daytona_drive_bus_test.cpp)
add_executable(daytona_bridge_test daytona_bridge_test.cpp)
# Both CI jobs already request daytona_bridge_test. Make its Windows native
# build depend on executing the no-actuation mock; never run cross binaries.
if(WIN32 AND MSVC AND NOT CMAKE_CROSSCOMPILING)
  add_custom_target(daytona_wheel_owner_smoke
    COMMAND "$<TARGET_FILE:daytona_dinput_effect_test>"
    DEPENDS daytona_dinput_effect_test
    VERBATIM)
  add_dependencies(daytona_bridge_test daytona_wheel_owner_smoke)
endif()
add_executable(daytona_bridge_producer_test daytona_bridge_producer_test.cpp)
if(WIN32)
  target_link_libraries(daytona_live_stereo_test PRIVATE d3d11 d3dcompiler)
  target_compile_definitions(daytona_live_stereo_test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  add_executable(stereo_warp_test stereo_warp_test.cpp)
  target_link_libraries(stereo_warp_test PRIVATE d3d11 d3dcompiler)
  target_compile_definitions(stereo_warp_test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

option(DAYTONA_OPENXR "Build native Daytona OpenXR frame transaction" OFF)
if(WIN32 AND DAYTONA_OPENXR)
  include(FetchContent)
  set(BUILD_API_LAYERS OFF CACHE BOOL "" FORCE)
  set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(BUILD_CONFORMANCE_TESTS OFF CACHE BOOL "" FORCE)
  set(BUILD_ALL_EXTENSIONS OFF CACHE BOOL "" FORCE)
  set(BUILD_WITH_SYSTEM_JSONCPP OFF CACHE BOOL "" FORCE)
  # OpenXR-SDK defaults to a static loader on Windows. The standalone
  # launcher/package deliberately requires the shared runtime loader.
  set(DYNAMIC_LOADER ON CACHE BOOL "Build OpenXR shared loader" FORCE)
  FetchContent_Declare(openxr GIT_REPOSITORY https://github.com/KhronosGroup/OpenXR-SDK.git
    GIT_TAG release-1.1.65 GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(openxr)
  get_target_property(daytona_loader_type OpenXR::openxr_loader TYPE)
  if(NOT daytona_loader_type STREQUAL "SHARED_LIBRARY")
    message(FATAL_ERROR "Daytona package requires the shared OpenXR loader")
  endif()
  add_library(DaytonaVRRenderer SHARED daytona_bridge_dll.cpp)
  target_compile_definitions(DaytonaVRRenderer PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN XR_USE_PLATFORM_WIN32 XR_USE_GRAPHICS_API_D3D11)
  target_link_libraries(DaytonaVRRenderer PRIVATE OpenXR::openxr_loader d3d11 d3dcompiler dxgi user32)
  add_custom_command(TARGET DaytonaVRRenderer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:OpenXR::openxr_loader> $<TARGET_FILE_DIR:DaytonaVRRenderer>)
  add_dependencies(daytona_bridge_test DaytonaVRRenderer)
  add_executable(daytona_touch_actions_test daytona_touch_actions_test.cpp)
  target_link_libraries(daytona_touch_actions_test PRIVATE OpenXR::openxr_loader)
  add_executable(daytona_xr_resolution_test daytona_xr_resolution_test.cpp)
  target_link_libraries(daytona_xr_resolution_test PRIVATE OpenXR::headers)
  add_executable(daytona_xr_runtime_test daytona_xr_runtime_test.cpp)
  target_compile_definitions(daytona_xr_runtime_test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN XR_USE_PLATFORM_WIN32 XR_USE_GRAPHICS_API_D3D11)
  target_link_libraries(daytona_xr_runtime_test PRIVATE OpenXR::openxr_loader d3d11 d3dcompiler dxgi)
  add_custom_command(TARGET daytona_xr_runtime_test POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:OpenXR::openxr_loader> $<TARGET_FILE_DIR:daytona_xr_runtime_test>)
  add_executable(daytona_xr_frame_test daytona_xr_frame_test.cpp)
  target_compile_definitions(daytona_xr_frame_test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN XR_USE_PLATFORM_WIN32 XR_USE_GRAPHICS_API_D3D11)
  target_link_libraries(daytona_xr_frame_test PRIVATE OpenXR::openxr_loader d3d11 d3dcompiler)
  add_custom_command(TARGET daytona_xr_frame_test POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:OpenXR::openxr_loader> $<TARGET_FILE_DIR:daytona_xr_frame_test>)
endif()

# These binaries are shipped on clean PCs. The executable/DLL ABI uses
# fixed-layout C records + caller-owned buffers (daytona_bridge_abi.h); no CRT
# allocation, file handle, exception or STL object transfers ownership. Do not
# change the pinned OpenXR SDK/JsonCpp build or the MAME UCRT64 toolchain.
if(MSVC)
  set(daytona_standalone_msvc_targets DaytonaPlay DaytonaWheelCalibrate DaytonaCameraCheck DaytonaDriveCheck)
  if(TARGET DaytonaVRRenderer)
    list(APPEND daytona_standalone_msvc_targets DaytonaVRRenderer)
  endif()
  set_property(TARGET ${daytona_standalone_msvc_targets} PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# A cross-build is an additional compile/link smoke, not a substitute for
# the native MSVC run. MinGW does not infer wmain, and its default DLL
# prefix disagrees with the names the client resolves on Windows.
if(MINGW)
  foreach(helper DaytonaWheelCalibrate DaytonaCameraCheck DaytonaDriveCheck daytona_rig_witness_test)
    target_link_options(${helper} PRIVATE -municode)
  endforeach()
  if(TARGET DaytonaVRRenderer)
    set_target_properties(DaytonaVRRenderer openxr_loader PROPERTIES PREFIX "")
  endif()
endif()
