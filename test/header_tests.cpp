/*
 * SPDX-FileCopyrightText: Copyright 2023-2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#include "common.hpp"
#include "vgf/decoder.h"
#include "vgf/decoder.hpp"
#include "vgf/encoder.hpp"
#include "vgf/types.hpp"

#include "header.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstring>
#include <sstream>
#include <streambuf>
#include <string>
#include <vector>

using namespace mlsdk::vgflib;

const uint16_t pretendVulkanHeaderVersion = 123;

TEST(CppEncodeDecode, HeaderTest) {
    std::stringstream buffer;

    std::unique_ptr<Encoder> encoder = CreateEncoder(pretendVulkanHeaderVersion);
    encoder->Finish();
    ASSERT_TRUE(encoder->WriteTo(buffer));

    std::string vgfData = buffer.str();
    ASSERT_TRUE(vgfData.size() >= HeaderSize());

    //! [HeaderDecodingSample0 begin]
    std::unique_ptr<HeaderDecoder> decoder = CreateHeaderDecoder(vgfData.c_str(), static_cast<uint64_t>(HeaderSize()),
                                                                 static_cast<uint64_t>(vgfData.size()));
    //! [HeaderDecodingSample0 end]

    //! [HeaderDecodingSample1 begin]
    ASSERT_NE(decoder, nullptr);
    //! [HeaderDecodingSample1 end]

    ASSERT_TRUE(decoder->GetEncoderVulkanHeadersVersion() == pretendVulkanHeaderVersion);

    ASSERT_TRUE(decoder->GetMajor() == HEADER_MAJOR_VERSION_VALUE);
    ASSERT_TRUE(decoder->GetMinor() == HEADER_MINOR_VERSION_VALUE);
    ASSERT_TRUE(decoder->GetPatch() == HEADER_PATCH_VERSION_VALUE);
    FormatVersion version = decoder->GetVersion();
    ASSERT_EQ(HEADER_MAJOR_VERSION_VALUE, version.major);
    ASSERT_EQ(HEADER_MINOR_VERSION_VALUE, version.minor);
    ASSERT_EQ(HEADER_PATCH_VERSION_VALUE, version.patch);
    ASSERT_TRUE(decoder->IsLatestVersion());

    ASSERT_TRUE(decoder->GetModuleTableSize() > 0);
    ASSERT_TRUE(decoder->GetModuleTableOffset() == HEADER_HEADER_SIZE_VALUE);

    ASSERT_TRUE(decoder->GetModelSequenceTableSize() > 0);
    ASSERT_TRUE(
        decoder->GetModelSequenceTableOffset() ==
        testutils::AlignUp(HEADER_HEADER_SIZE_VALUE + decoder->GetModuleTableSize(), VGF_SECTION_ALIGNMENT_VALUE));

    ASSERT_TRUE(decoder->GetModelResourceTableSize() > 0);
    ASSERT_TRUE(decoder->GetModelResourceTableOffset() ==
                testutils::AlignUp(decoder->GetModelSequenceTableOffset() + decoder->GetModelSequenceTableSize(),
                                   VGF_SECTION_ALIGNMENT_VALUE));

    ASSERT_TRUE(decoder->GetConstantsSize() > 0);
    ASSERT_TRUE(decoder->GetConstantsOffset() ==
                testutils::AlignUp(decoder->GetModelResourceTableOffset() + decoder->GetModelResourceTableSize(),
                                   VGF_SECTION_ALIGNMENT_VALUE));
}

TEST(CppEncode, SectionPadding) {
    // These names leave four bytes of padding after each of the first two tables.
    auto encoder = CreateEncoder(pretendVulkanHeaderVersion);
    const auto module = encoder->AddModule(ModuleType::GRAPH, "m", "main");
    encoder->AddSegmentInfo(module, "s");
    encoder->Finish();

    std::ostringstream output;
    ASSERT_TRUE(encoder->WriteTo(output));
    const auto data = output.str();
    const auto header = CreateHeaderDecoder(data.data(), HeaderSize(), data.size());
    ASSERT_NE(header, nullptr);

    const auto checkPadding = [&data](uint64_t end, uint64_t next) {
        const std::string padding(4, '\0');
        ASSERT_EQ(next, end + padding.size());
        ASSERT_EQ(next, testutils::AlignUp(end, VGF_SECTION_ALIGNMENT_VALUE));
        EXPECT_EQ(data.substr(static_cast<size_t>(end), padding.size()), padding);
    };
    checkPadding(header->GetModuleTableOffset() + header->GetModuleTableSize(), header->GetModelSequenceTableOffset());
    checkPadding(header->GetModelSequenceTableOffset() + header->GetModelSequenceTableSize(),
                 header->GetModelResourceTableOffset());
    EXPECT_EQ(header->GetModelResourceTableOffset() + header->GetModelResourceTableSize(),
              header->GetConstantsOffset());
    EXPECT_EQ(header->GetConstantsOffset() + header->GetConstantsSize(), data.size());
}

TEST(CppDecode, WrongMagic) {
    std::array<char, HEADER_HEADER_SIZE_VALUE> data = {0};
    std::unique_ptr<HeaderDecoder> decoder =
        CreateHeaderDecoder(data.data(), static_cast<uint64_t>(HeaderSize()), static_cast<uint64_t>(data.size()));
    ASSERT_TRUE(nullptr == decoder);

    // Test the FourCC generator used for the magic value
    FourCCValue vgf1 = FourCC('V', 'G', 'F', '1');
    ASSERT_TRUE(vgf1.a == 'V');
    ASSERT_TRUE(vgf1.b == 'G');
    ASSERT_TRUE(vgf1.c == 'F');
    ASSERT_TRUE(vgf1.d == '1');

    // Test equality operator
    ASSERT_TRUE(vgf1 == FourCC('V', 'G', 'F', '1'));
}

TEST(CppDecode, TruncatedHeaderRejected) {
    const Header header({0, 0}, {0, 0}, {0, 0}, {0, 0}, pretendVulkanHeaderVersion);
    std::vector<uint8_t> data(HeaderSize() - 1);
    std::memcpy(data.data(), &header, data.size());

    std::unique_ptr<HeaderDecoder> decoder =
        CreateHeaderDecoder(data.data(), static_cast<uint64_t>(HeaderSize()), static_cast<uint64_t>(data.size()));
    ASSERT_TRUE(nullptr == decoder);
}

TEST(CppDecode, MisalignedCurrentFormatSectionRejected) {
    constexpr uint64_t MISSALIGNED_OFFSET = HEADER_HEADER_SIZE_VALUE + 4;
    const Header header({MISSALIGNED_OFFSET, 0}, {0, 0}, {0, 0}, {0, 0}, pretendVulkanHeaderVersion);
    std::vector<uint8_t> data(MISSALIGNED_OFFSET);
    std::memcpy(data.data(), &header, sizeof(Header));

    const auto decoder =
        CreateHeaderDecoder(data.data(), static_cast<uint64_t>(HeaderSize()), static_cast<uint64_t>(data.size()));
    ASSERT_EQ(nullptr, decoder);
}

TEST(CppDecode, MisalignedLegacyFormatSectionAccepted) {
    constexpr uint64_t MISSALIGNED_OFFSET = HEADER_HEADER_SIZE_VALUE + 4;
    const Header header({MISSALIGNED_OFFSET, 0}, {0, 0}, {0, 0}, {0, 0}, pretendVulkanHeaderVersion);
    std::vector<uint8_t> data(MISSALIGNED_OFFSET);
    std::memcpy(data.data(), &header, sizeof(Header));
    constexpr FormatVersion LEGACY_VERSION{0, 4, 2};
    std::memcpy(data.data() + HEADER_VERSION_OFFSET, &LEGACY_VERSION, sizeof(LEGACY_VERSION));

    const auto decoder =
        CreateHeaderDecoder(data.data(), static_cast<uint64_t>(HeaderSize()), static_cast<uint64_t>(data.size()));
    ASSERT_NE(nullptr, decoder);
}

TEST(CppEncode, FailToWrite) {
    logging::utils::Logger logger;
    std::stringbuf roBuf("", std::ios_base::in); // read-only stream
    std::ostream roStream(&roBuf);

    std::unique_ptr<Encoder> encoder = CreateEncoder(pretendVulkanHeaderVersion);
    encoder->Finish();
    EXPECT_FALSE(encoder->WriteTo(roStream));
    EXPECT_TRUE(logger.contains({"Failed to write header section"}));
}

TEST(CppEncode, ShortPaddingWrite) {
    class ShortWriteBuffer : public std::streambuf {
        std::streamsize xsputn(const char *, std::streamsize size) override {
            // Only padding is shorter than the alignment in this model.
            return size > 0 && size < static_cast<std::streamsize>(VGF_SECTION_ALIGNMENT_VALUE) ? size - 1 : size;
        }
    } buffer;
    std::ostream output(&buffer);
    logging::utils::Logger logger;
    auto encoder = CreateEncoder(pretendVulkanHeaderVersion);
    encoder->AddModule(ModuleType::GRAPH, "m", "main");
    encoder->Finish();

    EXPECT_FALSE(encoder->WriteTo(output));
    EXPECT_TRUE(logger.contains({"Failed to write module section padding"}));
}

TEST(CDecode, HeaderTest) {
    mlsdk_encoder *encoder = mlsdk_encoder_create(pretendVulkanHeaderVersion);
    std::string data = testutils::FinishAndWriteCEncoder(encoder);
    ASSERT_TRUE(data.size() >= mlsdk_decoder_header_size());

    std::vector<uint8_t> decoderMemory;
    decoderMemory.resize(mlsdk_decoder_header_decoder_mem_reqs());
    mlsdk_decoder_header_decoder *decoder =
        mlsdk_decoder_create_header_decoder(data.c_str(), static_cast<uint64_t>(mlsdk_decoder_header_size()),
                                            static_cast<uint64_t>(data.size()), decoderMemory.data());
    ASSERT_NE(decoder, nullptr);

    mlsdk_vk_header_version vkHeaderVersion;
    mlsdk_decoder_get_encoder_vk_header_version(decoder, &vkHeaderVersion);
    ASSERT_TRUE(vkHeaderVersion == pretendVulkanHeaderVersion);

    mlsdk_decoder_vgf_version version;
    mlsdk_decoder_get_header_version(decoder, &version);
    ASSERT_TRUE(version.major == HEADER_MAJOR_VERSION_VALUE);
    ASSERT_TRUE(version.minor == HEADER_MINOR_VERSION_VALUE);
    ASSERT_TRUE(version.patch == HEADER_PATCH_VERSION_VALUE);
    ASSERT_EQ(HEADER_MAJOR_VERSION_VALUE, mlsdk_decoder_get_header_major(decoder));
    ASSERT_EQ(HEADER_MINOR_VERSION_VALUE, mlsdk_decoder_get_header_minor(decoder));
    ASSERT_EQ(HEADER_PATCH_VERSION_VALUE, mlsdk_decoder_get_header_patch(decoder));

    ASSERT_TRUE(mlsdk_decoder_is_latest_version(decoder));

    mlsdk_decoder_vgf_section_info moduleSection;
    mlsdk_decoder_get_header_section_info(decoder, mlsdk_decoder_section_modules, &moduleSection);
    ASSERT_TRUE(moduleSection.size > 0);
    ASSERT_TRUE(moduleSection.offset == HEADER_HEADER_SIZE_VALUE);

    mlsdk_decoder_vgf_section_info modelSequenceSection;
    mlsdk_decoder_get_header_section_info(decoder, mlsdk_decoder_section_model_sequence, &modelSequenceSection);
    ASSERT_TRUE(modelSequenceSection.size > 0);
    ASSERT_TRUE(modelSequenceSection.offset ==
                testutils::AlignUp(HEADER_HEADER_SIZE_VALUE + moduleSection.size, VGF_SECTION_ALIGNMENT_VALUE));

    mlsdk_decoder_vgf_section_info modelResourceSection;
    mlsdk_decoder_get_header_section_info(decoder, mlsdk_decoder_section_resources, &modelResourceSection);
    ASSERT_TRUE(modelResourceSection.size > 0);
    ASSERT_TRUE(
        modelResourceSection.offset ==
        testutils::AlignUp(modelSequenceSection.offset + modelSequenceSection.size, VGF_SECTION_ALIGNMENT_VALUE));

    mlsdk_decoder_vgf_section_info modelConstantsSection;
    mlsdk_decoder_get_header_section_info(decoder, mlsdk_decoder_section_constants, &modelConstantsSection);
    ASSERT_TRUE(modelConstantsSection.size > 0);
    ASSERT_TRUE(
        modelConstantsSection.offset ==
        testutils::AlignUp(modelResourceSection.offset + modelResourceSection.size, VGF_SECTION_ALIGNMENT_VALUE));
}

TEST(CDecode, WrongMagic) {
    std::array<char, HEADER_HEADER_SIZE_VALUE> data = {0};

    std::vector<uint8_t> decoderMemory;
    decoderMemory.resize(mlsdk_decoder_header_decoder_mem_reqs());
    const mlsdk_decoder_header_decoder *decoder =
        mlsdk_decoder_create_header_decoder(data.data(), static_cast<uint64_t>(mlsdk_decoder_header_size()),
                                            static_cast<uint64_t>(data.size()), decoderMemory.data());
    ASSERT_TRUE(nullptr == decoder);
}

TEST(CDecode, TruncatedHeaderRejected) {
    const Header header({0, 0}, {0, 0}, {0, 0}, {0, 0}, pretendVulkanHeaderVersion);
    std::vector<uint8_t> data(mlsdk_decoder_header_size() - 1);
    std::memcpy(data.data(), &header, data.size());

    std::vector<uint8_t> decoderMemory;
    decoderMemory.resize(mlsdk_decoder_header_decoder_mem_reqs());
    const mlsdk_decoder_header_decoder *decoder =
        mlsdk_decoder_create_header_decoder(data.data(), static_cast<uint64_t>(mlsdk_decoder_header_size()),
                                            static_cast<uint64_t>(data.size()), decoderMemory.data());
    ASSERT_TRUE(nullptr == decoder);
}
