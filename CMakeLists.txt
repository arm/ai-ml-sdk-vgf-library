#
# SPDX-FileCopyrightText: Copyright 2023-2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
# SPDX-License-Identifier: Apache-2.0
#
cmake_minimum_required(VERSION 3.31)
project(VGF
    DESCRIPTION "VGF Library"
    LANGUAGES CXX C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE TRUE)

set(VGF_PACKAGE_NAME ${PROJECT_NAME})
set(VGF_NAMESPACE ${PROJECT_NAME})
set(VGF_INSTALL_COMPONENT "vgf-lib")
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    set(VGF_INSTALL_COMPONENT mlsdk_wheel)
endif()
if(NOT (CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR) AND ML_SDK_GENERATE_CPACK)
    set(VGF_PACKAGE_NAME "ai_ml_sdk_for_vulkan")
else()
    set(CPACK_PACKAGE_NAME "ai_ml_sdk_vgf_library")
endif()

set_property(GLOBAL PROPERTY USE_FOLDERS ON)
if(DEFINED ANDROID_PLATFORM)
    message(WARNING "Cross-compiling for Android is currently an experimental feature.")
endif()
# Compile defines
add_compile_definitions(
    "$<$<NOT:$<CONFIG:DEBUG>>:NDEBUG>")

#########################################################################################

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}/cmake")

if(NOT DEFINED CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE)
    if(DEFINED CMAKE_INTERPROCEDURAL_OPTIMIZATION)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE "${CMAKE_INTERPROCEDURAL_OPTIMIZATION}")
    elseif(NOT ML_SDK_VGF_LIB_ENABLE_COVERAGE)
        include(CheckIPOSupported)
        check_ipo_supported(RESULT CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE LANGUAGES C CXX)
    endif()
endif()

include(flatbuffers)

set(VGF_API_VERSION_MAJOR 0)
set(VGF_API_VERSION_MINOR 0)
set(VGF_API_VERSION_PATCH 0)
set(VGF_API_VERSION_STRING "unknown")

if(DEFINED ML_SDK_PACKAGE_VERSION AND NOT "${ML_SDK_PACKAGE_VERSION}" STREQUAL "")
    if(NOT "${ML_SDK_PACKAGE_VERSION}" MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)")
        message(FATAL_ERROR "ML_SDK_PACKAGE_VERSION must start with major.minor.patch, got '${ML_SDK_PACKAGE_VERSION}'")
    endif()

    set(VGF_API_VERSION_MAJOR ${CMAKE_MATCH_1})
    set(VGF_API_VERSION_MINOR ${CMAKE_MATCH_2})
    set(VGF_API_VERSION_PATCH ${CMAKE_MATCH_3})
    set(VGF_API_VERSION_STRING "${ML_SDK_PACKAGE_VERSION}")
endif()

set(VGF_GENERATED_INCLUDE_DIR "${PROJECT_BINARY_DIR}/include")
configure_file(
    "${CMAKE_CURRENT_LIST_DIR}/cmake/version.h.in"
    "${VGF_GENERATED_INCLUDE_DIR}/vgf/version.h"
    @ONLY)

#########################################################################################
# Options
option(ML_SDK_VGF_LIB_BUILD_PYLIB "Build VGF Python Lib" OFF)
option(ML_SDK_VGF_LIB_BUILD_TESTS "Build Format unit tests" OFF)
option(ML_SDK_VGF_LIB_BUILD_TOOLS "Build VGF tools" ON)
option(ML_SDK_VGF_LIB_BUILD_SHARED "Build VGF as a shared library" OFF)
option(ML_SDK_VGF_LIB_ENABLE_COVERAGE "Enable GCC code coverage instrumentation" OFF)
option(ML_SDK_VGF_LIB_ENABLE_FUZZER  "Enable vgf_fuzzer, it requires clang/LLVM libFuzzer." OFF)

if(MSVC)
    set(ML_SDK_VGF_LIB_NO_RTTI_COMPILE_OPTION /GR-)
    # Clear any exception modes enabled by the Windows build flags.
    set(ML_SDK_VGF_LIB_NO_EXCEPTIONS_COMPILE_OPTIONS /EHa- /EHs-c-)
    set(ML_SDK_VGF_LIB_NO_EXCEPTIONS_COMPILE_DEFINITIONS _HAS_EXCEPTIONS=0)
else()
    set(ML_SDK_VGF_LIB_NO_RTTI_COMPILE_OPTION -fno-rtti)
    set(ML_SDK_VGF_LIB_NO_EXCEPTIONS_COMPILE_OPTIONS -fno-exceptions)
    set(ML_SDK_VGF_LIB_NO_EXCEPTIONS_COMPILE_DEFINITIONS "")
endif()

if(ML_SDK_VGF_LIB_ENABLE_COVERAGE)
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        message(FATAL_ERROR "ML_SDK_VGF_LIB_ENABLE_COVERAGE requires GCC")
    endif()
    if(CMAKE_CROSSCOMPILING)
        message(FATAL_ERROR "ML_SDK_VGF_LIB_ENABLE_COVERAGE is only supported for native builds")
    endif()

    add_library(vgf_coverage_options INTERFACE)
    target_compile_options(vgf_coverage_options INTERFACE --coverage -O0 -g)
    target_link_options(vgf_coverage_options INTERFACE --coverage)
endif()

function(vgf_enable_coverage target_name)
    if(NOT ML_SDK_VGF_LIB_ENABLE_COVERAGE)
        return()
    endif()

    target_link_libraries(${target_name} PRIVATE $<BUILD_INTERFACE:vgf_coverage_options>)
endfunction()

if(ANDROID)
    add_link_options(
        "-Wl,-z,max-page-size=16384"
        "-Wl,-z,common-page-size=16384"
    )
endif()

add_subdirectory(schema)
add_subdirectory(utils)
add_subdirectory(src)

# Installed archives must also link into applications built without LTO.
if(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE)
    set_property(TARGET vgf vgf-utils PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)
endif()

add_subdirectory(samples)

if(ML_SDK_VGF_LIB_BUILD_TESTS)
    include(CTest)
    include(gtest)
    add_subdirectory(test)
endif()

if(ML_SDK_VGF_LIB_BUILD_TOOLS)
    add_subdirectory(vgf_dump)
    add_subdirectory(vgf_updater)
    add_subdirectory(vgf_fuzzer)
endif()

###############################################################################
# Packaging
###############################################################################

if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
    include(cmake/package.cmake)
    mlsdk_package(PACKAGE_NAME ${VGF_PACKAGE_NAME}
        NAMESPACE ${VGF_NAMESPACE}
        LICENSES "${CMAKE_CURRENT_LIST_DIR}/LICENSES/Apache-2.0.txt")
endif()
unset(ANDROID_PLATFORM CACHE)
