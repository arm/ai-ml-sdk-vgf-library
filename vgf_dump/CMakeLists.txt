#
# SPDX-FileCopyrightText: Copyright 2022-2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
# SPDX-License-Identifier: Apache-2.0
#

include(argparse)
include(json)
include(version)

add_library(static_vgf_dump STATIC
    src/vgf_dump.cpp
)

target_include_directories(static_vgf_dump PUBLIC
    include
)
target_include_directories(static_vgf_dump PRIVATE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../src>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../utils/src>
)
target_link_libraries(static_vgf_dump PUBLIC vgf vgf-utils nlohmann_json::nlohmann_json)
target_compile_options(static_vgf_dump PRIVATE ${ML_SDK_VGF_LIB_COMPILE_OPTIONS})

add_executable(vgf_dump
    src/main.cpp
)

target_link_libraries(vgf_dump PRIVATE static_vgf_dump argparse::argparse)
target_compile_options(vgf_dump PRIVATE ${ML_SDK_VGF_LIB_COMPILE_OPTIONS})

mlsdk_generate_version_header(
    TARGET vgf_dump
    SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/version.hpp.in"
    DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/generated/version.hpp"
    DEPENDENCIES
        argparse
        nlohmann_json
)

add_executable(${VGF_NAMESPACE}::vgf_dump ALIAS vgf_dump)

install(TARGETS vgf_dump EXPORT ${VGF_PACKAGE_NAME}Config COMPONENT ${VGF_INSTALL_COMPONENT})

if(ML_SDK_VGF_LIB_BUILD_TESTS)
    add_executable(VGFScenarioTemplateTests ../test/scenario_template_tests.cpp)
    target_link_libraries(VGFScenarioTemplateTests PRIVATE GTest::gtest_main static_vgf_dump)
    target_compile_options(VGFScenarioTemplateTests PRIVATE ${ML_SDK_VGF_LIB_COMPILE_OPTIONS})
    gtest_discover_tests(VGFScenarioTemplateTests PROPERTIES LABELS VGFScenarioTemplateTests)
endif()
