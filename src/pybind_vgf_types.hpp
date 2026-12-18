/*
 * SPDX-FileCopyrightText: Copyright 2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "vgf/decoder.hpp"
#include "vgf/encoder.hpp"

#include <pybind11/pybind11.h>
#include <typeinfo>

namespace mlsdk::vgflib {

// The factories return interface pointers to implementations built without RTTI.
// Use the registered interface type when converting these pointers to Python.
struct PythonInterfaceTypeHook {
    static const void *get(const void *object, const std::type_info *&derivedType) noexcept {
        derivedType = nullptr;
        return object;
    }
};

} // namespace mlsdk::vgflib

namespace pybind11 {

template <> struct polymorphic_type_hook<mlsdk::vgflib::Encoder> : mlsdk::vgflib::PythonInterfaceTypeHook {};
template <> struct polymorphic_type_hook<mlsdk::vgflib::HeaderDecoder> : mlsdk::vgflib::PythonInterfaceTypeHook {};
template <> struct polymorphic_type_hook<mlsdk::vgflib::ModuleTableDecoder> : mlsdk::vgflib::PythonInterfaceTypeHook {};
template <>
struct polymorphic_type_hook<mlsdk::vgflib::ModelResourceTableDecoder> : mlsdk::vgflib::PythonInterfaceTypeHook {};
template <>
struct polymorphic_type_hook<mlsdk::vgflib::ModelSequenceTableDecoder> : mlsdk::vgflib::PythonInterfaceTypeHook {};
template <> struct polymorphic_type_hook<mlsdk::vgflib::ConstantDecoder> : mlsdk::vgflib::PythonInterfaceTypeHook {};

} // namespace pybind11
