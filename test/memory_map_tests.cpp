/*
 * SPDX-FileCopyrightText: Copyright 2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#include "vgf-utils/memory_map.hpp"
#include "vgf-utils/temp_folder.hpp"

#include <gtest/gtest.h>

#include <cstring>
#include <fstream>
#include <limits>
#include <vector>

namespace {

std::filesystem::path writeFile(const TempFolder &tempFolder, const std::vector<uint8_t> &data) {
    const auto path = tempFolder.relative("mapped.bin");
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char *>(data.data()), static_cast<std::streamsize>(data.size()));
    return path;
}

} // namespace

TEST(MemoryMap, PreservesMappedFileContents) {
    const TempFolder tempFolder("memory_map");
    const std::vector<uint8_t> expectedData{0x10, 0x20, 0x30};
    const auto path = writeFile(tempFolder, expectedData);

    MemoryMap mapped;
    ASSERT_FALSE(MemoryMap::open(path, mapped));

    EXPECT_EQ(mapped.size(), expectedData.size());
    EXPECT_EQ(std::memcmp(mapped.data(), expectedData.data(), expectedData.size()), 0);
    std::string_view bytes;
    ASSERT_FALSE(mapped.view(0, mapped.size(), bytes));
    EXPECT_EQ(bytes.data(), mapped.data());
    EXPECT_EQ(bytes.size(), expectedData.size());
    EXPECT_EQ(mapped.view(1, std::numeric_limits<size_t>::max(), bytes), std::errc::result_out_of_range);
    EXPECT_EQ(bytes.size(), expectedData.size());
}

TEST(MemoryMap, AllowsConcurrentReadMappings) {
    const TempFolder tempFolder("memory_map");
    const std::vector<uint8_t> expectedData{0x10, 0x20, 0x30};
    const auto path = writeFile(tempFolder, expectedData);

    MemoryMap first;
    ASSERT_FALSE(MemoryMap::open(path, first));
    MemoryMap second;
    ASSERT_FALSE(MemoryMap::open(path, second));

    EXPECT_EQ(first.size(), expectedData.size());
    EXPECT_EQ(second.size(), expectedData.size());
    EXPECT_EQ(std::memcmp(first.data(), expectedData.data(), expectedData.size()), 0);
    EXPECT_EQ(std::memcmp(second.data(), expectedData.data(), expectedData.size()), 0);
}

TEST(MemoryMap, AcceptsSatisfiedRequiredAlignment) {
    const TempFolder tempFolder("memory_map");
    const auto path = writeFile(tempFolder, {0x01});

    MemoryMap mapped;
    ASSERT_FALSE(MemoryMap::open(path, mapped, 1));

    EXPECT_EQ(mapped.size(), 1);
}

TEST(MemoryMap, RejectsInvalidRequiredAlignment) {
    const TempFolder tempFolder("memory_map");
    const auto path = writeFile(tempFolder, {0x01});

    MemoryMap mapped;
    EXPECT_EQ(MemoryMap::open(path, mapped, 0), std::errc::invalid_argument);
    EXPECT_EQ(MemoryMap::open(path, mapped, 3), std::errc::invalid_argument);
}

TEST(MemoryMap, RejectsRequiredAlignmentNotMetByMapping) {
    const TempFolder tempFolder("memory_map");
    const auto path = writeFile(tempFolder, {0x01});
    constexpr size_t UNSUPPORTED_ALIGNMENT = size_t{1} << (std::numeric_limits<size_t>::digits - 1);

    MemoryMap mapped;
    EXPECT_EQ(MemoryMap::open(path, mapped, UNSUPPORTED_ALIGNMENT), std::errc::invalid_argument);
}
