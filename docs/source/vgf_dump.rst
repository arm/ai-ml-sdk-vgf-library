VGF Dump Tool
=============

After you have built the VGF Library, a vgf_dump binary is produced as an artifact. The vgf_dump binary is a tool with multiple functions:

- You can use the vgf_dump tool to inspect the contents of the .vgf files.
- The tool can dump SPIR-V™ module binary data embedded in the VGF.
- The tool can dump constant buffers data embedded in the VGF.
- You can use vgf_dump to generate a scenario description JSON file
  template to use with `Scenario Runner`. The scenario template sets up all the input
  and output resource bindings which are setup with placeholder filenames. Therefore, you
  only need to point the resources to the actual file paths.

An example usage of vgf_dump is the following:

.. code-block:: bash

  vgf_dump --input input.vgf

Which outputs the human-readable json representation of the VGF file.

For more information the help output can be consulted:

.. code-block:: bash

  vgf_dump --help

.. literalinclude:: ../generated/vgf_dump_help.txt
    :language: text

`--dump-spirv`
--------------

This option outputs the raw SPIR-V™ data of the given module index to stdout. `--dump-spirv` is incompatible with `--dump-glsl`, `--dump-hlsl`, `--dump-constant`, and `--scenario-template` options.


`--dump-glsl`
-------------

This option outputs the GLSL module code at the given module index to stdout. `--dump-glsl` is incompatible with `--dump-spirv`, `--dump-hlsl`, `--dump-constant`, and `--scenario-template` options.


`--dump-hlsl`
-------------

This option outputs the HLSL module code at the given module index to stdout. `--dump-hlsl` is incompatible with `--dump-spirv`, `--dump-glsl`, `--dump-constant`, and `--scenario-template` options.


`--dump-constant`
-----------------

This option outputs the contents of the constant at the given index to stdout.
If the `--output <file.npy>` option is provided, the contents are saved to the specified NumPy file.
For a block-scaled constant, `--output weights.npy` writes values to `weights.npy`
and E8M0 scales to `weights_scale.npy` in the same directory.
The files preserve encoded bytes. For FP4/FP6, the NumPy value shape describes the packed byte layout.
Use `--output <file.bin>` to save raw bytes, or omit `--output` to write them to stdout.

`--dump-constant` is incompatible with `--dump-spirv`, `--dump-glsl`, `--dump-hlsl`, and `--scenario-template` options.


`--scenario-template`
---------------------

This option outputs a template scenario file. The ML SDK Scenario Runner uses the template scenario file as an input file. The template scenario file describes what the scenario runner must execute. You must manually edit some file paths in the template scenario file.
Shader resources and substitutions with placeholder paths are generated only for compute modules without embedded shader code.

By default, the graph resource's ``src`` is relative to the output scenario's
directory, matching Scenario Runner's CLI resource-path resolution. For example::

  vgf_dump --input test/resources/model.vgf --output test/scenario.json --scenario-template

This writes ``resources/model.vgf`` as the graph source. Colocated VGF and
scenario files produce just the VGF filename. When writing to standard output
using ``--output -``, the graph source contains only the VGF filename because
there is no output directory to use.

Use ``--scenario-base-dir DIR`` with ``--scenario-template`` to override the base
directory, including when writing to standard output or generating a temporary
scenario that will be moved later. Choose the scenario's final directory as the
base. Relative input, output and base-directory arguments are interpreted from
the tool's current working directory. Only the graph source changes; other
template paths still need to be supplied by the caller.

The paths are calculated lexically without resolving symbolic links; the base
directory need not exist yet. Parent-directory components (``..``) are allowed.
If no relative path can be formed, such as between different filesystem drives,
the tool reports an error. Moving the artifacts preserves the graph reference
only if their relative folder layout is preserved.

`--scenario-template` is incompatible with `--dump-spirv`, `--dump-glsl`, `--dump-hlsl`, and `--dump-constant` options. For example, after creating a simple VGF file, the `--scenario-template` option produces:

.. code-block:: json

  {
      "commands": [
          {
              "dispatch_graph": {
                  "bindings": [
                      {
                          "id": 0,
                          "resource_ref": "input_0_ref",
                          "set": 0
                      },
                      {
                          "id": 1,
                          "resource_ref": "output_0_ref",
                          "set": 0
                      }
                  ],
                  "graph_ref": "vgf_graph_ref",
                  "shader_substitutions": []
              }
          }
      ],
      "resources": [
          {
              "graph": {
                  "src": "maxpool.vgf",
                  "uid": "vgf_graph_ref"
              }
          },
          {
              "tensor": {
                  "dims": [
                      1,
                      16,
                      16,
                      16
                  ],
                  "format": "VK_FORMAT_R8_SINT",
                  "shader_access": "readonly",
                  "src": "TEMPLATE_PATH_TENSOR_INPUT_0",
                  "uid": "input_0_ref"
              }
          },
          {
              "tensor": {
                  "dims": [
                      1,
                      8,
                      8,
                      16
                  ],
                  "dst": "TEMPLATE_PATH_TENSOR_OUTPUT_0",
                  "format": "VK_FORMAT_R8_SINT",
                  "shader_access": "writeonly",
                  "uid": "output_0_ref"
              }
          }
      ]
  }

For a block-scaled tensor, the tensor's ``src`` path is for values and its ``block_scaling``'s ``src`` path is for scales:

.. code-block:: json

  "block_scaling": {
      "block_shape": [32],
      "format": "E8M0",
      "src": "TEMPLATE_PATH_TENSOR_INPUT_SCALE_0"
  }

For a block-scaled output, both paths use ``dst``.

Every graph segment marked as an external data-graph binary adds a ``raw_data`` path placeholder and a
``dispatch_graph.data_graph_binaries`` entry to the scenario template. Supply the binary paths and any pipeline
selectors in the scenario.
