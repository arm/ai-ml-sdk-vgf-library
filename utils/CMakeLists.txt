# SPDX-FileCopyrightText: Copyright 2025-2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
# SPDX-License-Identifier: Apache-2.0
#
###############################################################################
# VGF Utilities Library
###############################################################################
add_library(vgf-utils STATIC)
target_sources(vgf-utils PRIVATE
    src/logging.cpp
    src/memory_map.cpp
    src/model_interface.cpp
    src/numpy.cpp
    src/temp_folder.cpp
    src/parse_vgf.cpp)
set_source_files_properties(src/memory_map.cpp PROPERTIES
    COMPILE_OPTIONS "${ML_SDK_VGF_LIB_NO_EXCEPTIONS_COMPILE_OPTIONS}"
    COMPILE_DEFINITIONS "${ML_SDK_VGF_LIB_NO_EXCEPTIONS_COMPILE_DEFINITIONS}")
target_include_directories(vgf-utils PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(vgf-utils PUBLIC vgf)
target_compile_options(vgf-utils PRIVATE ${ML_SDK_VGF_LIB_NO_RTTI_COMPILE_OPTION})
vgf_enable_coverage(vgf-utils)
add_library(${VGF_NAMESPACE}::vgf-utils ALIAS vgf-utils)

install(TARGETS vgf-utils EXPORT ${VGF_PACKAGE_NAME}Config COMPONENT ${VGF_INSTALL_COMPONENT})
