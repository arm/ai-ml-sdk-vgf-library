/*
 * SPDX-FileCopyrightText: Copyright 2023-2026 Arm Limited and/or its affiliates <open-source-office@arm.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <array>
#include <cstddef>
#include <iosfwd>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "types.hpp"

namespace mlsdk::vgflib {

namespace detail {
struct ModuleRefTag {};
struct ResourceRefTag {};
struct ConstantRefTag {};
struct BindingSlotRefTag {};
struct DescriptorSetInfoRefTag {};
struct SegmentInfoRefTag {};
struct PushConstRangeRefTag {};
} // namespace detail

template <typename> class Ref {
  public:
    using RefType = uint32_t;
    const RefType reference;
};

/**
 * \defgroup encoderAPI Encoder API
 * @{
 */

/// \brief Class to store reference to a Module
class ModuleRef : public Ref<detail::ModuleRefTag> {};

/// \brief Class to store reference to a Resource
class ResourceRef : public Ref<detail::ResourceRefTag> {};

/// \brief Class to store reference to a Constant
class ConstantRef : public Ref<detail::ConstantRefTag> {};

/// \brief Class to store reference to a graph constant binding
struct GraphConstantBindingRef {
    GraphConstantBindingRef() = default;
    GraphConstantBindingRef(uint32_t graphConstantId, ConstantRef constant)
        : graphConstantId(graphConstantId), constant(constant) {}
    // Implicit conversion is required when adapting legacy constant-reference ranges.
    GraphConstantBindingRef(ConstantRef constant) // NOLINT(google-explicit-constructor)
        : graphConstantId(constant.reference), constant(constant) {}

    uint32_t graphConstantId = 0;
    ConstantRef constant = {0};
};

/// \brief Class to store reference to a Binding Slot
class BindingSlotRef : public Ref<detail::BindingSlotRefTag> {};

/// \brief Class to store reference to a Descriptor Set
class DescriptorSetInfoRef : public Ref<detail::DescriptorSetInfoRefTag> {};

/// \brief Class to store reference to Segment Info
class SegmentInfoRef : public Ref<detail::SegmentInfoRefTag> {};

/// \brief Class to store reference to a Push Constant Range
class PushConstRangeRef : public Ref<detail::PushConstRangeRefTag> {};

class Encoder {
  public:
    /// \brief Destructor for the Encoder class
    virtual ~Encoder() = default;

    /// \brief Adds a module, with code, to the VGF
    ///
    /// \param type The type of the module
    /// \param name Unique string name of the module
    /// \param entryPoint Entry point into the shader e.g. "main"
    /// \param code Vector of uint32 representing SPIR-V byte code
    /// \return ModuleRef Type containing information for the added module
    virtual ModuleRef AddModule(ModuleType type, const std::string &name, const std::string &entryPoint,
                                const std::vector<uint32_t> &code = {}) = 0;

    /// \brief Adds a module, with code, to the VGF
    ///
    /// \param moduleType The type of the module
    /// \param name Unique string name of the module
    /// \param entryPoint Entry point into the shader e.g. "main"
    /// \param shaderType The type of the shader GLSL/HLSL/etc
    /// \param code String representing GLSL/HLSL/etc code
    /// \return ModuleRef Type containing information for the added module
    virtual ModuleRef AddModule(ModuleType moduleType, const std::string &name, const std::string &entryPoint,
                                ShaderType shaderType, const std::string &code = {}) = 0;

    /// \brief Adds a placeholder module to the VGF where the code will be provisioned at load/decode time
    ///
    /// \param type The type of the module
    /// \param name Unique string name of the module
    /// \param entryPoint Entry point into the shader e.g. "main"
    /// \return ModuleRef Type containing information for the added module
    [[deprecated("Use AddModule instead")]] virtual ModuleRef
    AddPlaceholderModule(ModuleType type, const std::string &name, const std::string &entryPoint) = 0;

    /// \brief Add an INPUT resource to the model resource table
    ///
    /// \param descriptorType The module type of the resource table
    /// \param vkFormat VkFormat of the resource data
    /// \param shape Vector representation of the resource shape. "-1" values represent an unshaped dimension
    /// \param strides Vector representation of the resource stride. An empty strides is assumed packed layout
    /// \param aliasGroupId Optional alias group shared with peer MRT entries
    /// \return ResourceRef type containing information for the added table entry
    virtual ResourceRef AddInputResource(DescriptorType descriptorType, FormatType vkFormat,
                                         const std::vector<int64_t> &shape, const std::vector<int64_t> &strides,
                                         std::optional<AliasGroupId> aliasGroupId = std::nullopt) = 0;

    /// \brief Add an OUTPUT resource to the model resource table
    ///
    /// \param descriptorType The module type of the resource table
    /// \param vkFormat VkFormat of the resource data
    /// \param shape Vector representation of the resource shape. "-1" values represent an unshaped dimension
    /// \param strides Vector representation of the resource stride. An empty strides is assumed packed layout
    /// \param aliasGroupId Optional alias group shared with peer MRT entries
    /// \return ResourceRef type containing information for the added table entry
    virtual ResourceRef AddOutputResource(DescriptorType descriptorType, FormatType vkFormat,
                                          const std::vector<int64_t> &shape, const std::vector<int64_t> &strides,
                                          std::optional<AliasGroupId> aliasGroupId = std::nullopt) = 0;

    /// \brief Add an INTERMEDIATE resource to the model resource table
    ///
    /// \param descriptorType The module type of the resource table
    /// \param vkFormat VkFormat of the resource data
    /// \param shape Vector representation of the resource shape. "-1" values represent an unshaped dimension
    /// \param strides Vector representation of the resource stride. An empty strides is assumed packed layout
    /// \param aliasGroupId Optional alias group shared with peer MRT entries
    /// \return ResourceRef type containing information for the added table entry
    virtual ResourceRef AddIntermediateResource(DescriptorType descriptorType, FormatType vkFormat,
                                                const std::vector<int64_t> &shape, const std::vector<int64_t> &strides,
                                                std::optional<AliasGroupId> aliasGroupId = std::nullopt) = 0;

    /// \brief Add a CONSTANT tensor to the model resource table
    ///
    /// \param vkFormat VkFormat of the resource data
    /// \param shape Vector representation of the resource shape. "-1" values represent an unshaped dimension
    /// \param strides Vector representation of the resource stride. An empty strides is assumed packed layout
    /// \return ResourceRef type containing information for the added table entry
    virtual ResourceRef AddConstantResource(FormatType vkFormat, const std::vector<int64_t> &shape,
                                            const std::vector<int64_t> &strides) = 0;

    /// \brief Set sampler metadata for an existing model resource table entry
    ///
    /// \param resource Resource reference used in model resource table
    /// \param samplerMinFilter VkFilter value for sampled images
    /// \param samplerMagFilter VkFilter value for sampled images
    /// \param samplerAddressModeU VkSamplerAddressMode for U axis
    /// \param samplerAddressModeV VkSamplerAddressMode for V axis
    /// \param samplerBorderColor VkBorderColor value
    virtual void AddSamplerConfig(ResourceRef resource, uint32_t samplerMinFilter, uint32_t samplerMagFilter,
                                  uint32_t samplerAddressModeU, uint32_t samplerAddressModeV,
                                  uint32_t samplerBorderColor) = 0;

    /// \brief Set block scaling metadata for an existing tensor resource.
    ///
    /// \param resource Tensor resource reference in the model resource table.
    /// \param blockShape Nonempty positive block dimensions that divide the corresponding
    ///                   innermost tensor dimensions when their sizes are known.
    /// \param scaleFormat Format of the block scale values.
    virtual void AddScaledTensorConfig(ResourceRef resource, const std::vector<uint32_t> &blockShape,
                                       ScaleFormat scaleFormat) = 0;

    /// \brief Assign an alias group to an existing non-constant MRT entry
    ///
    /// \param resource Resource reference used in model resource table
    /// \param aliasGroupId Alias group shared with peer MRT entries
    ///
    /// Reapplying the same alias group is a no-op. Applying a different alias
    /// group to a resource that already has one is invalid.
    virtual void SetAliasGroup(ResourceRef resource, AliasGroupId aliasGroupId) = 0;

    /// \brief Add constant values to a constant resource type in the model resource table
    ///
    /// \param resource Resource reference used in model resource table
    /// \param data Pointer to the memory containing the constant data
    /// \param sizeInBytes Size of the constant data to encode
    /// \param sparsityDimension Dimension on which the constant is sparse
    /// \return ConstantRef type containing information for the added constant
    virtual ConstantRef AddConstant(ResourceRef resource, const void *data, size_t sizeInBytes,
                                    int64_t sparsityDimension = CONSTANT_NOT_SPARSE_DIMENSION) = 0;

    /// \brief Add a binding slot and associate to resource in the model resource table
    ///
    /// \param binding The binding slot to be added
    /// \param resource Ref to resource in model resource table
    /// \return BindingSlotRef type containing information for the added binding slot
    virtual BindingSlotRef AddBindingSlot(uint32_t binding, ResourceRef resource) = 0;

    /// \brief Add descriptor set info for bindings
    ///
    /// \param bindings Vector of binding slot references
    /// \param setIndex Explicit descriptor set index. When set to
    ///                 std::numeric_limits<uint32_t>::max(), it is treated as
    ///                 unspecified and omitted from serialization for backward
    ///                 compatibility.
    /// \return DescriptorSetInfoRef type containing information for the added descriptor set
    virtual DescriptorSetInfoRef AddDescriptorSetInfo(const std::vector<BindingSlotRef> &bindings = {},
                                                      uint32_t setIndex = std::numeric_limits<uint32_t>::max()) = 0;

    /// \brief Add push constant range to segment info
    ///
    /// \param stageFlags Stage flags describing the shader stages
    /// \param offset Start offset in units of bytes and must be a multiple of 4
    /// \param size Start size in units of bytes and must be a multiple of 4
    /// \return PushConstRangeRef type containing information for the added push constant range
    virtual PushConstRangeRef AddPushConstRange(uint32_t stageFlags, uint32_t offset, uint32_t size) = 0;

    /// \brief Add segment info with legacy constant references
    ///
    /// \param module Module reference of the added module
    /// \param name Unique string name of the segment
    /// \param descriptors Vector of references to descriptor set info
    /// \param inputs Vector of references to binding slots used as inputs
    /// \param outputs Vector of references to binding slots used as outputs
    /// \param constants Vector of references to segment constants. This legacy overload assumes
    ///                  graph_constant_id == constant_table_index.
    /// \param dispatchShape 3-dimensional array of dispatch shape
    /// \param pushConstRanges Vector of references to segment push constant ranges
    /// \return SegmentInfoRef type containing information for the added push constant range
    [[deprecated("Use graph constant bindings instead of raw constant refs")]] virtual SegmentInfoRef
    AddSegmentInfo(ModuleRef module, const std::string &name, const std::vector<DescriptorSetInfoRef> &descriptors,
                   const std::vector<BindingSlotRef> &inputs, const std::vector<BindingSlotRef> &outputs,
                   const std::vector<ConstantRef> &constants, const std::array<uint32_t, 3> &dispatchShape = {},
                   const std::vector<PushConstRangeRef> &pushConstRanges = {}) = 0;

    /// \brief Add segment info with appropriate references
    ///
    /// \param module Module reference of the added module
    /// \param name Unique string name of the segment
    /// \param descriptors Vector of references to descriptor set info
    /// \param inputs Vector of references to binding slots used as inputs
    /// \param outputs Vector of references to binding slots used as outputs
    /// \param constantBindings Vector of references to segment constant bindings
    /// \param dispatchShape 3-dimensional array of dispatch shape
    /// \param pushConstRanges Vector of references to segment push constant ranges
    /// \return SegmentInfoRef type containing information for the added segment
    virtual SegmentInfoRef AddSegmentInfo(ModuleRef module, const std::string &name,
                                          const std::vector<DescriptorSetInfoRef> &descriptors = {},
                                          const std::vector<BindingSlotRef> &inputs = {},
                                          const std::vector<BindingSlotRef> &outputs = {},
                                          const std::vector<GraphConstantBindingRef> &constantBindings = {},
                                          const std::array<uint32_t, 3> &dispatchShape = {},
                                          const std::vector<PushConstRangeRef> &pushConstRanges = {}) = 0;

    /// \brief Add the sequence of inputs and outputs to the model
    ///
    /// \param inputs Vector of BindingSlotRefs used as inputs to the model
    /// \param inputNames Vector of std::string containing the names corresponding to inputs.
    ///                   inputNames must be empty or equal inputs.size()
    /// \param outputs Vector of BindingSlotRefs used as outputs to the model
    /// \param outputNames Vector of std::string containing the names corresponding to outputs.
    ///                   outputNames must be empty or equal outputs.size()
    virtual void AddModelSequenceInputsOutputs(const std::vector<BindingSlotRef> &inputs = {},
                                               const std::vector<std::string> &inputNames = {},
                                               const std::vector<BindingSlotRef> &outputs = {},
                                               const std::vector<std::string> &outputNames = {}) = 0;

    /// \brief Inidicate the finishing of VGF file encoding
    virtual void Finish() = 0;

    /// \brief Write the finished VGF model to a stream.
    /// \param output Output destination. A stream configured to throw on I/O errors can propagate an
    ///               exception. For exception-free use, set its exception mask to std::ios_base::goodbit
    ///               and use stream buffers and tied streams that report I/O failures without throwing.
    /// \return True if writing succeeded. On failure the stream may contain partial output.
    virtual bool WriteTo(std::ostream &output) = 0;

    /// \brief Declares a graph module whose binary is supplied separately.
    virtual ModuleRef DeclareExternalDataGraphBinaryModule(const std::string &name) = 0;
};

/// \brief Create an Encoder object
///
/// \param vkHeaderVersion Value of VK_HEADER_VERSION as defined in vulkan_core.h as included by the users code.
///                        This is necessary so that loaders of the VGF file know how to interpret "VkFormat" and
///                        "VkDescriptorType" enumeration types.
///                        A value of 0 (NOT RECOMMENDED) indicates that the VGF generating tool does not use the
///                        Vulkan definitions directly.
///
/// \return Encoder object
std::unique_ptr<Encoder> CreateEncoder(uint16_t vkHeaderVersion);

/**@}*/

} // namespace mlsdk::vgflib
