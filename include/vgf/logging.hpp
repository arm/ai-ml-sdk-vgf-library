/*
 * SPDX-FileCopyrightText: Copyright 2024-2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <ostream>
#include <string>

namespace mlsdk::vgflib::logging {

/**
 * \defgroup VGFLoggingAPI Logging API
 * @{
 */

/// \brief Enum for the log levels
enum class LogLevel {
    INFO,
    WARNING,
    DEBUG,
    ERROR,
};

/// \brief Type definition for the logging callback
///
/// \param logLevel Log level of the message
/// \param message Message borrowed for the duration of the callback
/// \param userData Caller-owned context supplied to EnableLogging
using LoggingCallback = void (*)(LogLevel logLevel, const std::string &message, void *userData) noexcept;

/// \brief Support LogLevel in std::ostream output operator
///
/// \param os Reference to the std::ostream instance
/// \param logLevel Log level
/// \returns Reference to the std::ostream instance
std::ostream &operator<<(std::ostream &os, const LogLevel &logLevel);

/// \brief Enables logging functionality
///
/// \param callback Nonthrowing callback, or nullptr to disable logging
/// \param userData Borrowed context; must outlive registration and active callbacks
/// Registration and logging must be externally synchronized. Do not change the
/// registration while a callback is running. Callback exceptions are contract
/// violations and terminate the process; use the vgf-utils adapter for callbacks
/// that may throw.
void EnableLogging(LoggingCallback callback, void *userData = nullptr) noexcept;

/// \brief Disables logging functionality
void DisableLogging() noexcept;

/**@}*/
} // namespace mlsdk::vgflib::logging
