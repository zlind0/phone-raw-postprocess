# CCMNet (ICCV 2025)

Dongyoung Kim, Mahmoud Afifi, Dongyun Kim, Michael S. Brown and Seon Joo Kim.
[CCMNet: Leveraging Calibrated Color Correction Matrices for Cross-Camera Color Constancy](https://arxiv.org/abs/2504.07959).
[Source and test_NUS weights](https://github.com/DY112/CCMNet/tree/be0336fd4d15d27752bdc2a6569eb394b0cd2a61)
under [CC BY-NC 4.0](https://creativecommons.org/licenses/by-nc/4.0/).
Non-commercial use only. This project converts the weights to ONNX, replaces FFT with a fixed DFT, exports log gains and implements histogram preprocessing in C++.

Rebuild with Python 3.12, torch 2.6.0 CPU, colour-science 0.4.6, numpy, matplotlib, opencv-python, onnx 1.17 and onnxruntime 1.21.1.
Run `python core/models/export_ccmnet.py PATH_TO_CCMNET` from this project. The script checks the original checkpoint hash and compares the export to the original network.

# ZeroEC CoTF

Ao Li, Jinqiang Yao, Zhenyu Wang, Tao Huang, Yufan Zhu, Fangfang Wu and Weisheng Dong.
[ZeroEC CoTF code and MSEC EMA weights](https://github.com/FALALAS/ZeroEC/tree/1cdd5aae85cf187c5e0486aa17a856d275005777/CoTF)
under MIT, see ZeroEC-LICENSE.txt. This project exports the 256x256 model
with explicit trilinear LUT interpolation and fits global EV to its output.
With the same Python environment and einops 0.8.1, run
`python core/models/export_zeroec.py PATH_TO_ZEROEC/CoTF` to reproduce and check the conversion.
