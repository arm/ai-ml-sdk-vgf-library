/*
 * SPDX-FileCopyrightText: Copyright 2025-2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "vgf/decoder.hpp"
#include "vgf/encoder.hpp"
#include <string>
#include <vector>

namespace mlsdk::vgf_updater {
std::vector<vgflib::ModuleRef> copyModules(const vgflib::ModuleTableDecoder &source, vgflib::Encoder &encoder);
void update(const std::string &inputPath, const std::string &outputPath);
} // namespace mlsdk::vgf_updater
