/*
 * SPDX-FileCopyrightText: Copyright 2025-2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#include "vgf-utils/temp_folder.hpp"
#include "vgf_updater.hpp"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {
::testing::AssertionResult compareFiles(const fs::path &fileOne, const fs::path &fileTwo) {
    const auto fileOneSize = fs::file_size(fileOne);
    const auto fileTwoSize = fs::file_size(fileTwo);
    if (fileOneSize != fileTwoSize) {
        return testing::AssertionFailure()
               << fileOne << " and " << fileTwo << " are not equal as determined by different size";
    }

    std::ifstream fileOneBytes;
    std::ifstream fileTwoBytes;

    fileOneBytes.open(fileOne, std::ios::binary);
    fileTwoBytes.open(fileTwo, std::ios::binary);

    if (fileOneBytes.fail()) {
        return testing::AssertionFailure() << " Failed to open file " << fileOne;
    }

    if (fileTwoBytes.fail()) {
        return testing::AssertionFailure() << " Failed to open file " << fileTwo;
    }

    fileOneBytes.seekg(0, std::ios::beg);
    fileTwoBytes.seekg(0, std::ios::beg);

    std::vector<char> fileOneBuffer(fileOneSize);
    fileOneBytes.read(fileOneBuffer.data(), static_cast<std::streamsize>(fileOneSize));

    std::vector<char> fileTwoBuffer(fileTwoSize);
    fileTwoBytes.read(fileTwoBuffer.data(), static_cast<std::streamsize>(fileTwoSize));

    return std::equal(fileOneBuffer.begin(), fileOneBuffer.end(), fileTwoBuffer.begin())
               ? testing::AssertionSuccess()
               : testing::AssertionFailure() << "Compared files " << fileOne << " and " << fileTwo << " are different.";
}
} // namespace

class VGFUpdaterTest : public ::testing::Test {
  protected:
    const fs::path dataDirectory = TEST_DATA_DIR;
    const fs::path singleMaxpoolVgfOutdated = dataDirectory / "single_maxpool_graph_pre_v0_4_0.vgf";
    const fs::path singleMaxpoolVgfV0_5_0 = dataDirectory / "single_maxpool_graph_v0_5_0.vgf";
    const fs::path singleMaxpoolVgfLatest = dataDirectory / "single_maxpool_graph_v0_6_0.vgf";

    const fs::path simpleConv2dVgfOutdated = dataDirectory / "simple_conv2d_rescale_graph_outdated.vgf";
    const fs::path simpleConv2dVgfLatest = dataDirectory / "simple_conv2d_rescale_graph_v0_6_0.vgf";
};

TEST_F(VGFUpdaterTest, fileOfLatestVersion) {
    ASSERT_TRUE(fs::exists(singleMaxpoolVgfV0_5_0));
    ASSERT_TRUE(fs::exists(singleMaxpoolVgfLatest));

    TempFolder tempFolder("fileOfLatestVersion");
    const fs::path latestPath = tempFolder.relative("latest.vgf");
    const fs::path outputPath = tempFolder.relative("no_conversion.vgf");

    ASSERT_NO_THROW({ mlsdk::vgf_updater::update(singleMaxpoolVgfV0_5_0.string(), latestPath.string()); });
    ASSERT_TRUE(fs::exists(latestPath));
    EXPECT_TRUE(compareFiles(singleMaxpoolVgfLatest, latestPath));

    testing::internal::CaptureStdout();
    EXPECT_NO_THROW({ mlsdk::vgf_updater::update(latestPath.string(), outputPath.string()); });
    const auto out = testing::internal::GetCapturedStdout();
    EXPECT_FALSE(fs::exists(outputPath));
    EXPECT_EQ(out, "VGF file is already at the latest version: 0.6.0\n");
}

TEST_F(VGFUpdaterTest, simpleMaxpoolGraph) {

    ASSERT_TRUE(fs::exists(singleMaxpoolVgfOutdated));
    ASSERT_TRUE(fs::exists(singleMaxpoolVgfLatest));

    TempFolder tempFolder("simpleMaxpoolGraph");
    const fs::path outputPath = tempFolder.relative("single_maxpool_graph_output.vgf");

    ASSERT_NO_THROW({ mlsdk::vgf_updater::update(singleMaxpoolVgfOutdated.string(), outputPath.string()); });
    EXPECT_TRUE(fs::exists(outputPath));

    EXPECT_TRUE(compareFiles(singleMaxpoolVgfLatest, outputPath));
}

TEST_F(VGFUpdaterTest, graphWithConstants) {

    ASSERT_TRUE(fs::exists(simpleConv2dVgfOutdated));
    ASSERT_TRUE(fs::exists(simpleConv2dVgfLatest));

    TempFolder tempFolder("graphWithConstants");
    const fs::path outputPath = tempFolder.relative("simple_conv2d_output.vgf");

    ASSERT_NO_THROW({ mlsdk::vgf_updater::update(simpleConv2dVgfOutdated.string(), outputPath.string()); });
    EXPECT_TRUE(fs::exists(outputPath));

    EXPECT_TRUE(compareFiles(simpleConv2dVgfLatest, outputPath));
}

TEST_F(VGFUpdaterTest, PreservesExternalBinaryAndSpirvPlaceholder) {
    using namespace mlsdk::vgflib;
    auto original = CreateEncoder(1);
    const auto external = original->DeclareExternalDataGraphBinaryModule("external");
    const auto placeholder = original->AddModule(ModuleType::GRAPH, "placeholder", "main");
    original->Finish();
    std::stringstream input;
    ASSERT_TRUE(original->WriteTo(input));
    const auto decode = [](const std::string &bytes) {
        const auto header = CreateHeaderDecoder(bytes.data(), HeaderSize(), bytes.size());
        if (!header) {
            return std::unique_ptr<ModuleTableDecoder>{};
        }
        return CreateModuleTableDecoder(bytes.data() + header->GetModuleTableOffset(), header->GetModuleTableSize());
    };
    const auto inputBytes = input.str();
    const auto source = decode(inputBytes);
    ASSERT_NE(source, nullptr);
    auto updated = CreateEncoder(1);
    const auto refs = mlsdk::vgf_updater::copyModules(*source, *updated);
    ASSERT_EQ(refs.size(), 2U);
    updated->Finish();
    std::stringstream output;
    ASSERT_TRUE(updated->WriteTo(output));
    const auto outputBytes = output.str();
    const auto result = decode(outputBytes);
    ASSERT_NE(result, nullptr);
    ASSERT_EQ(result->size(), 2U);
    const auto binaryIndex = refs.at(external.reference).reference;
    const auto shaderIndex = refs.at(placeholder.reference).reference;
    EXPECT_TRUE(result->isExternalDataGraphBinary(binaryIndex));
    EXPECT_EQ(result->getModuleName(binaryIndex), "external");
    EXPECT_EQ(result->getModuleType(shaderIndex), ModuleType::GRAPH);
    EXPECT_TRUE(result->isSPIRV(shaderIndex));
    EXPECT_FALSE(result->hasSPIRVCode(shaderIndex));
    EXPECT_EQ(result->getModuleEntryPoint(shaderIndex), "main");
}
