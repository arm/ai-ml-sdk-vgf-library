/*
 * SPDX-FileCopyrightText: Copyright 2025-2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
 * SPDX-License-Identifier: Apache-2.0
 */
#include "vgf-utils/memory_map.hpp"

#ifdef _WIN32
#    ifndef NOMINMAX
#        define NOMINMAX
#    endif
#    include <windows.h>
#else
#    include <fcntl.h>
#    include <sys/mman.h>
#    include <sys/stat.h>
#    include <unistd.h>
#endif

#include <cerrno>
#include <cstdint>
#include <limits>
#include <utility>

std::error_code MemoryMap::open(const std::filesystem::path &filename, MemoryMap &output,
                                size_t requiredAlignment) noexcept {
    if (filename.empty() ||
        filename.native().find(std::filesystem::path::value_type{}) != std::filesystem::path::string_type::npos ||
        requiredAlignment == 0 || (requiredAlignment & (requiredAlignment - 1)) != 0) {
        return std::make_error_code(std::errc::invalid_argument);
    }

    MemoryMap candidate;
#ifdef _WIN32
    const HANDLE file = CreateFileW(filename.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return {static_cast<int>(GetLastError()), std::system_category()};
    }
    candidate.hFile_ = file;
    SetLastError(NO_ERROR);
    const auto fileType = GetFileType(file);
    if (fileType == FILE_TYPE_UNKNOWN && GetLastError() != NO_ERROR) {
        return {static_cast<int>(GetLastError()), std::system_category()};
    }
    if (fileType != FILE_TYPE_DISK) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    LARGE_INTEGER fileSize;
    if (!GetFileSizeEx(file, &fileSize)) {
        return {static_cast<int>(GetLastError()), std::system_category()};
    }
    if (fileSize.QuadPart < 0 || static_cast<std::uintmax_t>(fileSize.QuadPart) > std::numeric_limits<size_t>::max()) {
        return std::make_error_code(std::errc::value_too_large);
    }
    const auto mappedSize = static_cast<size_t>(fileSize.QuadPart);
    if (mappedSize == 0) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    const HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (mapping == nullptr) {
        return {static_cast<int>(GetLastError()), std::system_category()};
    }
    candidate.hMap_ = mapping;
    void *address = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
    if (address == nullptr) {
        return {static_cast<int>(GetLastError()), std::system_category()};
    }
#else
    // O_NONBLOCK prevents opening a FIFO from blocking before its type is checked.
    candidate.fd_ = ::open(filename.c_str(), O_RDONLY | O_NONBLOCK);
    if (candidate.fd_ < 0) {
        return {errno, std::generic_category()};
    }
    struct stat metadata = {};
    if (fstat(candidate.fd_, &metadata) != 0) {
        return {errno, std::generic_category()};
    }
    if (!S_ISREG(metadata.st_mode)) {
        return std::make_error_code(S_ISDIR(metadata.st_mode) ? std::errc::is_a_directory
                                                              : std::errc::operation_not_supported);
    }
    if (metadata.st_size < 0 || static_cast<std::uintmax_t>(metadata.st_size) > std::numeric_limits<size_t>::max()) {
        return std::make_error_code(std::errc::value_too_large);
    }
    const auto mappedSize = static_cast<size_t>(metadata.st_size);
    if (mappedSize == 0) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    void *address = mmap(nullptr, mappedSize, PROT_READ, MAP_PRIVATE, candidate.fd_, 0);
    if (address == MAP_FAILED) {
        return {errno, std::generic_category()};
    }
#endif
    candidate.addr_ = address;
    candidate.size_ = mappedSize;
    if ((reinterpret_cast<std::uintptr_t>(address) & (requiredAlignment - 1)) != 0) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    output = std::move(candidate);
    return {};
}

MemoryMap::MemoryMap(MemoryMap &&other) noexcept
    :
#ifdef _WIN32
      hFile_(std::exchange(other.hFile_, nullptr)), hMap_(std::exchange(other.hMap_, nullptr)),
#else
      fd_(std::exchange(other.fd_, -1)),
#endif
      addr_(std::exchange(other.addr_, nullptr)), size_(std::exchange(other.size_, 0)) {
}

MemoryMap &MemoryMap::operator=(MemoryMap &&other) noexcept {
    if (this != &other) {
        reset();
#ifdef _WIN32
        hFile_ = std::exchange(other.hFile_, nullptr);
        hMap_ = std::exchange(other.hMap_, nullptr);
#else
        fd_ = std::exchange(other.fd_, -1);
#endif
        addr_ = std::exchange(other.addr_, nullptr);
        size_ = std::exchange(other.size_, 0);
    }
    return *this;
}

MemoryMap::~MemoryMap() noexcept { reset(); }

void MemoryMap::reset() noexcept {
#ifdef _WIN32
    if (addr_ != nullptr) {
        UnmapViewOfFile(addr_);
        addr_ = nullptr;
    }
    if (hMap_ != nullptr) {
        CloseHandle(hMap_);
        hMap_ = nullptr;
    }
    if (hFile_ != nullptr) {
        CloseHandle(hFile_);
        hFile_ = nullptr;
    }
#else
    if (size_ != 0) {
        munmap(addr_, size_);
    }
    addr_ = nullptr;
    if (fd_ >= 0) {
        close(fd_);
        fd_ = -1;
    }
#endif
    size_ = 0;
}

std::error_code MemoryMap::view(size_t offset, size_t length, std::string_view &output) const noexcept {
    if (offset > size_ || length > size_ - offset) {
        return std::make_error_code(std::errc::result_out_of_range);
    }
    output =
        addr_ == nullptr ? std::string_view{} : std::string_view(static_cast<const char *>(addr_) + offset, length);
    return {};
}
