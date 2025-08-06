#
# Copyright (C) 2019-2025 Rockchip Electronics Co., Ltd. All Rights Reserved.
#
# This source code is protected under international copyright law.  All rights
# reserved and protected by the copyright holders.
# This file is confidential and only available to authorized individuals with the
# permission of the copyright holders.  If you encounter this file and do not have
# permission, please contact the copyright holders and delete this file.
#
cmake_minimum_required(VERSION 2.8...3.22)

set(PRJ_VERSION 1.3.0)

if (CMAKE_VERSION VERSION_LESS 3.0)
    project(rvcam CXX C)
    set(PROJECT_VERSION ${PRJ_VERSION})
else()
    cmake_policy(SET CMP0048 NEW)
    project(rvcam VERSION ${PRJ_VERSION} LANGUAGES CXX C)
endif()

if (POLICY CMP0063) # Visibility
    cmake_policy(SET CMP0063 NEW)
endif (POLICY CMP0063)

set(CMAKE_C_LINK_EXECUTABLE ${CMAKE_CXX_LINK_EXECUTABLE})

# Windows,Darwin,Linux,Android,FreeBSD,CrayLinuxEnvironment,MSYS
message("Building ${PROJECT_NAME} on ${CMAKE_HOST_SYSTEM_NAME} for ${CMAKE_SYSTEM_NAME}")

include(CMakeDependentOption)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/build/cmake")

include(BuildOptions)
include(CompileOptions)

include(GNUInstallDirs)

find_package(Threads REQUIRED)

find_package(librga QUIET)
if (librga_FOUND)
    add_compile_options(${LIBRGA_CFLAGS})
    add_compile_options(-DRVCAM_ENABLE_RGA=1)
endif()

find_package(libdrm QUIET)
if (libdrm_FOUND)
    add_compile_options(${LIBDRM_CFLAGS})
    add_compile_options(-DRVCAM_ENABLE_DRM=1)
endif()

find_package(liberpc QUIET)
if (liberpc_FOUND)
    add_compile_options(${LIBERPC_CFLAGS})
    add_compile_options(-DRVCAM_ENABLE_ERPC=1)
endif()

find_package(tinyxml2 QUIET)
if (tinyxml2_FOUND)
    add_compile_options(${tinyxml2_CFLAGS})
    add_compile_options(-DRVCAM_ENABLE_TINYXML2=1)
endif()

include(CXXFeatureCheck)
include(GetKernelVersion)

get_kernel_version(LINUX_KERNEL_VERSION)
if (LINUX_KERNEL_VERSION VERSION_EQUAL 4.19)
    include_directories(components/kernel-headers/4_19/include)
endif()
if (LINUX_KERNEL_VERSION VERSION_EQUAL 5.10)
    include_directories(components/kernel-headers/5_10/include)
endif()
if (LINUX_KERNEL_VERSION VERSION_EQUAL 6.1)
    include_directories(components/kernel-headers/6_1/include)
endif()

if(NOT BUILD_IN_RVCAM)
    set(CMAKE_INSTALL_SYSCONFDIR "/etc" CACHE PATH "buildroot" FORCE)
endif()

add_library(rvcam SHARED IMPORTED)
set_target_properties(rvcam PROPERTIES
    IMPORTED_LOCATION ${CMAKE_SOURCE_DIR}/prebuilts/Linux/usr/lib/librvcam.so
)

add_library(rvcam_remote SHARED IMPORTED)
set_target_properties(rvcam_remote PROPERTIES
    IMPORTED_LOCATION ${CMAKE_SOURCE_DIR}/prebuilts/Linux/usr/lib/librvcam_remote.so
)

if(RVCAM_TARGET_SOC STREQUAL "rk3588")
    add_definitions(-DRK3588)
elseif(RVCAM_TARGET_SOC STREQUAL "rk3576")
    add_definitions(-DRK3576)
elseif(RVCAM_TARGET_SOC STREQUAL "rk3568")
    add_definitions(-DRK3568)
elseif(RVCAM_TARGET_SOC STREQUAL "rk3358")
    add_definitions(-DRK3358)
endif()

add_subdirectory(components)
add_subdirectory(prebuilts)
add_subdirectory(rvcam_remote)
add_subdirectory(api)
add_subdirectory(examples)
