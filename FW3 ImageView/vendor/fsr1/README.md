# AMD FidelityFX Super Resolution 1

`ffx_a.h`, `ffx_fsr1.h`, and `LICENSE.txt` are from [GPUOpen-Effects/FidelityFX-FSR, revision a21ffb8](https://github.com/GPUOpen-Effects/FidelityFX-FSR/tree/a21ffb8f6c13233ba336352bdff293894c706575).

`viewer_pass.hlsl` adapts the EASU and RCAS functions to the visible crop of a still image and preserves premultiplied alpha. The Windows SDK compiles both passes at build time.
