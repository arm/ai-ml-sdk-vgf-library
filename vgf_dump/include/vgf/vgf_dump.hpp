/*
 * SPDX-FileCopyrightText: Copyright 2023-2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <functional>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace mlsdk::vgf_dump {

void dumpSpirv(const std::string &inputFile, const std::string &outputFile, uint32_t index);
void dumpGlsl(const std::string &inputFile, const std::string &outputFile, uint32_t index);
void dumpHlsl(const std::string &inputFile, const std::string &outputFile, uint32_t index);

void dumpConstant(const std::string &inputFile, const std::string &outputFile, uint32_t index);

void dumpNumpy(const std::string &inputFile, const std::string &outputFile, uint32_t index);

/// Graph paths are relative to the output directory; stdout uses only the filename.
void dumpScenario(const std::string &inputFile, const std::string &outputFile, bool addBoundaries,
                  bool noPlaceholders = false);

/// Override the graph path base directory; an empty value uses the output directory.
void dumpScenario(const std::string &inputFile, const std::string &outputFile, bool addBoundaries, bool noPlaceholders,
                  const std::string &scenarioBaseDir);

void dumpFile(const std::string &inputFile, const std::string &outputFile);

void getSpirv(const std::string &inputFile, uint32_t index,
              const std::function<void(const uint32_t *, size_t)> &callback);
void getGlsl(const std::string &inputFile, uint32_t index, const std::function<void(const char *, size_t)> &callback);
void getHlsl(const std::string &inputFile, uint32_t index, const std::function<void(const char *, size_t)> &callback);

void getConstant(const std::string &inputFile, uint32_t index,
                 const std::function<void(const uint8_t *, size_t)> &callback);

nlohmann::json getScenario(const std::string &inputFile, bool addBoundaries, bool noPlaceholders = false);

/// An empty scenarioBaseDir preserves the filename-only graph path.
nlohmann::json getScenario(const std::string &inputFile, bool addBoundaries, bool noPlaceholders,
                           const std::string &scenarioBaseDir);

nlohmann::json getFile(const std::string &inputFile);

} // namespace mlsdk::vgf_dump
