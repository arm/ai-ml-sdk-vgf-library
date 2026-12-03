/*
 * SPDX-FileCopyrightText: Copyright 2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "vgf/logging.hpp"
#include <functional>

namespace mlsdk::vgfutils::logging {

using LoggingCallback = std::function<void(vgflib::logging::LogLevel, const std::string &)>;

/// Own a logging callback and register a nonthrowing bridge with VGF. Exceptions
/// from the callback drop that message; later messages are still delivered.
/// An empty callback disables logging. Copying the callback may throw; a failed
/// copy leaves the active registration unchanged.
/// Registration and logging must be externally synchronized. Do not change the
/// registration while a callback is running. Release captured state through
/// this utility's DisableLogging, or by replacing the utility callback.
void EnableLogging(const LoggingCallback &callback);

/// Disable VGF logging and destroy the utility-owned callback.
void DisableLogging() noexcept;

} // namespace mlsdk::vgfutils::logging
