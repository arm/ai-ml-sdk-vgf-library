/*
 * SPDX-FileCopyrightText: Copyright 2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#include "vgf-utils/temp_folder.hpp"
#include "vgf/encoder.hpp"
#include "vgf/vgf_dump.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

namespace {

class ScenarioTemplate : public testing::Test {
  protected:
    TempFolder folder{"scenario_template"};
    std::filesystem::path base = folder.relative("dummy_folder");
    std::filesystem::path input = base / "resources" / "model.vgf";

    void SetUp() override {
        std::filesystem::create_directories(input.parent_path());
        auto encoder = mlsdk::vgflib::CreateEncoder(123);
        encoder->Finish();
        std::ofstream stream(input, std::ios::binary);
        ASSERT_TRUE(encoder->WriteTo(stream));
    }

    std::string graphSource(const std::string &baseDir) {
        return mlsdk::vgf_dump::getScenario(input.string(), false, false, baseDir)
            .at("resources")
            .at(0)
            .at("graph")
            .at("src")
            .get<std::string>();
    }
};

TEST_F(ScenarioTemplate, PreservesFilenameOnlyDefault) {
    const auto original = mlsdk::vgf_dump::getScenario(input.string(), false);
    EXPECT_EQ(original.at("resources").at(0).at("graph").at("src"), "model.vgf");
    EXPECT_EQ(original, mlsdk::vgf_dump::getScenario(input.string(), false, false, ""));
}

TEST_F(ScenarioTemplate, MakesNestedGraphRelativeToBase) {
    EXPECT_EQ(graphSource(base.string()), "resources/model.vgf");
    EXPECT_EQ(graphSource(input.parent_path().string()), "model.vgf");
}

TEST_F(ScenarioTemplate, SupportsRelativeArguments) {
    const auto relativeInput = input.lexically_relative(std::filesystem::current_path());
    const auto relativeBase = base.lexically_relative(std::filesystem::current_path());
    const auto scenario = mlsdk::vgf_dump::getScenario(relativeInput.string(), false, false, relativeBase.string());
    EXPECT_EQ(scenario.at("resources").at(0).at("graph").at("src"), "resources/model.vgf");
}

TEST_F(ScenarioTemplate, AllowsNonexistentBaseAndParentComponents) {
    EXPECT_EQ(graphSource((base / "scenarios").string()), "../resources/model.vgf");
    EXPECT_EQ(graphSource((base / "unused" / "..").string()), "resources/model.vgf");
}

TEST_F(ScenarioTemplate, DumpDefaultsToOutputDirectory) {
    const auto output = base / "scenario.json";
    mlsdk::vgf_dump::dumpScenario(input.string(), output.string(), false);
    std::ifstream stream(output);
    const auto scenario = nlohmann::json::parse(stream);
    EXPECT_EQ(scenario.at("resources").at(0).at("graph").at("src"), "resources/model.vgf");
}

TEST_F(ScenarioTemplate, DumpKeepsColocatedFilename) {
    const auto output = input.parent_path() / "scenario.json";
    mlsdk::vgf_dump::dumpScenario(input.string(), output.string(), false);
    std::ifstream stream(output);
    const auto scenario = nlohmann::json::parse(stream);
    EXPECT_EQ(scenario.at("resources").at(0).at("graph").at("src"), "model.vgf");
}

TEST_F(ScenarioTemplate, StdoutKeepsFilenameUnlessBaseIsExplicit) {
    testing::internal::CaptureStdout();
    mlsdk::vgf_dump::dumpScenario(input.string(), "-", false);
    const auto original = nlohmann::json::parse(testing::internal::GetCapturedStdout());
    EXPECT_EQ(original.at("resources").at(0).at("graph").at("src"), "model.vgf");

    testing::internal::CaptureStdout();
    mlsdk::vgf_dump::dumpScenario(input.string(), "-", false, false, base.string());
    const auto relative = nlohmann::json::parse(testing::internal::GetCapturedStdout());
    EXPECT_EQ(relative.at("resources").at(0).at("graph").at("src"), "resources/model.vgf");
}

TEST_F(ScenarioTemplate, DumpUsesExplicitBaseInsteadOfOutputDirectory) {
    const auto output = folder.relative("temporary.json");
    mlsdk::vgf_dump::dumpScenario(input.string(), output.string(), false, false, base.string());
    std::ifstream stream(output);
    const auto scenario = nlohmann::json::parse(stream);
    EXPECT_EQ(scenario.at("resources").at(0).at("graph").at("src"), "resources/model.vgf");
}

#ifdef _WIN32
TEST_F(ScenarioTemplate, RejectsDifferentDrive) {
    const auto drive = input.root_name().string() == "Z:" ? "Y:/scenario" : "Z:/scenario";
    EXPECT_THROW(graphSource(drive), std::runtime_error);
}
#endif

} // namespace
