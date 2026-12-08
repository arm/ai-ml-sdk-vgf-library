/*
 * SPDX-FileCopyrightText: Copyright 2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#include "vgf-utils/logging.hpp"

namespace mlsdk::vgfutils::logging {
namespace {
LoggingCallback loggingCallback;

void dispatch(vgflib::logging::LogLevel level, const std::string &message, void *) noexcept {
    try {
        loggingCallback(level, message);
    } catch (...) {
        // Suppress handler exceptions so logging cannot interrupt VGF operations.
        // Keep the handler registered for subsequent messages.
        return;
    }
}
} // namespace

void EnableLogging(const LoggingCallback &callback) {
    LoggingCallback replacement(callback);
    vgflib::logging::DisableLogging();
    loggingCallback.swap(replacement);
    vgflib::logging::EnableLogging(loggingCallback ? dispatch : nullptr);
}

void DisableLogging() noexcept {
    vgflib::logging::DisableLogging();
    loggingCallback = nullptr;
}

} // namespace mlsdk::vgfutils::logging
