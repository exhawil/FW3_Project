# ImageView neural upscaling models

- `ArtCNN-C4F16.onnx` is derived from the [ArtCNN C4F16 ONNX release model](https://github.com/Artoriuz/ArtCNN/tree/0837e5326e710f49e2ab0a8d995da0708047442e/ONNX). The upstream SHA-256 is `7a6436299b8c757dbb7084ac39a25c310db1941133e73d1ee3e74c8b3bddc1ca`. The original graph uses 2× luma upscaling. The distributed model fixes the input tile at 256×256 and expresses the same operators at opset 13.
- `SPANV2-x4.onnx` is derived from the [XiaomiMM submission and checkpoint in the NTIRE 2026 repository](https://github.com/Amazingren/NTIRE2026_ESR/tree/4592ce6db68b395699f13e7e2a4e3baf317ef1c6). The upstream checkpoint `model_zoo/team22_spanv2_c2.pth` has SHA-256 `fca2743272b8a7fb32931ed3287454173c7d209f204cb2f58084ee868414d371`. The distributed model uses the 32-channel, 4× RGB configuration and the reference convolution and multiplication attention path. It was exported at opset 13 with a 256×256 input tile.

Both distributed graphs use FP16 weights and internal activations, with FP32 input and output adapters. The upstream licenses accompany the models. ImageView uses the Windows inbox `Windows.AI.MachineLearning` DirectX GPU backend.
