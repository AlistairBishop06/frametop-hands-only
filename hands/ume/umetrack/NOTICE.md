# UmeTrack research models

These files are derived from Meta's [UmeTrack research release](https://github.com/facebookresearch/UmeTrack/tree/e263ec0844abf73457468a050a75853444d33d69) by Shangchen Han, Po-Chen Wu, Yubo Zhang, Beibei Liu, Linguang Zhang, Zheng Wang, Weiguang Si, Peizhao Zhang, Yujun Cai, Tomas Hodan, Randi Cabezas, Luan Tran, Muzaffer Akbay, Tsz-Ho Yu, Cem Keskin, and Robert Wang. The source checkpoint is `pretrained_models/pretrained_weights.torch` and the generic hand skeleton is `dataset/generic_hand_model.json`.

The checkpoint was exported to ONNX and the image backbone quantized to INT8 using the [UmeFrame exporter](https://github.com/Minty245/UmeFrame/tree/e5ca07ae9df91d70e44e90c5563a96115c7f9c89/tools/umetrack). The exporter calibrates against the first 300 frames of Meta's published sample recording at `UmeTrack_data` revision `355df534a1c761ac416427925485b311f22ce50e`. The generic skeleton was converted to UmeFrame's JSON format. `SHA256SUMS` pins the exact files in this release.

The UmeTrack model files in this directory are licensed under [Creative Commons Attribution-NonCommercial 4.0 International](https://creativecommons.org/licenses/by-nc/4.0/). See the accompanying [LICENSE](LICENSE).
