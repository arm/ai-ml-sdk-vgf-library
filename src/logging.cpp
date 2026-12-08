/*
 * SPDX-FileCopyrightText: Copyright 2024-2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#include "internal_logging.hpp"

namespace mlsdk::vgflib::logging {

namespace {
LoggingCallback loggingCallback = nullptr;
void *loggingContext = nullptr;

void log(LogLevel logLevel, const std::string &message) noexcept {
    if (loggingCallback != nullptr) {
        loggingCallback(logLevel, message, loggingContext);
    }
}
} // namespace

void EnableLogging(LoggingCallback callback, void *userData) noexcept {
    loggingCallback = callback;
    loggingContext = callback != nullptr ? userData : nullptr;
}
void DisableLogging() noexcept { EnableLogging(nullptr); }

std::ostream &operator<<(std::ostream &os, const LogLevel &logLevel) {
    switch (logLevel) {
    case LogLevel::INFO:
        os << "INFO";
        break;
    case LogLevel::WARNING:
        os << "WARNING";
        break;
    case LogLevel::DEBUG:
        os << "DEBUG";
        break;
    case LogLevel::ERROR:
        os << "ERROR";
        break;
    }

    return os;
}

void info(const std::string &message) noexcept { log(LogLevel::INFO, message); }

void warning(const std::string &message) noexcept { log(LogLevel::WARNING, message); }

void debug(const std::string &message) noexcept { log(LogLevel::DEBUG, message); }

void error(const std::string &message) noexcept { log(LogLevel::ERROR, message); }

} // namespace mlsdk::vgflib::logging
