/*
 * SPDX-FileCopyrightText: Copyright 2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "vgf-utils/memory_map.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <system_error>

namespace mlsdk::vgfutils::detail {

// Private adapter for utilities/tools that still report failures through
// exceptions. Keep it out of the decoder and nonthrowing MemoryMap implementation;
// exception-free callers use MemoryMap::view() directly.
inline const void *mappedRangeOrThrow(const MemoryMap &mapping, std::size_t offset, std::size_t length) {
    std::string_view bytes;
    if (const auto error = mapping.view(offset, length, bytes)) {
        throw std::system_error(error, "Mapped file range is out of bounds: offset " + std::to_string(offset) +
                                           ", length " + std::to_string(length) + ", mapped size " +
                                           std::to_string(mapping.size()));
    }
    return bytes.data();
}

} // namespace mlsdk::vgfutils::detail
