/*
 * SPDX-FileCopyrightText: Copyright 2023-2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#include "vgf/decoder.hpp"

#include "constant.hpp"
#include "header.hpp"
#include "internal_logging.hpp"
#include "internal_types.hpp"
#include "utils.hpp"
#include "vgf_generated.h"

#define VGFLIB_VK_HELPERS
#include <vgf/vulkan_helpers.generated.hpp>

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstring>
#include <limits>
#include <optional>
#include <tuple>
#include <type_traits>

namespace mlsdk::vgflib {
namespace {

template <typename T> inline T ReadBytesAs(const void *const baseAddr, size_t offset) {
    static_assert(std::is_trivially_copyable_v<T>, "ReadBytesAs requires a trivially copyable type");
    const auto *bytes = static_cast<const uint8_t *>(baseAddr) + offset;
    T value{};
    std::memcpy(&value, bytes, sizeof(T));
    return value;
}

FourCCValue ReadFourCC(const void *const baseAddr, size_t offset) {
    const auto *bytes = static_cast<const char *>(baseAddr) + offset;
    return FourCC(bytes[0], bytes[1], bytes[2], bytes[3]);
}

bool validateSectionsSizesInHeader(const HeaderDecoder &headerDecoder, uint64_t fileSize) {
    auto within = [fileSize](uint64_t offset, uint64_t size) {
        if (offset > fileSize) {
            return false;
        }
        const uint64_t remaining = fileSize - offset;
        return (size <= remaining);
    };

    const uint64_t moduleOffset = headerDecoder.GetModuleTableOffset();
    const uint64_t moduleSize = headerDecoder.GetModuleTableSize();
    const uint64_t sequenceOffset = headerDecoder.GetModelSequenceTableOffset();
    const uint64_t sequenceSize = headerDecoder.GetModelSequenceTableSize();
    const uint64_t resourceOffset = headerDecoder.GetModelResourceTableOffset();
    const uint64_t resourceSize = headerDecoder.GetModelResourceTableSize();
    const uint64_t constantOffset = headerDecoder.GetConstantsOffset();
    const uint64_t constantSize = headerDecoder.GetConstantsSize();

    if (!within(moduleOffset, moduleSize) || !within(sequenceOffset, sequenceSize) ||
        !within(resourceOffset, resourceSize) || !within(constantOffset, constantSize)) {
        logging::error("section bounds invalid (module " + std::to_string(moduleOffset) + "+" +
                       std::to_string(moduleSize) + ", sequence " + std::to_string(sequenceOffset) + "+" +
                       std::to_string(sequenceSize) + ", resource " + std::to_string(resourceOffset) + "+" +
                       std::to_string(resourceSize) + ", constant " + std::to_string(constantOffset) + "+" +
                       std::to_string(constantSize) + ", fileSize " + std::to_string(fileSize) + ")");
        return false;
    }
    return true;
}

bool validateSectionAlignmentsInHeader(const HeaderDecoder &headerDecoder) {
    constexpr FormatVersion ALIGNED_SECTION_VERSION{0, 4, 3};
    const auto version = headerDecoder.GetVersion();
    if (std::tie(version.major, version.minor, version.patch) <
        std::tie(ALIGNED_SECTION_VERSION.major, ALIGNED_SECTION_VERSION.minor, ALIGNED_SECTION_VERSION.patch)) {
        return true;
    }

    const auto isAligned = [](uint64_t offset) { return offset % VGF_SECTION_ALIGNMENT_VALUE == 0; };
    if (!isAligned(headerDecoder.GetModuleTableOffset()) || !isAligned(headerDecoder.GetModelSequenceTableOffset()) ||
        !isAligned(headerDecoder.GetModelResourceTableOffset()) || !isAligned(headerDecoder.GetConstantsOffset())) {
        logging::error("section alignment invalid (alignment=" + std::to_string(VGF_SECTION_ALIGNMENT_VALUE) + ")");
        return false;
    }
    return true;
}

// FlatBuffers uses 32-bit offsets; cap verification to what the format can encode and what the platform can address.
constexpr uint64_t maxFlatbufferBytes() {
    constexpr auto UOFFSET_MAX = static_cast<uint64_t>(std::numeric_limits<flatbuffers::uoffset_t>::max());
    return std::min<uint64_t>(SIZE_MAX_VALUE, UOFFSET_MAX);
}

template <class T> constexpr std::string_view verifyTypeName() {
    static_assert(!std::is_same_v<T, T>, "verifyTypeName not defined for this table type");
    return {};
}
template <> constexpr std::string_view verifyTypeName<VGF::ConstantSection>() { return "VerifyLegacyConstant"; }
template <> constexpr std::string_view verifyTypeName<VGF::ModuleTable>() { return "VerifyModuleTable"; }
template <> constexpr std::string_view verifyTypeName<VGF::ModelSequenceTable>() { return "VerifyModelSequenceTable"; }
template <> constexpr std::string_view verifyTypeName<VGF::ModelResourceTable>() { return "VerifyModelResourceTable"; }

ModuleType fromVGF(VGF::ModuleType type) {
    switch (type) {
    case VGF::ModuleType::ModuleType_COMPUTE:
        return ModuleType::COMPUTE;
    case VGF::ModuleType::ModuleType_GRAPH:
        return ModuleType::GRAPH;
    default:
        assert(false && "unknown Moduletype");
        return ModuleType::COMPUTE;
    }
}

ResourceCategory fromVGF(VGF::ResourceCategory category) {
    switch (category) {
    case VGF::ResourceCategory::ResourceCategory_INPUT:
        return ResourceCategory::INPUT;
    case VGF::ResourceCategory::ResourceCategory_OUTPUT:
        return ResourceCategory::OUTPUT;
    case VGF::ResourceCategory::ResourceCategory_INTERMEDIATE:
        return ResourceCategory::INTERMEDIATE;
    case VGF::ResourceCategory::ResourceCategory_CONSTANT:
        return ResourceCategory::CONSTANT;
    default:
        assert(false && "unknown ResourceCategory");
        return ResourceCategory::INPUT;
    }
}

ScaleFormat fromVGF(VGF::ScaleFormat format) {
    switch (format) {
    case VGF::ScaleFormat_E8M0:
        return ScaleFormat::E8M0;
    default:
        assert(false && "unknown ScaleFormat");
        return ScaleFormat::E8M0;
    }
}

constexpr FourCCValue OldMagicAsFourCC() {
    auto v = HEADER_MAGIC_VALUE_OLD;

    auto toChar = [](const uint32_t val, uint32_t shift) {
        uint32_t a = (val >> shift) & 255;
        return static_cast<char>(a);
    };

    return FourCC(toChar(v, 0), toChar(v, 8), toChar(v, 16), toChar(v, 24));
}

std::string_view ToStringView(const flatbuffers::String *string) {
    if (string == nullptr) {
        return {};
    }
    return std::string_view{string->c_str()};
}

template <class T> bool VerifyImpl(const void *data, const uint64_t size) {
    constexpr auto TYPE_NAME = verifyTypeName<T>();

    if (data == nullptr) {
        logging::error(std::string{TYPE_NAME} + ": data is null");
        return false;
    }

    const uint64_t maxBytes = maxFlatbufferBytes();
    if (size > maxBytes) {
        logging::error(std::string{TYPE_NAME} + ": size out of bounds (size=" + std::to_string(size) +
                       ", max=" + std::to_string(maxBytes) + ")");
        return false;
    }

    if (size < sizeof(flatbuffers::uoffset_t)) {
        logging::error(std::string{TYPE_NAME} + ": size smaller than header (size=" + std::to_string(size) + ")");
        return false;
    }

    if (reinterpret_cast<uintptr_t>(data) % alignof(flatbuffers::uoffset_t) != 0) {
        logging::error(std::string{TYPE_NAME} +
                       ": data alignment invalid (alignment=" + std::to_string(alignof(flatbuffers::uoffset_t)) + ")");
        return false;
    }

    flatbuffers::Verifier verifier(static_cast<const uint8_t *>(data), static_cast<size_t>(size));
    if (!verifier.VerifyBuffer<T>()) {
        logging::error(std::string{TYPE_NAME} + ": verification failed");
        return false;
    }
    return true;
}

template <class T> bool VerifySemantic(const T *) { return true; }

template <> bool VerifySemantic<VGF::ModelSequenceTable>(const VGF::ModelSequenceTable *modelSequenceTable) {
    const auto *segments = modelSequenceTable->segments();
    if (segments == nullptr) {
        return true;
    }

    for (flatbuffers::uoffset_t i = 0; i < segments->size(); ++i) {
        const auto *segment = segments->Get(i);
        if (segment == nullptr) {
            continue;
        }

        const auto *dispatchShape = segment->dispatch_shape();
        if (dispatchShape != nullptr && dispatchShape->size() != 3) {
            logging::error("VerifyModelSequenceTable: SegmentInfo.dispatch_shape must contain 3 elements at index " +
                           std::to_string(i));
            return false;
        }
    }

    return true;
}

template <> bool VerifySemantic<VGF::ModelResourceTable>(const VGF::ModelResourceTable *modelResourceTable) {
    constexpr EncodedDescriptorType TENSOR_DESCRIPTOR_TYPE = 1000460000; // VK_DESCRIPTOR_TYPE_TENSOR_ARM
    const auto *entries = modelResourceTable->mrt_entry();
    if (entries == nullptr) {
        return true;
    }

    for (flatbuffers::uoffset_t i = 0; i < entries->size(); ++i) {
        const auto *entry = entries->Get(i);
        const auto *extraConfig = entry == nullptr ? nullptr : entry->extra_config();
        const auto *scaledConfig = extraConfig == nullptr ? nullptr : extraConfig->scaled_tensor_config();
        if (scaledConfig == nullptr) {
            continue;
        }
        if (entry->category() != VGF::ResourceCategory_CONSTANT &&
            entry->vk_descriptor_type() != TENSOR_DESCRIPTOR_TYPE) {
            logging::error("VerifyModelResourceTable: scaled tensor config requires a tensor resource at index " +
                           std::to_string(i));
            return false;
        }
        const auto *blockShape = scaledConfig->block_shape();
        if (blockShape == nullptr || blockShape->empty() ||
            std::any_of(blockShape->begin(), blockShape->end(), [](uint32_t dim) { return dim == 0; })) {
            logging::error("VerifyModelResourceTable: scaled tensor block shape must contain positive dimensions at "
                           "index " +
                           std::to_string(i));
            return false;
        }
        const auto *tensorShape = entry->description() == nullptr ? nullptr : entry->description()->shape();
        if (tensorShape == nullptr || blockShape->size() > tensorShape->size()) {
            logging::error("VerifyModelResourceTable: scaled tensor block shape has more dimensions than the tensor "
                           "at index " +
                           std::to_string(i));
            return false;
        }
        for (flatbuffers::uoffset_t blockIndex = 0; blockIndex < blockShape->size(); ++blockIndex) {
            const int64_t tensorDim = tensorShape->Get(tensorShape->size() - blockShape->size() + blockIndex);
            if (tensorDim != -1 &&
                (tensorDim <= 0 || static_cast<uint64_t>(tensorDim) % blockShape->Get(blockIndex) != 0)) {
                logging::error("VerifyModelResourceTable: scaled tensor block shape must divide the innermost tensor "
                               "dimensions at index " +
                               std::to_string(i));
                return false;
            }
        }
        if (scaledConfig->scale_format() != VGF::ScaleFormat_E8M0) {
            logging::error("VerifyModelResourceTable: unsupported scaled tensor scale format at index " +
                           std::to_string(i));
            return false;
        }
        const auto valueFormat = static_cast<FormatType>(entry->vk_format());
        if (!isSupportedScaledTensorValueFormat(valueFormat)) {
            logging::error("VerifyModelResourceTable: unsupported scaled tensor value format: " +
                           FormatTypeToName(valueFormat) + " with E8M0 at index " + std::to_string(i));
            return false;
        }
    }

    return true;
}

const char *getConstantSectionVersion(const void *data) {
    return static_cast<const char *>(data) + CONSTANT_SECTION_VERSION_OFFSET;
}

bool hasConstantSectionVersion(const void *data) {
    return std::memcmp(getConstantSectionVersion(data), &CONSTANT_SECTION_VERSION[0], CONSTANT_SECTION_VERSION_SIZE) ==
           0;
}

} // namespace

// Header Decoder
class HeaderDecoderImpl : public HeaderDecoder {
  public:
    static std::unique_ptr<HeaderDecoderImpl> Create(const void *const data, uint64_t headerSize, uint64_t fileSize) {
        if (data == nullptr) {
            return nullptr;
        }
        if (headerSize != HeaderSize()) {
            logging::error("Header size is not the expected size");
            return nullptr;
        }
        if (fileSize < HeaderSize()) {
            logging::error("File size is smaller than the header size");
            return nullptr;
        }
        auto decoder = std::unique_ptr<HeaderDecoderImpl>(new HeaderDecoderImpl(data));
        if (!_verify(decoder.get(), fileSize)) {
            return nullptr;
        }
        return decoder;
    }

    static HeaderDecoderImpl *CreateInPlace(const void *const data, uint64_t headerSize, uint64_t fileSize,
                                            void *decoderMem) {
        assert(decoderMem != nullptr && "decoderMem is null");
        if (data == nullptr) {
            return nullptr;
        }
        if (headerSize != HeaderSize()) {
            logging::error("Header size is not the expected size");
            return nullptr;
        }
        if (fileSize < HeaderSize()) {
            logging::error("File size is smaller than the header size");
            return nullptr;
        }
        auto *decoder = new (decoderMem) HeaderDecoderImpl(data);
        if (!_verify(decoder, fileSize)) {
            decoder->~HeaderDecoderImpl();
            return nullptr;
        }
        return decoder;
    }

    [[nodiscard]] bool IsLatestVersion() const override {
        return IsValid() && GetMajor() == HEADER_MAJOR_VERSION_VALUE && GetMinor() == HEADER_MINOR_VERSION_VALUE &&
               GetPatch() == HEADER_PATCH_VERSION_VALUE;
    }

    [[nodiscard]] FormatVersion GetVersion() const override { return {GetMajor(), GetMinor(), GetPatch()}; }

    [[nodiscard]] bool IsValid() const override {
        const FourCCValue magic = ReadFourCC(header_, HEADER_MAGIC_OFFSET);
        return magic == HEADER_MAGIC_VALUE || magic == OldMagicAsFourCC();
    }

    [[nodiscard]] uint16_t GetEncoderVulkanHeadersVersion() const override {
        return ReadBytesAs<uint16_t>(header_, HEADER_VK_HEADER_VERSION_OFFSET);
    }

    [[nodiscard]] bool CheckVersion() const override {
        return IsValid() && GetMajor() == HEADER_MAJOR_VERSION_VALUE && GetMinor() <= HEADER_MINOR_VERSION_VALUE;
    }

    [[nodiscard]] uint8_t GetMajor() const override {
        return ReadBytesAs<uint8_t>(header_, HEADER_VERSION_OFFSET + offsetof(FormatVersion, major));
    }
    [[nodiscard]] uint8_t GetMinor() const override {
        return ReadBytesAs<uint8_t>(header_, HEADER_VERSION_OFFSET + offsetof(FormatVersion, minor));
    }
    [[nodiscard]] uint8_t GetPatch() const override {
        return ReadBytesAs<uint8_t>(header_, HEADER_VERSION_OFFSET + offsetof(FormatVersion, patch));
    }

    [[nodiscard]] uint64_t GetModuleTableSize() const override {
        return ReadBytesAs<uint64_t>(header_, HEADER_MODULE_SECTION_SIZE_OFFSET);
    }
    [[nodiscard]] uint64_t GetModuleTableOffset() const override {
        return ReadBytesAs<uint64_t>(header_, HEADER_MODULE_SECTION_OFFSET_OFFSET);
    }
    [[nodiscard]] uint64_t GetModelSequenceTableSize() const override {
        return ReadBytesAs<uint64_t>(header_, HEADER_MODEL_SEQUENCE_SECTION_SIZE_OFFSET);
    }
    [[nodiscard]] uint64_t GetModelSequenceTableOffset() const override {
        return ReadBytesAs<uint64_t>(header_, HEADER_MODEL_SEQUENCE_SECTION_OFFSET_OFFSET);
    }
    [[nodiscard]] uint64_t GetModelResourceTableSize() const override {
        return ReadBytesAs<uint64_t>(header_, HEADER_MODEL_RESOURCE_SECTION_SIZE_OFFSET);
    }
    [[nodiscard]] uint64_t GetModelResourceTableOffset() const override {
        return ReadBytesAs<uint64_t>(header_, HEADER_MODEL_RESOURCE_SECTION_OFFSET_OFFSET);
    }
    [[nodiscard]] uint64_t GetConstantsSize() const override {
        return ReadBytesAs<uint64_t>(header_, HEADER_CONSTANT_SECTION_SIZE_OFFSET);
    }
    [[nodiscard]] uint64_t GetConstantsOffset() const override {
        return ReadBytesAs<uint64_t>(header_, HEADER_CONSTANT_SECTION_OFFSET_OFFSET);
    }

  private:
    [[nodiscard]] static bool _verify(HeaderDecoderImpl *decoder, uint64_t fileSize) {
        if (!decoder->IsValid() || !decoder->CheckVersion()) {
            logging::error("Header failed validation");
            return false;
        }
        if (!validateSectionsSizesInHeader(*decoder, fileSize)) {
            return false;
        }
        if (!validateSectionAlignmentsInHeader(*decoder)) {
            return false;
        }
        return true;
    }

    explicit HeaderDecoderImpl(const void *const data) : header_(data) {}

    const void *const header_;
};

size_t HeaderSize() { return HEADER_HEADER_SIZE_VALUE; }
size_t HeaderDecoderSize() { return sizeof(HeaderDecoderImpl); }

std::unique_ptr<HeaderDecoder> CreateHeaderDecoder(const void *const data, uint64_t headerSize, uint64_t fileSize) {
    return HeaderDecoderImpl::Create(data, headerSize, fileSize);
}

HeaderDecoder *CreateHeaderDecoderInPlace(const void *const data, uint64_t headerSize, uint64_t fileSize,
                                          void *decoderMem) {
    return HeaderDecoderImpl::CreateInPlace(data, headerSize, fileSize, decoderMem);
}

// Module Table decoder
class ModuleTableDecoderImpl : public ModuleTableDecoder {
  public:
    explicit ModuleTableDecoderImpl(const void *const data, uint64_t size)
        : moduleTable_(flatbuffers::GetRoot<const VGF::ModuleTable>(data)) {
        (void)size;
    }

    [[nodiscard]] size_t size() const override {
        const auto *modules = moduleTable_->modules();
        return modules == nullptr ? 0 : modules->size();
    }

    [[nodiscard]] ModuleType getModuleType(uint32_t idx) const override { return fromVGF(getModuleAt(idx)->type()); }

    [[nodiscard]] std::string_view getModuleName(uint32_t idx) const override {
        return ToStringView(getModuleAt(idx)->name());
    }

    [[nodiscard]] bool hasSPIRV(uint32_t idx) const override {
        logging::warning("hasSPIRV is deprecated use isSPIRV instead");
        return isSPIRV(idx);
    }

    [[nodiscard]] bool isSPIRV(uint32_t idx) const override {
        return VGF::ModuleCode_SPIRV == getModuleAt(idx)->code_type();
    }

    [[nodiscard]] bool hasSPIRVCode(uint32_t idx) const override {
        const VGF::SPIRV *spirv = getModuleAt(idx)->code_as_SPIRV();
        return spirv != nullptr && spirv->words() != nullptr && !spirv->words()->empty();
    }

    [[nodiscard]] bool isGLSL(uint32_t idx) const override {
        return VGF::ModuleCode_GLSL == getModuleAt(idx)->code_type();
    }

    [[nodiscard]] bool hasGLSLCode(uint32_t idx) const override {
        const VGF::GLSL *glsl = getModuleAt(idx)->code_as_GLSL();
        return glsl != nullptr && glsl->code() != nullptr && !glsl->code()->empty();
    }

    [[nodiscard]] bool isHLSL(uint32_t idx) const override {
        return VGF::ModuleCode_HLSL == getModuleAt(idx)->code_type();
    }

    [[nodiscard]] bool hasHLSLCode(uint32_t idx) const override {
        const VGF::HLSL *hlsl = getModuleAt(idx)->code_as_HLSL();
        return hlsl != nullptr && hlsl->code() != nullptr && !hlsl->code()->empty();
    }

    [[nodiscard]] bool isExternalDataGraphBinary(uint32_t idx) const override {
        return VGF::ModuleCode_ExternalDataGraphBinary == getModuleAt(idx)->code_type();
    }

    [[nodiscard]] std::string_view getModuleEntryPoint(uint32_t idx) const override {
        return ToStringView(getModuleAt(idx)->entry_point());
    }

    [[nodiscard]] DataView<uint32_t> getModuleCode(uint32_t idx) const override {
        logging::warning("getModuleCode is deprecated use getSPIRVModuleCode instead");
        return getSPIRVModuleCode(idx);
    }

    [[nodiscard]] DataView<uint32_t> getSPIRVModuleCode(uint32_t idx) const override {
        const VGF::SPIRV *spirv = getModuleAt(idx)->code_as_SPIRV();
        if ((spirv != nullptr) && (spirv->words() != nullptr)) {
            return {spirv->words()->data(), spirv->words()->size()};
        }
        logging::warning("Trying to fetch non-existing SPIR-V code");
        return {};
    }

    [[nodiscard]] std::string_view getGLSLModuleCode(uint32_t idx) const override {
        const VGF::GLSL *glsl = getModuleAt(idx)->code_as_GLSL();
        if (glsl != nullptr && glsl->code() != nullptr) {
            return std::string_view{glsl->code()->data(), glsl->code()->size()};
        }
        logging::warning("Trying to fetch non-existing GLSL code");
        return {};
    }

    [[nodiscard]] std::string_view getHLSLModuleCode(uint32_t idx) const override {
        const VGF::HLSL *hlsl = getModuleAt(idx)->code_as_HLSL();
        if (hlsl != nullptr && hlsl->code() != nullptr) {
            return std::string_view{hlsl->code()->data(), hlsl->code()->size()};
        }
        logging::warning("Trying to fetch non-existing HLSL code");
        return {};
    }

  private:
    [[nodiscard]] const VGF::Module *getModuleAt(uint32_t idx) const {
        const auto *modules = moduleTable_->modules();
        assert(modules && "no modules found");
        return modules->Get(idx);
    }

    const VGF::ModuleTable *moduleTable_;
};

size_t ModuleTableDecoderSize() { return sizeof(ModuleTableDecoderImpl); }

std::unique_ptr<ModuleTableDecoder> CreateModuleTableDecoder(const void *const data, const uint64_t size) {
    assert(data != nullptr && "data is null");
    if (!VerifyImpl<VGF::ModuleTable>(data, size)) {
        logging::error("Module table could not be decoded safely");
        return nullptr;
    }
    return std::make_unique<ModuleTableDecoderImpl>(data, size);
}

ModuleTableDecoder *CreateModuleTableDecoderInPlace(const void *const data, const uint64_t size, void *decoderMem) {
    assert(data != nullptr && "data is null");
    assert(decoderMem != nullptr && "decoderMem is null");
    if (!VerifyImpl<VGF::ModuleTable>(data, size)) {
        logging::error("Module table could not be decoded safely");
        return nullptr;
    }
    return new (decoderMem) ModuleTableDecoderImpl(data, size);
}

namespace {
const flatbuffers::Vector<flatbuffers::Offset<VGF::BindingSlot>> *FromHandle(BindingSlotArrayHandle handle) {
    return reinterpret_cast<const flatbuffers::Vector<flatbuffers::Offset<VGF::BindingSlot>> *>(handle);
}

BindingSlotArrayHandle ToHandle(const flatbuffers::Vector<flatbuffers::Offset<VGF::BindingSlot>> *ptr) {
    return reinterpret_cast<BindingSlotArrayHandle>(ptr);
}

const flatbuffers::Vector<flatbuffers::Offset<flatbuffers::String>> *FromHandle(NameArrayHandle handle) {
    return reinterpret_cast<const flatbuffers::Vector<flatbuffers::Offset<flatbuffers::String>> *>(handle);
}

NameArrayHandle ToHandle(const flatbuffers::Vector<flatbuffers::Offset<flatbuffers::String>> *ptr) {
    return reinterpret_cast<NameArrayHandle>(ptr);
}

const flatbuffers::Vector<flatbuffers::Offset<VGF::PushConstantRange>> *FromHandle(PushConstantRangeHandle handle) {
    return reinterpret_cast<const flatbuffers::Vector<flatbuffers::Offset<VGF::PushConstantRange>> *>(handle);
}

PushConstantRangeHandle ToHandle(const flatbuffers::Vector<flatbuffers::Offset<VGF::PushConstantRange>> *ptr) {
    return reinterpret_cast<PushConstantRangeHandle>(ptr);
}

const VGF::SegmentInfo *FromHandle(GraphConstantBindingArrayHandle handle) {
    return reinterpret_cast<const VGF::SegmentInfo *>(handle);
}

GraphConstantBindingArrayHandle ToHandle(const VGF::SegmentInfo *ptr) {
    return reinterpret_cast<GraphConstantBindingArrayHandle>(ptr);
}

const VGF::SamplerConfig *FromHandle(SamplerConfigHandle handle) {
    return reinterpret_cast<const VGF::SamplerConfig *>(handle);
}

SamplerConfigHandle ToHandle(const VGF::SamplerConfig *ptr) { return reinterpret_cast<SamplerConfigHandle>(ptr); }

const VGF::ScaledTensorConfig *FromHandle(ScaledTensorConfigHandle handle) {
    return reinterpret_cast<const VGF::ScaledTensorConfig *>(handle);
}

ScaledTensorConfigHandle ToHandle(const VGF::ScaledTensorConfig *ptr) {
    return reinterpret_cast<ScaledTensorConfigHandle>(ptr);
}

} // namespace

// Model Sequence Table Decoder
class ModelSequenceTableDecoderImpl : public ModelSequenceTableDecoder {
  public:
    explicit ModelSequenceTableDecoderImpl(const void *const data, uint64_t size)
        : modelSequenceTable_(flatbuffers::GetRoot<const VGF::ModelSequenceTable>(data)) {
        (void)size;
    }

    [[nodiscard]] size_t modelSequenceTableSize() const override {
        const auto *segments = modelSequenceTable_->segments();
        return segments == nullptr ? 0 : segments->size();
    }

    [[nodiscard]] size_t getSegmentDescriptorSetInfosSize(uint32_t segmentIdx) const override {
        const auto *descriptors = getSegmentAt(segmentIdx)->set_infos();
        return descriptors == nullptr ? 0 : descriptors->size();
    }

    [[nodiscard]] uint32_t getSegmentDescriptorSetIndex(uint32_t segmentIdx, uint32_t descIdx) const override {
        const auto *descriptorSetInfo = getDescriptorAt(getSegmentAt(segmentIdx), descIdx);
        const uint32_t setIndex = descriptorSetInfo->set_index();
        if (setIndex != std::numeric_limits<uint32_t>::max()) {
            return setIndex;
        }
        // Legacy encoding did not include explicit descriptor set ids; use
        // descriptor position as a backward-compatible fallback.
        return descIdx;
    }

    [[nodiscard]] DataView<uint32_t> getSegmentConstantIndexes(uint32_t segmentIdx) const override {
        const auto *constants = getSegmentAt(segmentIdx)->constants();
        if (constants == nullptr) {
            return {};
        }
        return {constants->data(), constants->size()};
    }

    [[nodiscard]] GraphConstantBindingArrayHandle getSegmentConstantBindingsHandle(uint32_t segmentIdx) const override {
        return ToHandle(getSegmentAt(segmentIdx));
    }

    [[nodiscard]] size_t getGraphConstantBindingsSize(GraphConstantBindingArrayHandle handle) const override {
        const auto *segment = FromHandle(handle);
        if (segment == nullptr) {
            return 0;
        }

        const auto *constantBindings = segment->constant_bindings();
        if (constantBindings != nullptr) {
            return constantBindings->size();
        }

        const auto *constants = segment->constants();
        return constants == nullptr ? 0 : constants->size();
    }

    [[nodiscard]] GraphConstantBinding getGraphConstantBinding(GraphConstantBindingArrayHandle handle,
                                                               uint32_t bindingIdx) const override {
        const auto *segment = FromHandle(handle);
        assert(segment != nullptr && "no graph constant bindings found");

        const auto *constantBindings = segment->constant_bindings();
        if (constantBindings != nullptr) {
            const auto *binding = constantBindings->Get(bindingIdx);
            return {binding->graph_constant_id(), binding->constant_table_index()};
        }

        const auto *constants = segment->constants();
        assert(constants != nullptr && "no graph constant bindings found");
        const auto constantIndex = constants->Get(bindingIdx);
        return {constantIndex, constantIndex};
    }

    [[nodiscard]] DataView<uint32_t> getSegmentDispatchShape(uint32_t segmentIdx) const override {
        const auto *dispatchShape = getSegmentAt(segmentIdx)->dispatch_shape();
        if (dispatchShape == nullptr) {
            return {};
        }
        return {dispatchShape->data(), dispatchShape->size()};
    }

    [[nodiscard]] BindingSlotArrayHandle getDescriptorBindingSlotsHandle(uint32_t segmentIdx,
                                                                         uint32_t descIdx) const override {
        return ToHandle(getDescriptorAt(getSegmentAt(segmentIdx), descIdx)->bindings());
    }

    [[nodiscard]] BindingSlotArrayHandle getSegmentInputBindingSlotsHandle(uint32_t segmentIdx) const override {
        return ToHandle(getSegmentAt(segmentIdx)->inputs());
    }

    [[nodiscard]] BindingSlotArrayHandle getSegmentOutputBindingSlotsHandle(uint32_t segmentIdx) const override {
        return ToHandle(getSegmentAt(segmentIdx)->outputs());
    }

    [[nodiscard]] BindingSlotArrayHandle getModelSequenceInputBindingSlotsHandle() const override {
        return ToHandle(modelSequenceTable_->inputs());
    }

    [[nodiscard]] BindingSlotArrayHandle getModelSequenceOutputBindingSlotsHandle() const override {
        return ToHandle(modelSequenceTable_->outputs());
    }

    [[nodiscard]] size_t getBindingsSize(BindingSlotArrayHandle handle) const override {
        if (handle == nullptr) {
            return 0;
        }
        return FromHandle(handle)->size();
    }

    uint32_t getBindingSlotBinding(BindingSlotArrayHandle handle, uint32_t slotIdx) const override {
        return FromHandle(handle)->Get(slotIdx)->binding();
    }

    uint32_t getBindingSlotMrtIndex(BindingSlotArrayHandle handle, uint32_t slotIdx) const override {
        return FromHandle(handle)->Get(slotIdx)->mrt_index();
    }

    PushConstantRangeHandle getSegmentPushConstRange(uint32_t segmentIdx) const override {
        return ToHandle(getSegmentAt(segmentIdx)->push_constant_ranges());
    }

    [[nodiscard]] NameArrayHandle getModelSequenceInputNamesHandle() const override {
        return ToHandle(modelSequenceTable_->input_names());
    }

    [[nodiscard]] NameArrayHandle getModelSequenceOutputNamesHandle() const override {
        return ToHandle(modelSequenceTable_->output_names());
    }

    [[nodiscard]] size_t getNamesSize(NameArrayHandle handle) const override {
        if (handle == nullptr) {
            return 0;
        }
        return FromHandle(handle)->size();
    }

    [[nodiscard]] std::string_view getName(NameArrayHandle handle, uint32_t nameIdx) const override {
        return std::string_view{FromHandle(handle)->Get(nameIdx)->c_str()};
    }

    [[nodiscard]] size_t getPushConstRangesSize(PushConstantRangeHandle handle) const override {
        if (handle == nullptr) {
            return 0;
        }
        return FromHandle(handle)->size();
    }

    [[nodiscard]] uint32_t getPushConstRangeStageFlags(PushConstantRangeHandle handle,
                                                       uint32_t rangeIdx) const override {
        return FromHandle(handle)->Get(rangeIdx)->stage_flags();
    }

    [[nodiscard]] uint32_t getPushConstRangeOffset(PushConstantRangeHandle handle, uint32_t rangeIdx) const override {
        return FromHandle(handle)->Get(rangeIdx)->offset();
    }

    [[nodiscard]] uint32_t getPushConstRangeSize(PushConstantRangeHandle handle, uint32_t rangeIdx) const override {
        return FromHandle(handle)->Get(rangeIdx)->size();
    }

    [[nodiscard]] ModuleType getSegmentType(uint32_t segmentIdx) const override {
        return fromVGF(getSegmentAt(segmentIdx)->type());
    }

    [[nodiscard]] std::string_view getSegmentName(uint32_t segmentIdx) const override {
        return ToStringView(getSegmentAt(segmentIdx)->name());
    }

    [[nodiscard]] uint32_t getSegmentModuleIndex(uint32_t segmentIdx) const override {
        return getSegmentAt(segmentIdx)->module_index();
    }

  private:
    [[nodiscard]] const VGF::SegmentInfo *getSegmentAt(uint32_t segmentIdx) const {
        const auto *segments = modelSequenceTable_->segments();
        assert(segments && "no segment found at given index");
        return segments->Get(segmentIdx);
    }

    static const VGF::DescriptorSetInfo *getDescriptorAt(const VGF::SegmentInfo *segment, uint32_t segmentIdx) {
        const auto *descriptors = segment->set_infos();
        assert(descriptors && "no descriptor found at given index");
        return descriptors->Get(segmentIdx);
    }

    const VGF::ModelSequenceTable *modelSequenceTable_;
};

size_t ModelSequenceTableDecoderSize() { return sizeof(ModelSequenceTableDecoderImpl); }

std::unique_ptr<ModelSequenceTableDecoder> CreateModelSequenceTableDecoder(const void *const data,
                                                                           const uint64_t size) {
    assert(data != nullptr && "data is null");
    if (!VerifyImpl<VGF::ModelSequenceTable>(data, size)) {
        logging::error("Model sequence table could not be decoded safely");
        return nullptr;
    }
    if (!VerifySemantic(flatbuffers::GetRoot<const VGF::ModelSequenceTable>(data))) {
        logging::error("Model sequence table could not be decoded safely");
        return nullptr;
    }
    return std::make_unique<ModelSequenceTableDecoderImpl>(data, size);
}

ModelSequenceTableDecoder *CreateModelSequenceTableDecoderInPlace(const void *const data, const uint64_t size,
                                                                  void *decoderMem) {
    assert(data != nullptr && "data is null");
    assert(decoderMem != nullptr && "decoderMem is null");
    if (!VerifyImpl<VGF::ModelSequenceTable>(data, size)) {
        logging::error("Model sequence table could not be decoded safely");
        return nullptr;
    }
    if (!VerifySemantic(flatbuffers::GetRoot<const VGF::ModelSequenceTable>(data))) {
        logging::error("Model sequence table could not be decoded safely");
        return nullptr;
    }
    return new (decoderMem) ModelSequenceTableDecoderImpl(data, size);
}

// Model Resource Table Decoder
class ModelResourceTableDecoderImpl : public ModelResourceTableDecoder {
  public:
    explicit ModelResourceTableDecoderImpl(const void *const data, uint64_t size)
        : modelRecTable_(flatbuffers::GetRoot<const VGF::ModelResourceTable>(data)) {
        (void)size;
    }

    [[nodiscard]] size_t size() const override {
        const auto *entries = modelRecTable_->mrt_entry();
        return entries == nullptr ? 0 : entries->size();
    }

    [[nodiscard]] std::optional<DescriptorType> getDescriptorType(uint32_t id) const override {
        const auto *entry = getEntryAt(id);

        auto decDescType = static_cast<EncodedDescriptorType>(entry->vk_descriptor_type());
        if (decDescType == NullOptDescriptorType()) {
            return std::nullopt;
        }
        return static_cast<DescriptorType>(decDescType);
    }

    [[nodiscard]] std::optional<AliasGroupId> getAliasGroupId(uint32_t id) const override {
        const auto *entry = getEntryAt(id);
        const AliasGroupId aliasGroupId = entry->alias_group_id();
        if (aliasGroupId == INVALID_ALIAS_GROUP_ID) {
            return std::nullopt;
        }
        return aliasGroupId;
    }

    [[nodiscard]] FormatType getVkFormat(uint32_t id) const override {
        const auto *entry = getEntryAt(id);
        return static_cast<FormatType>(entry->vk_format());
    }

    [[nodiscard]] ResourceCategory getCategory(uint32_t id) const override {
        const auto *entry = getEntryAt(id);
        return fromVGF(entry->category());
    }

    [[nodiscard]] DataView<int64_t> getTensorShape(uint32_t id) const override {
        const auto *entry = getEntryAt(id);
        const auto *description = entry->description();
        if (description == nullptr) {
            return {};
        }
        const auto *shape = description->shape();
        if (shape == nullptr) {
            return {};
        }
        return {shape->data(), shape->size()};
    }

    [[nodiscard]] DataView<int64_t> getTensorStride(uint32_t id) const override {
        const auto *entry = getEntryAt(id);
        const auto *description = entry->description();
        if (description == nullptr) {
            return {};
        }
        const auto *strides = description->strides();
        if (strides == nullptr) {
            return {};
        }
        return {strides->data(), strides->size()};
    }

    [[nodiscard]] SamplerConfigHandle getSamplerConfigHandle(uint32_t id) const override {
        return ToHandle(getSamplerConfigAt(id));
    }

    [[nodiscard]] uint32_t getSamplerConfigMinFilter(SamplerConfigHandle handle) const override {
        assert(handle != nullptr && "sampler config handle is null");
        return FromHandle(handle)->min_filter();
    }

    [[nodiscard]] uint32_t getSamplerConfigMagFilter(SamplerConfigHandle handle) const override {
        assert(handle != nullptr && "sampler config handle is null");
        return FromHandle(handle)->mag_filter();
    }

    [[nodiscard]] uint32_t getSamplerConfigAddressModeU(SamplerConfigHandle handle) const override {
        assert(handle != nullptr && "sampler config handle is null");
        return FromHandle(handle)->address_mode_u();
    }

    [[nodiscard]] uint32_t getSamplerConfigAddressModeV(SamplerConfigHandle handle) const override {
        assert(handle != nullptr && "sampler config handle is null");
        return FromHandle(handle)->address_mode_v();
    }

    [[nodiscard]] uint32_t getSamplerConfigBorderColor(SamplerConfigHandle handle) const override {
        assert(handle != nullptr && "sampler config handle is null");
        return FromHandle(handle)->border_color();
    }

    [[nodiscard]] ScaledTensorConfigHandle getScaledTensorConfigHandle(uint32_t id) const override {
        return ToHandle(getScaledTensorConfigAt(id));
    }

    [[nodiscard]] DataView<uint32_t> getScaledTensorConfigBlockShape(ScaledTensorConfigHandle handle) const override {
        assert(handle != nullptr && "scaled tensor config handle is null");
        const auto *blockShape = FromHandle(handle)->block_shape();
        if (blockShape == nullptr) {
            return {};
        }
        return {blockShape->data(), blockShape->size()};
    }

    [[nodiscard]] ScaleFormat getScaledTensorConfigScaleFormat(ScaledTensorConfigHandle handle) const override {
        assert(handle != nullptr && "scaled tensor config handle is null");
        return fromVGF(FromHandle(handle)->scale_format());
    }

  private:
    [[nodiscard]] const VGF::SamplerConfig *getSamplerConfigAt(uint32_t index) const {
        const auto *entry = getEntryAt(index);
        const auto *extraConfig = entry->extra_config();
        if (extraConfig != nullptr && extraConfig->sampler_config() != nullptr) {
            return extraConfig->sampler_config();
        }
        return entry->legacy_extra_config_as_SamplerConfig();
    }

    [[nodiscard]] const VGF::ScaledTensorConfig *getScaledTensorConfigAt(uint32_t index) const {
        const auto *entry = getEntryAt(index);
        const auto *extraConfig = entry->extra_config();
        return extraConfig != nullptr ? extraConfig->scaled_tensor_config() : nullptr;
    }

    [[nodiscard]] const VGF::ModelResourceTableEntry *getEntryAt(uint32_t index) const {
        const auto *entryTable = modelRecTable_->mrt_entry();
        assert(entryTable && "no entryTable found");
        return entryTable->Get(index);
    }
    const VGF::ModelResourceTable *modelRecTable_;
};

size_t ModelResourceTableDecoderSize() { return sizeof(ModelResourceTableDecoderImpl); }

std::unique_ptr<ModelResourceTableDecoder> CreateModelResourceTableDecoder(const void *const data,
                                                                           const uint64_t size) {
    assert(data != nullptr && "data is null");
    if (!VerifyImpl<VGF::ModelResourceTable>(data, size)) {
        logging::error("Model resource table could not be decoded safely");
        return nullptr;
    }
    if (!VerifySemantic(flatbuffers::GetRoot<const VGF::ModelResourceTable>(data))) {
        return nullptr;
    }
    return std::make_unique<ModelResourceTableDecoderImpl>(data, size);
}

ModelResourceTableDecoder *CreateModelResourceTableDecoderInPlace(const void *const data, const uint64_t size,
                                                                  void *decoderMem) {
    assert(data != nullptr && "data is null");
    assert(decoderMem != nullptr && "decoderMem is null");
    if (!VerifyImpl<VGF::ModelResourceTable>(data, size)) {
        logging::error("Model resource table could not be decoded safely");
        return nullptr;
    }
    if (!VerifySemantic(flatbuffers::GetRoot<const VGF::ModelResourceTable>(data))) {
        return nullptr;
    }
    return new (decoderMem) ModelResourceTableDecoderImpl(data, size);
}

class ConstantDecoderImpl : public ConstantDecoder {
  public:
    explicit ConstantDecoderImpl(const void *const data)
        : constantSection_(flatbuffers::GetRoot<const VGF::ConstantSection>(data)) {}

    [[nodiscard]] size_t size() const override {
        const auto *constants = constantSection_->data();
        return constants == nullptr ? 0 : constants->size();
    }

    [[nodiscard]] DataView<uint8_t> getConstant(uint32_t idx) const override {
        const auto *constants = constantSection_->data();
        return constants == nullptr || constants->Get(idx)->raw() == nullptr
                   ? DataView<uint8_t>()
                   : DataView<uint8_t>(constants->Get(idx)->raw()->data(), constants->Get(idx)->raw()->size());
    }

    [[nodiscard]] uint32_t getConstantMrtIndex(uint32_t idx) const override {
        const auto *constants = constantSection_->data();
        return constants == nullptr ? CONSTANT_INVALID_MRT_INDEX : constants->Get(idx)->mrt_index();
    }

    [[nodiscard]] bool isSparseConstant(uint32_t idx) const override {
        return getConstantSparsityDimension(idx) > CONSTANT_NOT_SPARSE_DIMENSION;
    }

    [[nodiscard]] int64_t getConstantSparsityDimension(uint32_t idx) const override {
        const auto *constants = constantSection_->data();
        if (constants == nullptr) {
            return CONSTANT_INVALID_SPARSITY_DIMENSION;
        }
        const auto dim = constants->Get(idx)->sparsity_dimension();
        if (dim < CONSTANT_NOT_SPARSE_DIMENSION) {
            return CONSTANT_INVALID_SPARSITY_DIMENSION;
        }
        return dim;
    }

  private:
    const VGF::ConstantSection *constantSection_;
};

class ConstantDecoderV00Impl : public ConstantDecoder {
  public:
    static std::unique_ptr<ConstantDecoderV00Impl> Create(const void *const data, const uint64_t sectionSize) {
        const auto verified = _verify(data, sectionSize);
        if (!verified.has_value()) {
            return nullptr;
        }
        const auto &[count, metaData, dataStart, dataSize] = *verified;
        return std::unique_ptr<ConstantDecoderV00Impl>(
            new ConstantDecoderV00Impl(count, metaData, dataStart, dataSize));
    }

    static ConstantDecoderV00Impl *CreateInPlace(const void *const data, const uint64_t sectionSize,
                                                 void *const decoderMem) {
        const auto verified = _verify(data, sectionSize);
        if (!verified.has_value()) {
            return nullptr;
        }
        const auto &[count, metaData, dataStart, dataSize] = *verified;
        return new (decoderMem) ConstantDecoderV00Impl(count, metaData, dataStart, dataSize);
    }

    [[nodiscard]] size_t size() const override { return static_cast<size_t>(count_); }

    [[nodiscard]] DataView<uint8_t> getConstant(uint32_t idx) const override {
        const auto *metaData = _getPtrToMetaData(idx);
        if (metaData == nullptr) {
            return {};
        }

        if (!_constantDataWithinBounds(metaData, dataSize_)) {
            return {};
        }

        const ByteRange range = _constantDataRange(*metaData);
        return {data_ + static_cast<size_t>(range.offset), static_cast<size_t>(range.size)};
    }

    [[nodiscard]] uint32_t getConstantMrtIndex(uint32_t idx) const override {
        const auto *metaData = _getPtrToMetaData(idx);
        return metaData == nullptr ? CONSTANT_INVALID_MRT_INDEX : metaData->mrtIndex;
    }

    [[nodiscard]] int64_t getConstantSparsityDimension(uint32_t idx) const override {
        const auto *metaData = _getPtrToMetaData(idx);
        if (metaData == nullptr) {
            return CONSTANT_INVALID_SPARSITY_DIMENSION;
        }
        const auto dim = metaData->sparsityDimension;
        if (dim < CONSTANT_NOT_SPARSE_DIMENSION) {
            return CONSTANT_INVALID_SPARSITY_DIMENSION;
        }
        return dim;
    }

    [[nodiscard]] bool isSparseConstant(uint32_t idx) const override {
        return getConstantSparsityDimension(idx) > CONSTANT_NOT_SPARSE_DIMENSION;
    }

  private:
    explicit ConstantDecoderV00Impl(uint64_t count, const uint8_t *metaData, const uint8_t *data, uint64_t dataSize)
        : count_(count), metaData_(metaData), data_(data), dataSize_(dataSize) {}

    using VerifiedLayout = std::tuple<uint64_t, const uint8_t *, const uint8_t *, uint64_t>;

    [[nodiscard]] static std::optional<VerifiedLayout> _verify(const void *const data, const uint64_t sectionSize) {
#if SIZE_MAX < UINT64_MAX
        if (sectionSize > SIZE_MAX_VALUE) {
            logging::error("VerifyConstant: Size out of bounds (" + std::to_string(sectionSize) +
                           ", max=" + std::to_string(SIZE_MAX_VALUE) + ")");
            return std::nullopt;
        }
#endif

        if (sectionSize < CONSTANT_SECTION_METADATA_OFFSET) {
            logging::error("VerifyConstant: Constant section too small to contain metadata");
            return std::nullopt;
        }

        const auto declaredCount = ReadBytesAs<uint64_t>(data, CONSTANT_SECTION_COUNT_OFFSET);
        const uint64_t maxEntries = (sectionSize - CONSTANT_SECTION_METADATA_OFFSET) / sizeof(ConstantMetaDataV00);
        if (declaredCount > maxEntries) {
            logging::error("VerifyConstant: Constant section declares more entries than fit in the buffer");
            return std::nullopt;
        }

        const auto layout = splitFixedRecordTable(sectionSize, CONSTANT_SECTION_METADATA_OFFSET,
                                                  sizeof(ConstantMetaDataV00), declaredCount);
        if (!layout.has_value()) {
            logging::error("VerifyConstant: Constant data offset exceeds addressable size");
            return std::nullopt;
        }

        const auto *metaData = static_cast<const uint8_t *>(data) + static_cast<size_t>(layout->records.offset);
        const auto *dataStart = static_cast<const uint8_t *>(data) + static_cast<size_t>(layout->payload.offset);
        const uint64_t dataSize = layout->payload.size;

        for (uint64_t idx = 0; idx < declaredCount; ++idx) {
            const auto *entry =
                reinterpret_cast<const ConstantMetaDataV00 *>(metaData + (idx * sizeof(ConstantMetaDataV00)));
            if (!_constantDataWithinBounds(entry, dataSize)) {
                logging::error("VerifyConstant: Constant metadata offset/size exceeds section bounds at index " +
                               std::to_string(idx));
                return std::nullopt;
            }
            if (entry->sparsityDimension < CONSTANT_NOT_SPARSE_DIMENSION) {
                logging::error("VerifyConstant: Constant sparsity dimension is invalid at index " +
                               std::to_string(idx));
                return std::nullopt;
            }
        }

        return VerifiedLayout{declaredCount, metaData, dataStart, dataSize};
    }

    [[nodiscard]] const ConstantMetaDataV00 *_getPtrToMetaData(uint32_t idx) const {
        if (metaData_ == nullptr || static_cast<uint64_t>(idx) >= count_) {
            return nullptr;
        }
        return reinterpret_cast<const ConstantMetaDataV00 *>(metaData_ + (idx * sizeof(ConstantMetaDataV00)));
    }

    [[nodiscard]] static ByteRange _constantDataRange(const ConstantMetaDataV00 &metaData) {
        return {metaData.offset, metaData.size};
    }

    [[nodiscard]] static bool _constantDataWithinBounds(const ConstantMetaDataV00 *metaData, uint64_t dataSize) {
        if (metaData == nullptr) {
            return false;
        }
        const ByteRange range = _constantDataRange(*metaData);
        return byteRangeCanBeAddressed(range) && byteRangeWithinBounds(range, dataSize);
    }

    uint64_t count_ = 0;
    const uint8_t *metaData_ = nullptr;
    const uint8_t *data_ = nullptr;
    uint64_t dataSize_ = 0;
};
size_t ConstantDecoderSize() { return std::max(sizeof(ConstantDecoderImpl), sizeof(ConstantDecoderV00Impl)); }

std::unique_ptr<ConstantDecoder> CreateConstantDecoder(const void *const data, const uint64_t size) {
    assert(data != nullptr && "data is null");
    if (size < CONSTANT_SECTION_VERSION_SIZE) {
        logging::error("Constant section too small to contain version");
        return nullptr;
    }
    std::unique_ptr<ConstantDecoder> decoder;
    if (hasConstantSectionVersion(data)) {
        // V00 constant section
        decoder = ConstantDecoderV00Impl::Create(data, size);
        if (decoder == nullptr) {
            logging::error("Constant section verification failed");
            return nullptr;
        }
    } else {
        // Legacy FlatBuffer constant section
        if (!VerifyImpl<VGF::ConstantSection>(data, size)) {
            logging::error("Constant section could not be decoded safely");
            return nullptr;
        }
        decoder = std::make_unique<ConstantDecoderImpl>(data);
        for (size_t i = 0; i < decoder->size(); ++i) {
            if (decoder->getConstantSparsityDimension(static_cast<uint32_t>(i)) ==
                CONSTANT_INVALID_SPARSITY_DIMENSION) {
                logging::error("Constant sparsity dimension is invalid at index " + std::to_string(i));
                return nullptr;
            }
        }
    }
    return decoder;
}

ConstantDecoder *CreateConstantDecoderInPlace(const void *const data, const uint64_t size, void *decoderMem) {
    assert(data != nullptr && "data is null");
    assert(decoderMem != nullptr && "decoderMem is null");
    if (size < CONSTANT_SECTION_VERSION_SIZE) {
        logging::error("Constant section too small to contain version");
        return nullptr;
    }
    if (hasConstantSectionVersion(data)) {
        // V00 constant section
        auto *decoder = ConstantDecoderV00Impl::CreateInPlace(data, size, decoderMem);
        if (decoder == nullptr) {
            logging::error("Constant section verification failed");
            return nullptr;
        }
        return decoder;
    }

    // Legacy FlatBuffer constant section
    if (!VerifyImpl<VGF::ConstantSection>(data, size)) {
        logging::error("Constant section could not be decoded safely");
        return nullptr;
    }
    auto *decoder = new (decoderMem) ConstantDecoderImpl(data);
    for (size_t i = 0; i < decoder->size(); ++i) {
        if (decoder->getConstantSparsityDimension(static_cast<uint32_t>(i)) == CONSTANT_INVALID_SPARSITY_DIMENSION) {
            logging::error("Constant sparsity dimension is invalid at index " + std::to_string(i));
            decoder->~ConstantDecoderImpl();
            return nullptr;
        }
    }
    return decoder;
}

} // namespace mlsdk::vgflib
