# Shaders from Britannia Relit
`occlusion.frag`, `blur.frag`, `lighting.frag`, `post.frag`, `ao.frag`, `glow.frag`, `bloom.frag`, `frame.glsl` and
`trace.glsl`, and the SPIR-V headers `*.frag.spv.h`, are copied unchanged from
Britannia Relit (https://github.com/britannia-relit/britannia-relit), commit
`f2fdb21680d1b3383d1d5e1d78c749745df64479`, `imagewin/shaders/`.
Copyright (C) 2026 Britannia Relit, GPL-2.0-or-later (headers kept in each file).
Changed from there: nothing in the shaders; each `*.frag.spv.h` has a `// clang-format off` first line. For DXIL only,
`compile_gpuworld.py` adds the vertex shader's unused `v_color` (TEXCOORD0) to each pixel shader's HLSL input, so D3D12
links the two stages (`link_inputs`).

The engine embeds them as `../gpuworld_spirv.h`, `../gpuworld_metal.h` and
`../gpuworld_dxil.h`, made by `../compile_gpuworld.py`:

    python3 ../compile_gpuworld.py --format local     # SPIR-V and Metal (spirv-cross)
    python3 ../compile_gpuworld.py --format dxil      # needs dxc: CI makes it

By default the SPIR-V is the `*.frag.spv.h` words, so no glslang is needed and the
output is the same everywhere. `--from-source --out DIR` builds the `.frag` files
with glslangValidator instead (CI does this to check the GLSL still compiles).
The Metal step follows Britannia Relit's `spv_to_msl.py` (also GPL-2.0-or-later;
same spirv-cross options, no `--metallib`). The vertex shader is the full-screen
triangle of `imagewin/shaders/scalefx.vert`.
None of their sounds (CC BY-NC) are taken.
