VGF File Format
===============

This page describes the VGF on-disk layout written by the current encoder and accepted by the current decoder.
The metadata tables are defined in ``schema/vgf.fbs``; the fixed header and raw constants section are defined by
the C++ layout constants in ``src/header.hpp`` and ``src/constant.hpp``.

VGF File Structure
------------------

The file starts with a fixed 128-byte header. The header records the file format version, the Vulkan® header version
used by the encoder, and four file-relative section entries. Each section entry contains a ``uint64`` offset and a
``uint64`` size.

The current section order is:

1. Header
2. Module Table section
3. Model Sequence Table section
4. Model Resource Table section
5. Model Constants section

.. figure:: assets/vgf_file_structure.svg
   :name: vgf-vgf-file-structure
   :align: center
   :width: 100%
   :alt: Detailed VGF layout showing header section ranges, module and sequence records, model and segment input/output bindings, descriptor bindings, push-constant ranges, resource descriptions, and constant metadata and payload references.

   VGF layout and cross-references between header, metadata, resources, segments,
   bindings and constants. Open the full-size diagram to inspect individual fields.

How to read references: the header's offsets address bytes from the start of the file. Metadata indexes
instead select table entries: ``module_index`` selects a module, ``mrt_index``
selects a resource, and ``constant_table_index`` selects a constant record.
Descriptor set and binding numbers describe interface locations, not byte
addresses or Model Resource Table indexes.

.. _vgf-constant-binding-fallback:

For graph constants, ``constant_bindings`` explicitly pairs a graph constant ID
with a constant-table index. When that field is absent, the decoder uses the
legacy ``constants`` entries as both graph IDs and table indexes. A present but
empty ``constant_bindings`` field does not take that fallback.

Header Layout
-------------

New files use format version ``0.6.0`` and write the ``VGF1`` FourCC magic. The decoder still accepts the deprecated
pre-FourCC magic value for backward compatibility.

.. list-table::
   :header-rows: 1

   * - Offset
     - Size
     - Field
     - Description
   * - 0
     - 4
     - ``magic``
     - FourCC ``VGF1`` in new files.
   * - 4
     - 2
     - ``vk_header_version``
     - ``VK_HEADER_VERSION`` value used by the encoder. Consumers use this to interpret stored Vulkan® enum values.
   * - 6
     - 2
     - ``reserved0``
     - Reserved; written as zero.
   * - 8
     - 3
     - ``version``
     - ``major``, ``minor``, and ``patch`` bytes. The current writer emits ``0.6.0``.
   * - 11
     - 1
     - ``reserved1``
     - Reserved; written as zero.
   * - 12
     - 4
     - ``reserved2``
     - Reserved; written as zero.
   * - 16
     - 16
     - ``moduleSection``
     - Offset and size for the Module Table section.
   * - 32
     - 16
     - ``sequenceSection``
     - Offset and size for the Model Sequence Table section.
   * - 48
     - 16
     - ``resourceSection``
     - Offset and size for the Model Resource Table section.
   * - 64
     - 16
     - ``constantSection``
     - Offset and size for the Model Constants section.
   * - 80
     - 48
     - ``reserved3`` ... ``reserved8``
     - Reserved; written as zero.

The decoder validates that the magic and major/minor version are supported and that every section range is contained
inside the file. ``IsLatestVersion`` additionally checks for an exact ``0.6.0`` match.

Section Alignment
-----------------

VGF files written with format version ``0.4.3`` or later align every section offset to an 8-byte boundary. Padding
between sections is written as zero bytes and is not included in the preceding section size. Decoders remain compatible
with older files whose section offsets were not guaranteed to be 8-byte aligned.

FlatBuffers Metadata Sections
-----------------------------

The Module Table, Model Sequence Table, and Model Resource Table sections are FlatBuffers buffers. Each section is
verified independently before decoding.

.. figure:: assets/diagrams/vgf-record-references.svg
   :name: vgf-vgf-record-references
   :align: center
   :alt: ModuleTable contains Module and ModuleCode. ModelSequenceTable contains ordered SegmentInfo, which selects a module and contains descriptor sets, binding slots and graph constant bindings. Slots reference MRT entries; constant bindings pair graph IDs with constant-table indexes.
   :width: 696px

   Table indexes and descriptor locations identify different relationships.


The Module Table stores ``Module`` entries:

* ``type`` is ``COMPUTE`` or ``GRAPH``.
* ``name`` and ``entry_point`` are strings.
* ``code`` is a ``ModuleCode`` union. Variants are SPIR-V™ ``uint32`` words, GLSL source, HLSL source, and an external
  data-graph binary marker (``ExternalDataGraphBinary``). The marker contains no binary bytes.

The Model Sequence Table stores model-level inputs and outputs plus ordered ``SegmentInfo`` entries. Segment metadata
links runtime execution state together. The sequence also stores model-level
``inputs`` and ``outputs`` binding slots and ``input_names`` / ``output_names`` strings:

* Segment ``type`` is ``COMPUTE`` or ``GRAPH``; ``name`` identifies the segment.

* ``module_index`` indexes the Module Table.
* ``set_infos`` stores descriptor sets. ``DescriptorSetInfo.set_index`` is explicit when present; ``UINT32_MAX`` means
  it was omitted and decoders fall back to the descriptor's array position. Each
  descriptor set contains a ``bindings`` array of ``BindingSlot`` records.
* ``inputs`` and ``outputs`` are ``BindingSlot`` arrays. Each binding slot records a descriptor ``binding`` and an
  ``mrt_index`` into the Model Resource Table.
* ``constants`` is the legacy constant-table index list, also used as graph IDs when explicit bindings are absent.
* ``constant_bindings`` pairs ``graph_constant_id`` with ``constant_table_index``. See
  :ref:`constant-binding fallback <vgf-constant-binding-fallback>`; a present empty field does not trigger fallback.
* ``dispatch_shape`` is expected to contain three elements when present.
* ``push_constant_ranges`` stores Vulkan® stage flags, byte offsets, and byte sizes.

The Model Resource Table stores ``ModelResourceTableEntry`` records:

* ``vk_descriptor_type`` and ``vk_format`` are stored as opaque Vulkan® enum values. ``vk_descriptor_type`` uses
  ``UINT32_MAX`` as the on-disk "not present" sentinel for resources such as constants.
* ``category`` is ``INPUT``, ``OUTPUT``, ``INTERMEDIATE``, or ``CONSTANT``.
* ``description`` stores tensor ``shape`` and ``strides`` arrays.
* ``extra_config`` is a container for optional resource metadata. Its ``sampler_config`` and
  ``scaled_tensor_config`` fields store sampler and block scaling settings, respectively.
* ``legacy_extra_config`` preserves sampler metadata written by older VGF files. New files leave it empty.
* ``alias_group_id`` uses ``UINT32_MAX`` as the "no alias group" sentinel. Non-constant resources may share a group id
  to indicate shared storage.

``SamplerConfig`` stores ``min_filter``, ``mag_filter``, ``address_mode_u``,
``address_mode_v`` and ``border_color`` as ``uint32`` values.
``ScaledTensorConfig`` stores a ``uint32`` ``block_shape`` array and a
``ScaleFormat`` value in ``scale_format`` (currently ``E8M0``). These optional
fields do not replace the resource category or shape/strides description.

.. figure:: assets/diagrams/vgf-resource-metadata.svg
   :name: vgf-vgf-resource-metadata
   :align: center
   :alt: Each MRT entry describes shape and strides, resource category and ExtraConfig. ExtraConfig may contain optional SamplerConfig and ScaledTensorConfig fields.
   :width: 696px

   Resource descriptions and optional sampler or scaling metadata.

Model Constants Section
-----------------------

New VGF files store the Model Constants section as a compact raw byte section. Older files can still contain the
legacy FlatBuffers ``ConstantSection`` layout; the decoder keeps support for that legacy representation.

The current raw constants layout is version ``CONST00``:

.. list-table::
   :header-rows: 1

   * - Offset
     - Size
     - Field
     - Description
   * - 0
     - 8
     - ``version``
     - Fixed bytes ``C O N S T 0 0 \0``.
   * - 8
     - 8
     - ``count``
     - Number of constant metadata records.
   * - 16
     - ``count * 24``
     - ``metadata``
     - Fixed-size ``ConstantMetaDataV00`` records.
   * - ``16 + count * 24``
     - remaining bytes
     - ``payload``
     - Raw constant data bytes.

Each ``ConstantMetaDataV00`` record is 24 bytes:

.. list-table::
   :header-rows: 1

   * - Offset
     - Size
     - Field
     - Description
   * - 0
     - 4
     - ``mrt_index``
     - Model Resource Table index for the constant resource.
   * - 4
     - 4
     - ``sparsity_dimension``
     - Sparse dimension, or ``-1`` for a non-sparse constant. Values below ``-1`` are invalid.
   * - 8
     - 8
     - ``size``
     - Constant data size in bytes, excluding any padding.
   * - 16
     - 8
     - ``offset``
     - Offset in bytes from the start of the payload region.

Constant payload entries are stored as raw bytes. The encoder pads each payload entry to an 8-byte boundary, but
``size`` always describes the unpadded constant data length returned by the decoder.

.. caution::
   The fixed header and raw constants section store fixed-width integer fields without endian conversion. The target
   host and the host that created the VGF file must use the same endianness for these raw portions.
