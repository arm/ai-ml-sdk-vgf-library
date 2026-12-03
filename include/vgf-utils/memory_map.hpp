/*
 * SPDX-FileCopyrightText: Copyright 2025-2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <cstddef>
#include <filesystem>
#include <string_view>
#include <system_error>

class MemoryMap {
  public:
    MemoryMap() noexcept = default;
    /// Map a nonempty regular file read-only. Failure preserves output.
    /// Alignment must be a nonzero power of two; no aligned copy is made.
    /// Native I/O errors are preserved; invalid/empty input reports invalid_argument.
    /// Path construction and diagnostic formatting are caller responsibilities.
    [[nodiscard]] static std::error_code open(const std::filesystem::path &filename, MemoryMap &output,
                                              size_t requiredAlignment = 1) noexcept;
    MemoryMap(const MemoryMap &) = delete;
    MemoryMap &operator=(const MemoryMap &) = delete;
    MemoryMap(MemoryMap &&other) noexcept;
    MemoryMap &operator=(MemoryMap &&other) noexcept;
    ~MemoryMap() noexcept;

    /// Borrowed bytes expire when their owner is replaced, moved from, or destroyed.
    /// Do not truncate mapped files. An empty owner has null data and zero size.
    const void *data() const noexcept { return addr_; }
    size_t size() const noexcept { return size_; }
    /// Obtain a checked byte range; failure preserves output. An empty range at
    /// size() is valid. No allocation or exception-based error reporting is used.
    [[nodiscard]] std::error_code view(size_t offset, size_t length, std::string_view &output) const noexcept;

  private:
#ifdef _WIN32
    void *hFile_{};
    void *hMap_{};
#else
    int fd_{-1};
#endif
    void *addr_{};
    size_t size_{};

    void reset() noexcept;
};
