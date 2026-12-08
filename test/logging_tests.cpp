/*
 * SPDX-FileCopyrightText: Copyright 2024-2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#include "vgf-utils/logging.hpp"
#include "vgf/decoder.hpp"
#include "vgf/logging.h"

#include "internal_logging.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace mlsdk::vgflib::logging;

using LogEntry = std::pair<LogLevel, std::string>;
using LogEntryC = std::pair<mlsdk_logging_log_level, std::string>;

TEST(CppLogging, EnableDisable) {
    std::vector<LogEntry> entries;
    auto callback = [](LogLevel logLevel, const std::string &message, void *userData) noexcept {
        static_cast<std::vector<LogEntry> *>(userData)->emplace_back(logLevel, message);
    };

    EnableLogging(callback, &entries);
    info("Info message");
    debug("Debug message");
    warning("Warning message");
    error("Error message");

    DisableLogging();
    info("Another test message");
    EnableLogging(callback, &entries);
    EnableLogging(nullptr);
    info("Disabled through null callback");

    std::vector<LogEntry> expected = {{LogLevel::INFO, "Info message"},
                                      {LogLevel::DEBUG, "Debug message"},
                                      {LogLevel::WARNING, "Warning message"},
                                      {LogLevel::ERROR, "Error message"}};
    ASSERT_TRUE(std::equal(entries.begin(), entries.end(), expected.begin(), expected.end()));
}

TEST(CppLogging, StringConversion) {
    auto asStr = [](LogLevel logLevel) {
        std::stringstream output;
        output << logLevel;
        return output.str();
    };

    ASSERT_TRUE(asStr(LogLevel::INFO) == "INFO");
    ASSERT_TRUE(asStr(LogLevel::DEBUG) == "DEBUG");
    ASSERT_TRUE(asStr(LogLevel::WARNING) == "WARNING");
    ASSERT_TRUE(asStr(LogLevel::ERROR) == "ERROR");
}

TEST(CLogging, EnableDisable) {
    // The C callback has no context argument; keep its collector local to this test and thread.
    thread_local std::vector<LogEntryC> entries;
    entries.clear();
    auto callback = [](mlsdk_logging_log_level logLevel, const char *message) noexcept {
        entries.emplace_back(logLevel, message);
    };
    mlsdk_logging_enable(callback);
    info("Info message");
    debug("Debug message");
    warning("Warning message");
    error("Error message");

    mlsdk_logging_disable();
    info("Another test message");
    mlsdk_logging_enable(callback);
    mlsdk_logging_enable(nullptr);
    info("Disabled through null callback");

    std::vector<LogEntryC> expected = {{mlsdk_logging_log_level_info, "Info message"},
                                       {mlsdk_logging_log_level_debug, "Debug message"},
                                       {mlsdk_logging_log_level_warning, "Warning message"},
                                       {mlsdk_logging_log_level_error, "Error message"}};
    ASSERT_TRUE(std::equal(entries.begin(), entries.end(), expected.begin(), expected.end()));
}

TEST(LoggingAdapter, HandlesExceptionAndContinuesLogging) {
    size_t calls = 0;
    std::string lastMessage;
    mlsdk::vgfutils::logging::EnableLogging([&](LogLevel, const std::string &message) {
        if (++calls == 1) {
            throw std::runtime_error("logger failed");
        }
        lastMessage = message;
    });
    info("dropped");
    info("delivered");
    mlsdk::vgfutils::logging::DisableLogging();
    info("disabled");
    EXPECT_EQ(calls, 2U);
    EXPECT_EQ(lastMessage, "delivered");
}

TEST(LoggingAdapter, ThrowingCallbackPreservesDecodeFailure) {
    size_t calls = 0;
    mlsdk::vgfutils::logging::EnableLogging([&](LogLevel, const std::string &) {
        ++calls;
        throw std::runtime_error("logger failed");
    });
    const char malformed = 0;
    EXPECT_NO_THROW(EXPECT_EQ(mlsdk::vgflib::CreateConstantDecoder(&malformed, sizeof(malformed)), nullptr));
    mlsdk::vgfutils::logging::DisableLogging();
    EXPECT_GT(calls, 0U);
}
