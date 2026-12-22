# plume (UnleashedRecomp-NX's Switch patches; fnxf_xiii: the deko3d back end).
# fnxf_xiii (2026-10-29): the Switch's deko3d back end only. plume's other back ends (Vulkan, D3D12, Metal), its SDL,
# D3D12 Agility SDK and Apple options, the static NVK driver and the examples are gone with the PC build. The Vulkan
# headers stay (the renderer's code names Vulkan types in branches it never takes on the console).
cmake_minimum_required(VERSION 3.20)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)

project(plume)

set(PLUME_SWITCH_DEVKITPRO "/opt/devkitpro" CACHE PATH "devkitPro root for Switch builds")
set(PLUME_SWITCH_UAM_DIR "" CACHE PATH "uam source (fnxf_xiii: app/thirdparty/uam)")
message(STATUS "Plume - Building with backends: deko3d")
# PLUME_DEKO3D_DEBUG: the debug deko3d / drako3d library (input checks; declared again below, same default).
option(PLUME_DEKO3D_DEBUG "Link the debug deko3d library (input checks)" OFF)

# Create target (its sources below: the deko3d back end)
add_library(plume STATIC plume_vulkan.h)

# Include directories
target_include_directories(plume PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/contrib/volk
    ${CMAKE_CURRENT_SOURCE_DIR}/contrib/Vulkan-Headers/include
    ${CMAKE_CURRENT_SOURCE_DIR}/contrib/VulkanMemoryAllocator/include
)

target_compile_definitions(plume PUBLIC
    __SWITCH__
    NX
    VK_USE_PLATFORM_VI_NN
)
option(PLUME_DEKO3D_DRAKO "Switch 2: drako3d (libounce) for deko3d and uam2rt for uam (switch2/drako)" OFF)
if(PLUME_DEKO3D_DRAKO)
    # Switch 2 port: libounce's headers (the toolchain file also has them); libnx's would be the Switch 1's.
    target_include_directories(plume PUBLIC
        "${PLUME_SWITCH_DEVKITPRO}/libounce/include"
        "${PLUME_SWITCH_DEVKITPRO}/portlibs/switch2/include"
        "${PLUME_SWITCH_DEVKITPRO}/portlibs/switch/include"
    )
else()
target_include_directories(plume PUBLIC
    "${PLUME_SWITCH_DEVKITPRO}/libnx/include"
    "${PLUME_SWITCH_DEVKITPRO}/portlibs/switch/include"
)
endif()
# fnxf_xiii: no LSFG-VK; plume_lsfg_stub.cpp declines frame generation (the bridge header is next to plume's sources).
target_include_directories(plume PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
if(FF13_CRASH_TRACE)
    target_include_directories(plume PRIVATE "${REXSDK_DIR}/include")  # rex/crash_trace.h
endif()
target_sources(plume PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/plume_lsfg_stub.cpp")
target_compile_features(plume PUBLIC cxx_std_20)
# No Vulkan driver: the parent links stubs that answer "not available" (sdk/src/ui/switch_vulkan_stubs.c).
target_link_libraries(plume PUBLIC zstd z nx)

# fnxf_xiii (2026-10-17): the deko3d back end (plume_deko3d*.cpp, fnxf_xiii docs/deko3d-renderer.md): devkitPro's
# deko3d and uam (PLUME_SWITCH_UAM_DIR: fnxf_xiii vendors SwitchWakerHD's patched copy, whose CMake builds the static
# uamlib for the Switch when NX_ROOT is set).
# fnxf_xiii (2026-10-30): uam is left out of link-time optimisation (FNXF_XIII_LTO): compiled to machine code at its
# own -O2, without -fipa-pta, as in the builds without LTO. With it, Mesa's GLSL front end came out wrong (the O3 LTO
# build's pre-pass: every variant failed in the header's saturate / select, "parameter `x` must be a shader input";
# the same shaders compiled with the build without LTO). uam runs for shader compiles only, not per frame.
if(PLUME_DEKO3D_DRAKO)
    # Switch 2 port (from Murasama's MGR_DRAKO3D, Pyro1992): drako3d keeps deko3d's API (deko3d.h -> drako3d.h,
    # switch2/drako). uam's interface (uam_api.h, fnxf_xiii's) is served by uam2rt: GLSL -> glslang (the console
    # glslang of Murasama's switch2/shaderkit) -> SPIR-V -> DKSH for the Switch 2 GPU (SM 8.6).
    set(PLUME_DRAKO_DIR "" CACHE PATH "switch2/drako (deko3d.h, uam_api.h, uam2rt_api.cpp)")
    set(PLUME_DRAKO_GLSLANG_PREFIX "" CACHE PATH "glslang built for the console (lib/, include/)")
    set(PLUME_DRAKO3D_ROOT "${PLUME_SWITCH_DEVKITPRO}" CACHE PATH "where drako3d and uam2rt are installed (libounce/, portlibs/switch2/)")
    foreach(_drako_lib glslang glslang-default-resource-limits SPIRV-Tools-opt SPIRV-Tools)
        if(NOT EXISTS "${PLUME_DRAKO_GLSLANG_PREFIX}/lib/lib${_drako_lib}.a")
            message(FATAL_ERROR "PLUME_DEKO3D_DRAKO: no ${PLUME_DRAKO_GLSLANG_PREFIX}/lib/lib${_drako_lib}.a")
        endif()
    endforeach()
    if(PLUME_DEKO3D_DEBUG)
        set(_drako3d_name drako3dd)
    else()
        set(_drako3d_name drako3d)
    endif()
    # (find_library would re-root these under CMAKE_FIND_ROOT_PATH: the install root is outside devkitPro's)
    find_library(PLUME_DRAKO3D_LIB ${_drako3d_name} HINTS "${PLUME_DRAKO3D_ROOT}/libounce/lib" NO_DEFAULT_PATH
                 NO_CMAKE_FIND_ROOT_PATH REQUIRED)
    find_library(PLUME_UAM2RT_LIB uam2rt HINTS "${PLUME_DRAKO3D_ROOT}/portlibs/switch2/lib"
                 "${PLUME_DRAKO3D_ROOT}/libounce/lib" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH REQUIRED)
    add_library(plume_uam2rt STATIC "${PLUME_DRAKO_DIR}/uam2rt_api.cpp")
    target_include_directories(plume_uam2rt PRIVATE "${PLUME_DRAKO_DIR}" "${PLUME_DRAKO_GLSLANG_PREFIX}/include"
                               "${PLUME_DRAKO3D_ROOT}/portlibs/switch2/include" "${PLUME_DRAKO3D_ROOT}/libounce/include")
    target_compile_options(plume_uam2rt PRIVATE -USWITCH)
    set_target_properties(plume_uam2rt PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
    target_sources(plume PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/plume_deko3d.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/plume_deko3d_commands.cpp")
    target_compile_definitions(plume PUBLIC PLUME_DEKO3D=1 PLUME_DEKO3D_DRAKO=1)
    target_include_directories(plume BEFORE PUBLIC "${PLUME_DRAKO_DIR}" "${PLUME_DRAKO3D_ROOT}/libounce/include")
    target_link_libraries(plume PUBLIC plume_uam2rt "${PLUME_UAM2RT_LIB}"
        "${PLUME_DRAKO_GLSLANG_PREFIX}/lib/libglslang.a"
        "${PLUME_DRAKO_GLSLANG_PREFIX}/lib/libglslang-default-resource-limits.a"
        "${PLUME_DRAKO_GLSLANG_PREFIX}/lib/libSPIRV-Tools-opt.a"
        "${PLUME_DRAKO_GLSLANG_PREFIX}/lib/libSPIRV-Tools.a"
        "${PLUME_DRAKO3D_LIB}" nx)
    message(STATUS "plume: deko3d back end on drako3d (${PLUME_DRAKO3D_LIB}), uam2rt (${PLUME_UAM2RT_LIB})")
    return()
endif()

if(NOT EXISTS "${PLUME_SWITCH_UAM_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "plume's deko3d back end needs PLUME_SWITCH_UAM_DIR (uam's source): ${PLUME_SWITCH_UAM_DIR}")
endif()
if(NOT TARGET uamlib)
    set(NX_ROOT "${PLUME_SWITCH_DEVKITPRO}/libnx")
    add_subdirectory("${PLUME_SWITCH_UAM_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/uam")
endif()
if(FNXF_XIII_LTO)
    target_compile_options(uamlib PRIVATE $<$<COMPILE_LANGUAGE:C,CXX>:-fno-lto> $<$<COMPILE_LANGUAGE:C,CXX>:-fno-ipa-pta>)
endif()
target_sources(plume PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/plume_deko3d.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/plume_deko3d_commands.cpp")
target_compile_definitions(plume PUBLIC PLUME_DEKO3D=1)
target_include_directories(plume PRIVATE "${PLUME_SWITCH_UAM_DIR}")
# PLUME_DEKO3D_DEBUG: devkitPro's debug deko3d (libdeko3dd.a), which checks every call's input and reports through
# the device's debug callback (plume_deko3d's log): for tests, slower.
option(PLUME_DEKO3D_DEBUG "Link the debug deko3d library (input checks)" OFF)
if(PLUME_DEKO3D_DEBUG)
    set(plume_deko3d_lib "${PLUME_SWITCH_DEVKITPRO}/libnx/lib/libdeko3dd.a")
    # and guard bytes after every memory block, checked at each submission (plume_deko3d.cpp makeBlock)
    target_compile_definitions(plume PRIVATE PLUME_DEKO3D_GUARDS=1)
else()
    set(plume_deko3d_lib "${PLUME_SWITCH_DEVKITPRO}/libnx/lib/libdeko3d.a")
endif()
target_link_libraries(plume PUBLIC uamlib "${plume_deko3d_lib}" nx)
message(STATUS "plume: deko3d back end with uam from ${PLUME_SWITCH_UAM_DIR}")
