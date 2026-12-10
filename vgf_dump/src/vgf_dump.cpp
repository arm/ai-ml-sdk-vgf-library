/*
 * SPDX-FileCopyrightText: Copyright 2023-2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#include "mapped_range.hpp"
#include <vgf/vgf_dump.hpp>

#include <vgf/decoder.hpp>
#include <vgf/types.hpp>

#include "parse_vgf.hpp"
#include "utils.hpp"
#include <vgf-utils/memory_map.hpp>
#include <vgf-utils/numpy.hpp>

#define VGFLIB_VK_HELPERS // Avoid need to include Vulkan headers
#include <vgf/vulkan_helpers.generated.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <numeric>
#include <optional>
#include <sstream>
#include <string_view>
#include <utility>

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>

#ifdef _WIN32
#    ifndef NOMINMAX
#        define NOMINMAX
#    endif
#    include <windows.h>

#    include <fcntl.h>
#    include <fileapi.h>
#    include <io.h>
#    include <stdio.h>
#else
#    include <sys/mman.h>
#    include <unistd.h>
#endif

namespace mlsdk {
using nlohmann::json;
using namespace vgflib;

namespace {

using mlsdk::vgfutils::detail::mappedRangeOrThrow;

std::string moduleTypeToString(ModuleType type) {
    switch (type) {
    case ModuleType::COMPUTE:
        return "COMPUTE";
    case ModuleType::GRAPH:
        return "GRAPH";
    default:
        throw std::runtime_error("Unknown module type");
    }
}

std::string resourceCategoryToString(ResourceCategory category) {
    switch (category) {
    case ResourceCategory::INPUT:
        return "INPUT";
    case ResourceCategory::OUTPUT:
        return "OUTPUT";
    case ResourceCategory::INTERMEDIATE:
        return "INTERMEDIATE";
    case ResourceCategory::CONSTANT:
        return "CONSTANT";
    default:
        throw std::runtime_error("Unknown ResourceCategory");
    }
}
std::string ScaleFormatToString(ScaleFormat format) {
    switch (format) {
    case ScaleFormat::E8M0:
        return "E8M0";
    default:
        throw std::runtime_error("Unknown ScaleFormat");
    }
}

std::string DescriptorTypeToString(std::optional<DescriptorType> type) {
    if (!type.has_value()) {
        return "none";
    }
    return DescriptorTypeToName(type.value());
}

std::string FormatTypeToString(FormatType format) { return FormatTypeToName(format); }

void requireIndexInBounds(uint32_t referencedValue, size_t entryCount, std::string_view section, std::string_view field,
                          uint32_t ownerId) {
    if (static_cast<size_t>(referencedValue) >= entryCount) {
        throw std::runtime_error(std::string(section) + " " + std::to_string(ownerId) + ": " + std::string(field) +
                                 " " + std::to_string(referencedValue) + " out of range (" +
                                 std::to_string(entryCount) + " entries)");
    }
}

struct Header {
    Header() = default;
    Header(uint8_t major, uint8_t minor, uint8_t patch) : mMajor(major), mMinor(minor), mPatch(patch) {}

    uint8_t mMajor{0};
    uint8_t mMinor{0};
    uint8_t mPatch{0};
};

void to_json(json &j, const Header &header) {
    j = json{
        {"major", header.mMajor},
        {"minor", header.mMinor},
        {"patch", header.mPatch},
    };
}

struct Module {
    Module() = default;
    Module(uint32_t index, ModuleType type, const std::string_view &name, const std::string_view &entryPoint,
           const std::string_view &shaderType, bool codeAvailable, bool externalDataGraphBinary)
        : mIndex(index), mType(type), mName(name), mEntryPoint(entryPoint), mShaderType(shaderType),
          mCodeAvailable(codeAvailable), mExternalDataGraphBinary(externalDataGraphBinary) {}

    uint32_t mIndex{0};
    ModuleType mType{ModuleType::COMPUTE};
    std::string mName;
    std::string mEntryPoint;
    std::string mShaderType;
    bool mCodeAvailable{false};
    bool mExternalDataGraphBinary{false};
};

void to_json(json &j, const Module &m) {
    j = json{
        {"index", m.mIndex},
        {"type", moduleTypeToString(m.mType)},
        {"name", m.mName},
        {"entry_point", m.mEntryPoint},
        {"shader_type", m.mShaderType},
        {"shader_code_available", m.mCodeAvailable},
    };
    if (m.mExternalDataGraphBinary) {
        j["external_data_graph_binary"] = true;
    }
}

std::unique_ptr<HeaderDecoder> parseHeader(const void *const headerData, uint64_t size) {
    if (size < HeaderSize()) {
        throw std::runtime_error("File too small to contain VGF header");
    }
    std::unique_ptr<HeaderDecoder> headerDecoder =
        CreateHeaderDecoder(headerData, static_cast<uint64_t>(HeaderSize()), size);
    if (headerDecoder == nullptr) {
        throw std::runtime_error("Invalid VGF file: header or section verification failed");
    }
    return headerDecoder;
}

std::vector<Module> parseModuleTable(const void *const data, uint64_t size) {
    std::unique_ptr<ModuleTableDecoder> decoder = CreateModuleTableDecoder(data, size);
    if (decoder == nullptr) {
        throw std::runtime_error("Module table could not be decoded safely");
    }

    std::vector<Module> modules;
    modules.reserve(decoder->size());
    for (uint32_t i = 0; i < decoder->size(); i++) {
        std::string_view shaderType = "None";
        bool codeAvailable = false;

        if (decoder->isHLSL(i)) {
            shaderType = "HLSL";
            codeAvailable = decoder->hasHLSLCode(i);
        } else if (decoder->isGLSL(i)) {
            shaderType = "GLSL";
            codeAvailable = decoder->hasGLSLCode(i);
        } else if (decoder->isSPIRV(i)) {
            shaderType = "SPIR-V";
            codeAvailable = decoder->hasSPIRVCode(i);
        }

        modules.emplace_back(i, decoder->getModuleType(i), decoder->getModuleName(i), decoder->getModuleEntryPoint(i),
                             shaderType, codeAvailable, decoder->isExternalDataGraphBinary(i));
    }
    return modules;
}

void writeOutputText(const std::string &path, const std::string_view &data) {
    if (path == "-") {
        std::cout << data;
        return;
    }

    std::ios_base::openmode flags = std::ios::out | std::ios::trunc;
    std::ofstream file(path, flags);
    file.exceptions(std::ifstream::failbit | std::ifstream::badbit);
    file << data;
}

void writeOutputBinary(const std::string &path, const std::string_view &data) {
    if (path == "-") {
#ifdef _WIN32
        _setmode(_fileno(stdout), _O_BINARY);
#endif
        std::cout << data;
#ifdef _WIN32
        _setmode(_fileno(stdout), _O_TEXT);
#endif
        return;
    }

    std::ios_base::openmode flags = std::ios::out | std::ios::trunc | std::ios::binary;
    std::ofstream file(path, flags);
    file.exceptions(std::ifstream::failbit | std::ifstream::badbit);
    file << data;
}

void writeOutputJSON(const std::string &path, json &json) {
    std::string jsonContents = json.dump(/*indent=*/4);
    writeOutputText(path, jsonContents);
}

struct ScenarioBlockScaling {
    vgfutils::ResourceScaledTensorConfig mConfig;
    std::string mPath;
};

struct ScenarioTensorResource {
    ScenarioTensorResource(std::string uid, std::string path, bool isSrc, VkFormat format,
                           const DataView<int64_t> &dims, std::optional<ScenarioBlockScaling> blockScaling)
        : mUid(std::move(uid)), mPath(std::move(path)), mIsSrc(isSrc), mFormat(format),
          mBlockScaling(std::move(blockScaling)) {
        // dynamic dimensions are represented as the lowest int64_t value in LLVM
        mDims.reserve(dims.size());
        std::transform(dims.begin(), dims.end(), std::back_inserter(mDims),
                       [](int64_t v) { return v == std::numeric_limits<int64_t>::lowest() ? json("?") : json(v); });
    }

    std::string mUid;
    std::string mPath;
    bool mIsSrc;
    VkFormat mFormat;
    std::vector<json> mDims;
    std::optional<ScenarioBlockScaling> mBlockScaling;
};

void to_json(json &j, const ScenarioTensorResource &tensor) {
    json tensorJson = {
        {"uid", tensor.mUid},
        {tensor.mIsSrc ? "src" : "dst", tensor.mPath},
        {"shader_access", tensor.mIsSrc ? "readonly" : "writeonly"},
        {"format", FormatTypeToString(tensor.mFormat)},
        {"dims", tensor.mDims},
    };
    if (tensor.mBlockScaling.has_value()) {
        tensorJson["block_scaling"] = {
            {"block_shape", tensor.mBlockScaling->mConfig.mBlockShape},
            {"format", ScaleFormatToString(tensor.mBlockScaling->mConfig.mScaleFormat)},
            {tensor.mIsSrc ? "src" : "dst", tensor.mBlockScaling->mPath},
        };
    }
    j = json{{"tensor", std::move(tensorJson)}};
}

std::optional<ScenarioBlockScaling> getScenarioBlockScaling(const ModelResourceTableDecoder &decoder,
                                                            uint32_t resourceIndex, std::string_view scalePathPrefix,
                                                            uint32_t tensorIndex) {
    const ScaledTensorConfigHandle handle = decoder.getScaledTensorConfigHandle(resourceIndex);
    if (handle == nullptr) {
        return std::nullopt;
    }
    const auto blockShape = decoder.getScaledTensorConfigBlockShape(handle);
    return ScenarioBlockScaling{vgfutils::ResourceScaledTensorConfig{{blockShape.begin(), blockShape.end()},
                                                                     decoder.getScaledTensorConfigScaleFormat(handle)},
                                std::string(scalePathPrefix) + std::to_string(tensorIndex)};
}

uint32_t bufferElementCount(const DataView<int64_t> &shape) {
    const auto size = std::accumulate(
        shape.begin(), shape.end(), std::optional<uint64_t>{1}, [](std::optional<uint64_t> currentSize, int64_t dim) {
            if (!currentSize.has_value()) {
                return currentSize;
            }
            if (dim <= 0) {
                throw std::runtime_error("Cannot create scenario buffer resource with non-positive dimension");
            }
            return checkedMul(*currentSize, static_cast<uint64_t>(dim));
        });
    if (!size.has_value()) {
        throw std::runtime_error("Scenario buffer resource size overflow");
    }
    if (*size > std::numeric_limits<uint32_t>::max()) {
        throw std::runtime_error("Scenario buffer resource size exceeds uint32_t range");
    }
    return static_cast<uint32_t>(*size);
}

uint32_t bufferSize(const DataView<int64_t> &shape, FormatType format) {
    const uint32_t elementCount = bufferElementCount(shape);
    const uint32_t elementSize = vgfutils::numpy::elementSizeFromBlockSize(blockSize(format));
    const uint64_t byteSize = static_cast<uint64_t>(elementCount) * elementSize;
    if (byteSize > std::numeric_limits<uint32_t>::max()) {
        throw std::runtime_error("Scenario buffer resource size exceeds uint32_t range");
    }
    return static_cast<uint32_t>(byteSize);
}

struct ScenarioBufferResource {
    ScenarioBufferResource(std::string uid, std::string path, bool isSrc, const DataView<int64_t> &shape,
                           FormatType format)
        : mUid(std::move(uid)), mPath(std::move(path)), mIsSrc(isSrc), mSize(bufferSize(shape, format)) {}

    std::string mUid;
    std::string mPath;
    bool mIsSrc;
    uint32_t mSize;
};

void to_json(json &j, const ScenarioBufferResource &buffer) {
    j = json{{"buffer",
              {
                  {"uid", buffer.mUid},
                  {buffer.mIsSrc ? "src" : "dst", buffer.mPath},
                  {"shader_access", buffer.mIsSrc ? "readonly" : "writeonly"},
                  {"size", buffer.mSize},
              }}};
}

struct ScenarioGraphResource {
    ScenarioGraphResource(std::string uid, std::string path) : mUid(std::move(uid)), mPath(std::move(path)) {}

    std::string mUid;
    std::string mPath;
};

void to_json(json &j, const ScenarioGraphResource &graph) {
    j = json{{"graph",
              {
                  {"uid", graph.mUid},
                  {"src", graph.mPath},
              }}};
}

struct ScenarioShaderResource {
    ScenarioShaderResource(std::string uid, std::string path, std::string type, std::string entry)
        : mUid(std::move(uid)), mPath(std::move(path)), mType(std::move(type)), mEntry(std::move(entry)) {}

    std::string mUid;
    std::string mPath;
    std::string mType;
    std::string mEntry;
};

void to_json(json &j, const ScenarioShaderResource &shader) {
    j = json{{"shader",
              {
                  {"uid", shader.mUid},
                  {"src", shader.mPath},
                  {"type", shader.mType},
                  {"entry", shader.mEntry},
              }}};
}

struct ScenarioBinding {
    ScenarioBinding(std::string uid, uint32_t id, uint32_t descriptorSet = 0)
        : mUid(std::move(uid)), mId(id), mDescriptorSet(descriptorSet) {}
    std::string mUid;
    uint32_t mId;
    uint32_t mDescriptorSet;
};

void to_json(json &j, const ScenarioBinding &binding) {
    j = json{
        {"resource_ref", binding.mUid},
        {"id", binding.mId},
        {"set", binding.mDescriptorSet},
    };
}
struct ScenarioShaderSubstitutions {
    ScenarioShaderSubstitutions(std::string shaderRef, std::string target)
        : mShaderRef(std::move(shaderRef)), mTarget(std::move(target)) {}
    std::string mShaderRef;
    std::string mTarget;
};

void to_json(json &j, const ScenarioShaderSubstitutions &shader_substitution) {
    j = json{
        {"shader_ref", shader_substitution.mShaderRef},
        {"target", shader_substitution.mTarget},
    };
}

struct Boundary {
    explicit Boundary(std::vector<std::string> resources) : mResources(std::move(resources)) {}
    std::vector<std::string> mResources;
};

void to_json(json &j, const Boundary &boundary) {
    j = json{{"mark_boundary",
              {
                  {"resources", boundary.mResources},
              }}};
}

std::string samplerFilterToString(uint32_t value) {
    if (value > static_cast<uint32_t>(INT32_MAX_VALUE)) {
        return "Unknown(" + std::to_string(value) + ")";
    }
    return FilterTypeToName(static_cast<FilterType>(value));
}

std::string samplerAddressModeToString(uint32_t value) {
    if (value > static_cast<uint32_t>(INT32_MAX_VALUE)) {
        return "Unknown(" + std::to_string(value) + ")";
    }
    return SamplerAddressModeTypeToName(static_cast<SamplerAddressModeType>(value));
}

std::string samplerBorderColorToString(uint32_t value) {
    if (value > static_cast<uint32_t>(INT32_MAX_VALUE)) {
        return "Unknown(" + std::to_string(value) + ")";
    }
    return BorderColorTypeToName(static_cast<BorderColorType>(value));
}

} // namespace

namespace vgfutils {

void to_json(nlohmann::json &j, const BindingSlot &bindingSlot) {
    j = nlohmann::json{
        {"index", bindingSlot.mIndex}, {"binding", bindingSlot.mBinding}, {"mrt_index", bindingSlot.mMrtIndex}};
}

void to_json(nlohmann::json &j, const PushConstantRange &pushConstantRange) {
    j = nlohmann::json{{"index", pushConstantRange.mIndex},
                       {"stage_flags", pushConstantRange.mStageFlags},
                       {"offset", pushConstantRange.mOffset},
                       {"size", pushConstantRange.mSize}};
}

void to_json(nlohmann::json &j, const GraphConstantBinding &constantBinding) {
    j = nlohmann::json{{"graph_constant_id", constantBinding.mGraphConstantId},
                       {"constant_table_index", constantBinding.mConstantIndex}};
}

void to_json(nlohmann::json &j, const DescriptorSetInfo &descriptorSetInfo) {
    j = nlohmann::json{{"bindings", descriptorSetInfo.mBindings}, {"set_index", descriptorSetInfo.mSetIndex}};
}

void to_json(nlohmann::json &j, const Segment &segment) {
    j = nlohmann::json{{"index", segment.mIndex},
                       {"type", moduleTypeToString(segment.mType)},
                       {"module_index", segment.mModuleIndex},
                       {"name", segment.mName},
                       {"inputs", segment.mInputs},
                       {"outputs", segment.mOutputs},
                       {"descriptor_set_infos", segment.mDescriptorSetInfos},
                       {"constants", segment.mConstants},
                       {"dispatch_shape", segment.mDispatchShape},
                       {"push_constant_ranges", segment.mPushConstantRanges},
                       {"constant_bindings", segment.mConstantBindings}};
}

void to_json(nlohmann::json &j, const NamedBindingSlot &namedSlot) {
    j = nlohmann::json{{"index", namedSlot.mBindingSlot.mIndex},
                       {"name", namedSlot.mName},
                       {"binding", namedSlot.mBindingSlot.mBinding},
                       {"mrt_index", namedSlot.mBindingSlot.mMrtIndex}};
}

void to_json(nlohmann::json &j, const ModelSequence &modelSequence) {
    j = nlohmann::json{
        {"segments", modelSequence.mSegments}, {"inputs", modelSequence.mInputs}, {"outputs", modelSequence.mOutputs}};
}

void to_json(nlohmann::json &j, const Constant &constant) {
    j = nlohmann::json{{"index", constant.mIndex},
                       {"mrt_index", constant.mMrtIndex},
                       {"sparsity_dimension", constant.mSparsityDimension}};
}

void to_json(nlohmann::json &j, const ResourceSamplerConfig &samplerConfig) {
    j = nlohmann::json{{"min_filter", samplerFilterToString(samplerConfig.mMinFilter)},
                       {"mag_filter", samplerFilterToString(samplerConfig.mMagFilter)},
                       {"address_mode_u", samplerAddressModeToString(samplerConfig.mAddressModeU)},
                       {"address_mode_v", samplerAddressModeToString(samplerConfig.mAddressModeV)},
                       {"border_color", samplerBorderColorToString(samplerConfig.mBorderColor)}};
}

void to_json(nlohmann::json &j, const ResourceScaledTensorConfig &scaledConfig) {
    j = nlohmann::json{{"block_shape", scaledConfig.mBlockShape},
                       {"scale_format", ScaleFormatToString(scaledConfig.mScaleFormat)}};
}

void to_json(nlohmann::json &j, const Resource &resource) {
    j = json{
        {"index", resource.mIndex},
        {"category", resourceCategoryToString(resource.mCategory)},
        {"vk_descriptor_type", DescriptorTypeToString(resource.mDescriptorType)},
        {"vk_format", FormatTypeToString(resource.mVkFormat)},
        {"shape", resource.mShape},
        {"stride", resource.mStride},
    };
    if (resource.mSamplerConfig.has_value()) {
        j["sampler_config"] = *resource.mSamplerConfig;
    }
    if (resource.mScaledTensorConfig.has_value()) {
        j["scaled_tensor_config"] = *resource.mScaledTensorConfig;
    }
    if (resource.mAliasGroupId.has_value()) {
        j["alias_group_id"] = *resource.mAliasGroupId;
    }
}

} // namespace vgfutils

namespace {

// Validates cross-section references
void validateParsedReferences(const std::vector<Module> &modules, const std::vector<vgfutils::Resource> &resources,
                              const vgfutils::ModelSequence &modelSequence,
                              const std::vector<vgfutils::Constant> &constants) {
    for (const auto &constant : constants) {
        requireIndexInBounds(constant.mMrtIndex, resources.size(), "Constant", "MRT index", constant.mIndex);
    }

    for (const auto &input : modelSequence.mInputs) {
        requireIndexInBounds(input.mBindingSlot.mMrtIndex, resources.size(), "Model input", "MRT index",
                             input.mBindingSlot.mIndex);
    }
    for (const auto &output : modelSequence.mOutputs) {
        requireIndexInBounds(output.mBindingSlot.mMrtIndex, resources.size(), "Model output", "MRT index",
                             output.mBindingSlot.mIndex);
    }

    for (const auto &segment : modelSequence.mSegments) {
        const auto segmentContext = "Segment " + std::to_string(segment.mIndex);
        requireIndexInBounds(segment.mModuleIndex, modules.size(), "Segment", "module index", segment.mIndex);

        std::for_each(segment.mInputs.begin(), segment.mInputs.end(), [&resources, &segmentContext](const auto &slot) {
            requireIndexInBounds(slot.mMrtIndex, resources.size(), segmentContext + " input binding slot", "MRT index",
                                 slot.mIndex);
        });
        std::for_each(segment.mOutputs.begin(), segment.mOutputs.end(),
                      [&resources, &segmentContext](const auto &slot) {
                          requireIndexInBounds(slot.mMrtIndex, resources.size(),
                                               segmentContext + " output binding slot", "MRT index", slot.mIndex);
                      });

        for (const auto &descriptorSetInfo : segment.mDescriptorSetInfos) {
            const auto descriptorContext =
                segmentContext + " descriptor set " + std::to_string(descriptorSetInfo.mSetIndex) + " binding slot";
            std::for_each(descriptorSetInfo.mBindings.begin(), descriptorSetInfo.mBindings.end(),
                          [&resources, &descriptorContext](const auto &slot) {
                              requireIndexInBounds(slot.mMrtIndex, resources.size(), descriptorContext, "MRT index",
                                                   slot.mIndex);
                          });
        }

        for (const auto constantIndex : segment.mConstants) {
            requireIndexInBounds(constantIndex, constants.size(), "Segment", "constant index", segment.mIndex);
        }
    }
}

std::unique_ptr<ModuleTableDecoder> getModuleTableDecoder(MemoryMap &mapped, uint32_t index) {
    std::unique_ptr<HeaderDecoder> headerDecoder = parseHeader(mapped.data(), static_cast<uint64_t>(mapped.size()));

    const auto moduleOffset = headerDecoder->GetModuleTableOffset();
    const auto moduleSize = headerDecoder->GetModuleTableSize();
    std::unique_ptr<ModuleTableDecoder> decoder =
        CreateModuleTableDecoder(mappedRangeOrThrow(mapped, moduleOffset, moduleSize), moduleSize);
    if (decoder == nullptr) {
        throw std::runtime_error("Invalid module table section");
    }

    if (index >= decoder->size()) {
        throw std::runtime_error("Module index " + std::to_string(index) +
                                 " out of bounds. Number of modules: " + std::to_string(decoder->size()));
    }
    return decoder;
}

size_t scaledPayloadSize(const std::vector<int64_t> &shape, size_t availableBytes) {
    size_t size = 1;
    for (const auto dimension : shape) {
        if (dimension <= 0 || static_cast<uint64_t>(dimension) > availableBytes / size) {
            throw std::runtime_error("Block-scaled constant payload size does not match its shape and format");
        }
        size *= static_cast<size_t>(dimension);
    }
    return size;
}

void dumpScaledNumpy(const std::string &outputFile, FormatType format, std::vector<int64_t> valueShape,
                     DataView<uint32_t> blockShape, DataView<uint8_t> data) {
    auto scaleShape = valueShape;
    for (uint32_t i = 0; i < blockShape.size(); ++i) {
        scaleShape[scaleShape.size() - blockShape.size() + i] /= blockShape[i];
    }

    vgfutils::numpy::DType valueType{'u', 1, '|'};
    uint32_t valuesPerGroup = 1;
    uint32_t bytesPerGroup = 1;
    switch (format) {
    case 1000460002: // VK_FORMAT_R8_SFLOAT_FPENCODING_FLOAT8E4M3_ARM
        valueType = {'V', 1, '<'};
        break;
    case 1000460003: // VK_FORMAT_R8_SFLOAT_FPENCODING_FLOAT8E5M2_ARM
    case 1000729004: // VK_FORMAT_R8_SFLOAT_FPENCODING_MXINT8_ARM
        break;
    case 1000729000: // VK_FORMAT_OCPMXFP_32_SFLOAT_BLOCK_FPENCODING_FLOAT6E2M3_ARM
    case 1000729001: // VK_FORMAT_OCPMXFP_32_SFLOAT_BLOCK_FPENCODING_FLOAT6E3M2_ARM
        valuesPerGroup = 4;
        bytesPerGroup = 3;
        break;
    case 1000729002: // VK_FORMAT_OCPMXFP_32_SFLOAT_BLOCK_FPENCODING_FLOAT4E2M1_ARM
        valuesPerGroup = 2;
        break;
    default:
        throw std::runtime_error("NumPy export does not support this block-scaled value format");
    }
    if (valueShape.back() % valuesPerGroup != 0) {
        throw std::runtime_error("Block-scaled constant rows must contain whole packed value groups");
    }
    // TOSA NumPy files keep FP4/FP6 packed and describe the stored byte dimensions.
    valueShape.back() = valueShape.back() / valuesPerGroup * bytesPerGroup;
    const auto valueSize = scaledPayloadSize(valueShape, data.size());
    const auto scaleSize = scaledPayloadSize(scaleShape, data.size() - valueSize);
    if (scaleSize != data.size() - valueSize) {
        throw std::runtime_error("Block-scaled constant payload size does not match its shape and format");
    }

    const std::filesystem::path valuePath(outputFile);
    const auto scalePath = valuePath.parent_path() / (valuePath.stem().string() + "_scale.npy");
    const auto *bytes = reinterpret_cast<const char *>(data.data());
    vgfutils::numpy::write(outputFile, {bytes, valueShape, valueType});
    vgfutils::numpy::write(scalePath.string(), {bytes + valueSize, scaleShape, {'V', 1, '<'}});
}

MemoryMap mapFile(const std::string &filename) {
    MemoryMap mapped;
    if (const auto error = MemoryMap::open(filename, mapped)) {
        throw std::system_error(error, "Could not map input file " + filename);
    }
    return mapped;
}

} // namespace

namespace vgf_dump {

void getSpirv(const std::string &inputFile, uint32_t index,
              const std::function<void(const uint32_t *, size_t)> &callback) {
    MemoryMap mapped = mapFile(inputFile);
    std::unique_ptr<ModuleTableDecoder> decoder = getModuleTableDecoder(mapped, index);
    if (!decoder->hasSPIRVCode(index)) {
        throw std::runtime_error("Module index " + std::to_string(index) + " has no stored SPIRV code");
    }
    const auto data = decoder->getSPIRVModuleCode(index);
    callback(data.data(), data.size());
}

void getGlsl(const std::string &inputFile, uint32_t index, const std::function<void(const char *, size_t)> &callback) {
    MemoryMap mapped = mapFile(inputFile);
    std::unique_ptr<ModuleTableDecoder> decoder = getModuleTableDecoder(mapped, index);
    if (!decoder->hasGLSLCode(index)) {
        throw std::runtime_error("Module index " + std::to_string(index) + " has no stored GLSL code");
    }
    std::string_view data = decoder->getGLSLModuleCode(index);
    callback(data.data(), data.size());
}

void getHlsl(const std::string &inputFile, uint32_t index, const std::function<void(const char *, size_t)> &callback) {
    MemoryMap mapped = mapFile(inputFile);
    std::unique_ptr<ModuleTableDecoder> decoder = getModuleTableDecoder(mapped, index);
    if (!decoder->hasHLSLCode(index)) {
        throw std::runtime_error("Module index " + std::to_string(index) + " has no stored HLSL code");
    }
    std::string_view data = decoder->getHLSLModuleCode(index);
    callback(data.data(), data.size());
}

void dumpSpirv(const std::string &inputFile, const std::string &outputFile, uint32_t index) {
    getSpirv(inputFile, index, [&](const uint32_t *data, size_t size) {
        std::string_view dataBytes(reinterpret_cast<const char *>(data), size * sizeof(uint32_t));
        writeOutputBinary(outputFile, dataBytes);
    });
}

void dumpGlsl(const std::string &inputFile, const std::string &outputFile, uint32_t index) {
    getGlsl(inputFile, index, [&](const char *data, size_t size) {
        std::string_view dataBytes(data, size);
        writeOutputText(outputFile, dataBytes);
    });
}

void dumpHlsl(const std::string &inputFile, const std::string &outputFile, uint32_t index) {
    getHlsl(inputFile, index, [&](const char *data, size_t size) {
        std::string_view dataBytes(data, size);
        writeOutputText(outputFile, dataBytes);
    });
}

void dumpConstant(const std::string &inputFile, const std::string &outputFile, uint32_t index) {
    getConstant(inputFile, index, [&](const uint8_t *data, size_t size) {
        std::string_view dataBytes(reinterpret_cast<const char *>(data), size);
        writeOutputBinary(outputFile, dataBytes);
    });
}

void dumpNumpy(const std::string &inputFile, const std::string &outputFile, uint32_t index) {
    MemoryMap mapped = mapFile(inputFile);
    const auto headerDecoder = parseHeader(mapped.data(), static_cast<uint64_t>(mapped.size()));

    const auto constantsOffset = headerDecoder->GetConstantsOffset();
    const auto constantsSize = headerDecoder->GetConstantsSize();

    const auto constantDecoder =
        CreateConstantDecoder(mappedRangeOrThrow(mapped, constantsOffset, constantsSize), constantsSize);
    if (constantDecoder == nullptr) {
        throw std::runtime_error("Invalid constant section");
    }

    const auto resourceOffset = headerDecoder->GetModelResourceTableOffset();
    const auto resourceSize = headerDecoder->GetModelResourceTableSize();

    const auto mrtDecoder =
        CreateModelResourceTableDecoder(mappedRangeOrThrow(mapped, resourceOffset, resourceSize), resourceSize);
    if (mrtDecoder == nullptr) {
        throw std::runtime_error("Invalid model resource table section");
    }

    if (index >= constantDecoder->size()) {
        throw std::runtime_error("Constant index " + std::to_string(index) +
                                 " out of bounds. Number of constants: " + std::to_string(constantDecoder->size()));
    }

    const auto mrtIndex = constantDecoder->getConstantMrtIndex(index);
    requireIndexInBounds(mrtIndex, mrtDecoder->size(), "Constant", "MRT index", index);
    const auto format = mrtDecoder->getVkFormat(mrtIndex);
    const auto shapeView = mrtDecoder->getTensorShape(mrtIndex);
    const std::vector<int64_t> shape(shapeView.begin(), shapeView.end());
    const auto data = constantDecoder->getConstant(index);
    if (const auto *const scaledConfig = mrtDecoder->getScaledTensorConfigHandle(mrtIndex)) {
        dumpScaledNumpy(outputFile, format, shape, mrtDecoder->getScaledTensorConfigBlockShape(scaledConfig), data);
        return;
    }
    switch (format) {
    case 1000729000: // VK_FORMAT_OCPMXFP_32_SFLOAT_BLOCK_FPENCODING_FLOAT6E2M3_ARM
    case 1000729001: // VK_FORMAT_OCPMXFP_32_SFLOAT_BLOCK_FPENCODING_FLOAT6E3M2_ARM
    case 1000729002: // VK_FORMAT_OCPMXFP_32_SFLOAT_BLOCK_FPENCODING_FLOAT4E2M1_ARM
    case 1000729003: // VK_FORMAT_R8_UFLOAT_FPENCODING_FLOAT8UNSIGNEDE8M0_ARM
    case 1000729004: // VK_FORMAT_R8_SFLOAT_FPENCODING_MXINT8_ARM
        throw std::runtime_error("NumPy export does not support microscaled tensor formats");
    default:
        break;
    }
    const auto numeric = componentNumericFormat(format);
    const auto encoding = vgfutils::numpy::numpyTypeEncoding(numeric);
    const auto itemsize = vgfutils::numpy::elementSizeFromBlockSize(blockSize(format));

    vgfutils::numpy::write(outputFile, reinterpret_cast<const char *>(data.begin()), shape, encoding, itemsize);
}

void dumpScenario(const std::string &inputFile, const std::string &outputFile, bool addBoundaries,
                  bool noPlaceholders) {
    dumpScenario(inputFile, outputFile, addBoundaries, noPlaceholders, "");
}

void dumpScenario(const std::string &inputFile, const std::string &outputFile, bool addBoundaries, bool noPlaceholders,
                  const std::string &scenarioBaseDir) {
    const auto baseDir = scenarioBaseDir.empty() && outputFile != "-"
                             ? std::filesystem::absolute(outputFile).parent_path().string()
                             : scenarioBaseDir;
    json json = getScenario(inputFile, addBoundaries, noPlaceholders, baseDir);
    writeOutputJSON(outputFile, json);
}

void dumpFile(const std ::string &inputFile, const std::string &outputFile) {
    json json = getFile(inputFile);
    writeOutputJSON(outputFile, json);
}

void getConstant(const std::string &inputFile, uint32_t index,
                 const std::function<void(const uint8_t *, size_t)> &callback) {
    MemoryMap mapped = mapFile(inputFile);
    std::unique_ptr<HeaderDecoder> headerDecoder = parseHeader(mapped.data(), static_cast<uint64_t>(mapped.size()));

    const auto constantsOffset = headerDecoder->GetConstantsOffset();
    const auto constantsSize = headerDecoder->GetConstantsSize();
    std::unique_ptr<ConstantDecoder> decoder =
        CreateConstantDecoder(mappedRangeOrThrow(mapped, constantsOffset, constantsSize), constantsSize);
    if (decoder == nullptr) {
        throw std::runtime_error("Invalid constant section");
    }

    if (index >= decoder->size()) {
        throw std::runtime_error("Constant index " + std::to_string(index) +
                                 " out of bounds. Number of constants: " + std::to_string(decoder->size()));
    }

    const auto data = decoder->getConstant(index);
    callback(data.data(), data.size());
}

json getScenario(const std::string &inputFile, bool addBoundaries, bool noPlaceholders) {
    return getScenario(inputFile, addBoundaries, noPlaceholders, "");
}

json getScenario(const std::string &inputFile, bool addBoundaries, bool noPlaceholders,
                 const std::string &scenarioBaseDir) {
    auto graphPath = std::filesystem::path(inputFile).filename();
    if (!scenarioBaseDir.empty()) {
        graphPath = std::filesystem::absolute(inputFile).lexically_normal().lexically_relative(
            std::filesystem::absolute(scenarioBaseDir).lexically_normal());
        if (graphPath.empty() || graphPath.is_absolute()) {
            throw std::runtime_error("Cannot make the VGF path relative to the scenario base directory");
        }
    }
    MemoryMap mapped = mapFile(inputFile);

    std::unique_ptr<HeaderDecoder> headerDecoder = parseHeader(mapped.data(), static_cast<uint64_t>(mapped.size()));

    std::vector<ScenarioBinding> bindings;
    std::vector<ScenarioGraphResource> graphResources;
    graphResources.emplace_back("vgf_graph_ref", graphPath.generic_string());

    const auto resourceOffset = headerDecoder->GetModelResourceTableOffset();
    const auto resourceSize = headerDecoder->GetModelResourceTableSize();
    std::unique_ptr<ModelResourceTableDecoder> modelResourceDecoder =
        CreateModelResourceTableDecoder(mappedRangeOrThrow(mapped, resourceOffset, resourceSize), resourceSize);
    if (modelResourceDecoder == nullptr) {
        throw std::runtime_error("Invalid model resource table");
    }
    const auto sequenceOffset = headerDecoder->GetModelSequenceTableOffset();
    const auto sequenceSize = headerDecoder->GetModelSequenceTableSize();
    std::unique_ptr<ModelSequenceTableDecoder> modelSequenceDecoder =
        CreateModelSequenceTableDecoder(mappedRangeOrThrow(mapped, sequenceOffset, sequenceSize), sequenceSize);
    if (modelSequenceDecoder == nullptr) {
        throw std::runtime_error("Invalid model sequeqnce table section");
    }

    std::vector<ScenarioTensorResource> tensorResources;
    std::vector<ScenarioBufferResource> bufferResources;
    BindingSlotArrayHandle seqInputsHandle = modelSequenceDecoder->getModelSequenceInputBindingSlotsHandle();
    uint32_t tensorInputIndex = 0;
    uint32_t bufferInputIndex = 0;
    for (uint32_t i = 0; i < modelSequenceDecoder->getBindingsSize(seqInputsHandle); ++i) {
        std::string uid = "input_" + std::to_string(i) + "_ref";
        bindings.emplace_back(uid, modelSequenceDecoder->getBindingSlotBinding(seqInputsHandle, i));
        uint32_t mrtIndex = modelSequenceDecoder->getBindingSlotMrtIndex(seqInputsHandle, i);
        requireIndexInBounds(mrtIndex, modelResourceDecoder->size(), "Model input", "MRT index", i);

        if (modelResourceDecoder->getCategory(mrtIndex) != ResourceCategory::INPUT) {
            throw std::runtime_error("VGF Input has a mismatched ResourceCategory");
        }

        std::string descTypeName = DescriptorTypeToString(modelResourceDecoder->getDescriptorType(mrtIndex));
        if (descTypeName == "VK_DESCRIPTOR_TYPE_TENSOR_ARM") {
            tensorResources.emplace_back(
                uid, "TEMPLATE_PATH_TENSOR_INPUT_" + std::to_string(tensorInputIndex), true,
                modelResourceDecoder->getVkFormat(mrtIndex), modelResourceDecoder->getTensorShape(mrtIndex),
                getScenarioBlockScaling(*modelResourceDecoder, mrtIndex, "TEMPLATE_PATH_TENSOR_INPUT_SCALE_",
                                        tensorInputIndex));
            ++tensorInputIndex;
        } else if (descTypeName == "VK_DESCRIPTOR_TYPE_STORAGE_BUFFER" ||
                   descTypeName == "VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER") {
            bufferResources.emplace_back(uid, "TEMPLATE_PATH_BUFFER_INPUT_" + std::to_string(bufferInputIndex++), true,
                                         modelResourceDecoder->getTensorShape(mrtIndex),
                                         modelResourceDecoder->getVkFormat(mrtIndex));
        } else {
            std::stringstream ss;
            ss << "Not implemented descriptor type support " << descTypeName
               << " for input resource when creating the scenario";
            throw std::runtime_error(ss.str());
        }
    }

    std::vector<std::string> outputs;
    BindingSlotArrayHandle seqOutputsHandle = modelSequenceDecoder->getModelSequenceOutputBindingSlotsHandle();
    uint32_t tensorOutputIndex = 0;
    uint32_t bufferOutputIndex = 0;
    for (uint32_t i = 0; i < modelSequenceDecoder->getBindingsSize(seqOutputsHandle); ++i) {
        std::string uid = "output_" + std::to_string(i) + "_ref";
        outputs.emplace_back(uid);
        bindings.emplace_back(uid, modelSequenceDecoder->getBindingSlotBinding(seqOutputsHandle, i));
        uint32_t mrtIndex = modelSequenceDecoder->getBindingSlotMrtIndex(seqOutputsHandle, i);
        requireIndexInBounds(mrtIndex, modelResourceDecoder->size(), "Model output", "MRT index", i);

        if (modelResourceDecoder->getCategory(mrtIndex) != ResourceCategory::OUTPUT) {
            throw std::runtime_error("VGF Output has a mismatched ResourceCategory");
        }

        std::string descTypeName = DescriptorTypeToString(modelResourceDecoder->getDescriptorType(mrtIndex));
        if (descTypeName == "VK_DESCRIPTOR_TYPE_TENSOR_ARM") {
            tensorResources.emplace_back(
                uid, "TEMPLATE_PATH_TENSOR_OUTPUT_" + std::to_string(tensorOutputIndex), false,
                modelResourceDecoder->getVkFormat(mrtIndex), modelResourceDecoder->getTensorShape(mrtIndex),
                getScenarioBlockScaling(*modelResourceDecoder, mrtIndex, "TEMPLATE_PATH_TENSOR_OUTPUT_SCALE_",
                                        tensorOutputIndex));
            ++tensorOutputIndex;
        } else if (descTypeName == "VK_DESCRIPTOR_TYPE_STORAGE_BUFFER" ||
                   descTypeName == "VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER") {
            bufferResources.emplace_back(uid, "TEMPLATE_PATH_BUFFER_OUTPUT_" + std::to_string(bufferOutputIndex++),
                                         false, modelResourceDecoder->getTensorShape(mrtIndex),
                                         modelResourceDecoder->getVkFormat(mrtIndex));
        } else {
            std::stringstream ss;
            ss << "Not implemented descriptor type support " << descTypeName
               << " for output resource when creating the scenario";
            throw std::runtime_error(ss.str());
        }
    }

    const auto modules = parseModuleTable(
        mappedRangeOrThrow(mapped, headerDecoder->GetModuleTableOffset(), headerDecoder->GetModuleTableSize()),
        headerDecoder->GetModuleTableSize());
    std::vector<ScenarioShaderSubstitutions> shaderSubstitutions;
    std::vector<ScenarioShaderResource> shaderResources;
    for (const auto &m : modules) {
        if (m.mType == ModuleType::COMPUTE && !m.mCodeAvailable) {
            std::string shaderRef = "shader_" + std::to_string(m.mIndex) + "_ref";
            shaderSubstitutions.emplace_back(shaderRef, std::string(m.mName));
            const std::string shaderType = m.mShaderType;
            const std::string shaderPathType = shaderType == "SPIR-V" ? "SPIRV" : shaderType;
            const std::string shaderPath = "TEMPLATE_PATH_SHADER_" + shaderPathType + "_" + std::to_string(m.mIndex);
            shaderResources.emplace_back(shaderRef, shaderPath, shaderType, m.mEntryPoint);
        }
    }

    std::vector<json> binaryResources;
    std::vector<json> dataGraphBinaries;
    for (uint32_t index = 0; index < modelSequenceDecoder->modelSequenceTableSize(); ++index) {
        const auto moduleIndex = modelSequenceDecoder->getSegmentModuleIndex(index);
        requireIndexInBounds(moduleIndex, modules.size(), "Segment", "module index", index);
        const auto &module = modules[moduleIndex];
        if (!module.mExternalDataGraphBinary) {
            continue;
        }
        if (modelSequenceDecoder->getSegmentType(index) != ModuleType::GRAPH || module.mType != ModuleType::GRAPH) {
            throw std::runtime_error("External data-graph binary segment must select a graph: " +
                                     std::to_string(index));
        }
        const std::string uid = "data_graph_binary_" + std::to_string(index) + "_ref";
        binaryResources.emplace_back(
            json{{"raw_data", {{"uid", uid}, {"src", "TEMPLATE_PATH_DATA_GRAPH_BINARY_" + std::to_string(index)}}}});
        dataGraphBinaries.emplace_back(json{{"segment_id", index}, {"binary_ref", uid}});
    }
    std::vector<json> commands;
    if (addBoundaries) {
        const Boundary boundary({});
        commands.emplace_back(boundary);
    }
    json dispatch = {
        {"bindings", bindings},
        {"shader_substitutions", shaderSubstitutions},
        {"graph_ref", "vgf_graph_ref"},
    };
    if (!dataGraphBinaries.empty()) {
        dispatch["data_graph_binaries"] = dataGraphBinaries;
    }
    commands.push_back(json{{"dispatch_graph", dispatch}});
    if (addBoundaries) {
        const Boundary boundary(outputs);
        commands.emplace_back(boundary);
    }

    json json;

    for (auto &graphResource : graphResources) {
        json["resources"].push_back(graphResource);
    }
    for (nlohmann::json resource : tensorResources) {
        if (noPlaceholders) {
            auto &tensor = resource["tensor"];
            tensor.erase("src");
            tensor.erase("dst");
        }
        json["resources"].push_back(std::move(resource));
    }
    for (nlohmann::json resource : bufferResources) {
        if (noPlaceholders) {
            resource["buffer"].erase("src");
            resource["buffer"].erase("dst");
        }
        json["resources"].push_back(std::move(resource));
    }
    for (auto &shaderResource : shaderResources) {
        json["resources"].push_back(shaderResource);
    }
    for (auto &binaryResource : binaryResources) {
        json["resources"].push_back(binaryResource);
    }
    json["commands"] = commands;

    return json;
}

json getFile(const std::string &inputFile) {
    MemoryMap mapped = mapFile(inputFile);

    std::unique_ptr<HeaderDecoder> headerDecoder = parseHeader(mapped.data(), static_cast<uint64_t>(mapped.size()));
    Header header(headerDecoder->GetMajor(), headerDecoder->GetMinor(), headerDecoder->GetPatch());

    const auto moduleOffset = headerDecoder->GetModuleTableOffset();
    const auto moduleSize = headerDecoder->GetModuleTableSize();
    const auto resourceOffset = headerDecoder->GetModelResourceTableOffset();
    const auto resourceSize = headerDecoder->GetModelResourceTableSize();
    const auto sequenceOffset = headerDecoder->GetModelSequenceTableOffset();
    const auto sequenceSize = headerDecoder->GetModelSequenceTableSize();
    const auto constantsOffset = headerDecoder->GetConstantsOffset();
    const auto constantsSize = headerDecoder->GetConstantsSize();

    const auto modules = parseModuleTable(mappedRangeOrThrow(mapped, moduleOffset, moduleSize), moduleSize);
    const auto resources =
        vgfutils::parseModelResourceTable(mappedRangeOrThrow(mapped, resourceOffset, resourceSize), resourceSize);
    const auto modelSequence =
        vgfutils::parseModelSequenceTable(mappedRangeOrThrow(mapped, sequenceOffset, sequenceSize), sequenceSize);
    const auto constants =
        vgfutils::parseConstantSection(mappedRangeOrThrow(mapped, constantsOffset, constantsSize), constantsSize);
    validateParsedReferences(modules, resources, modelSequence, constants);

    json json;
    json["header"] = header;
    json["modules"] = modules;
    json["resources"] = resources;
    json["model_sequence"] = modelSequence;
    json["constants"] = constants;

    return json;
}

} // namespace vgf_dump
} // namespace mlsdk
