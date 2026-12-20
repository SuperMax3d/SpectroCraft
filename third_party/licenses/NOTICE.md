# Third-party components & licences

SpectroCraft is licensed under **AGPL-3.0** (see `LICENSE` at the repo root).
The following third-party code is included or used:

| Component | Location | Licence | Notes |
|---|---|---|---|
| JUCE 9.0.4 | `extern/JUCE/` | AGPL-3.0 / commercial JUCE licence, dual-licensed; used under the AGPLv3 (see `extern/JUCE/LICENSE.md`) | Vendored, unmodified except two small defensive patches in the Windows accessibility layer (`juce_Windowing_windows.cpp`: `WM_GETOBJECT` returns no provider; `juce_Accessibility_windows.cpp`: never reports active UIA clients). |
| OpenVINO runtime 2024.6 (headers + DLLs) | `extern/OpenVINO/` | Apache-2.0 (+ model licences, see `extern/OpenVINO/licensing/`) | Used only when `-DSPECTRO_ENABLE_AI=ON`. Loaded at runtime; the app runs without it (delay-loaded import). |
| SoundTouch 1.7.1 — Copyright (c) Olli Parviainen | `extern/soundtouch/` | LGPL-2.1-or-later (`extern/soundtouch/LICENSE.txt`) | Built statically for the time-stretch effect (`src/TimeStretch.cpp`). |
| SoXR resampler | `extern/soxr/` | LGPL-2.1 (`COPYING.LGPL`, `LICENCE`, `AUTHORS`) | Built statically into the exe for Effects → Resample… and internal AI-rate conversion. |
| WavPack 5.9.0 — Copyright (c) 1998 - 2025 David Bryant | `extern/wavpack/` | BSD-3-Clause (`extern/wavpack/COPYING`) | Built statically: reads and saves `.wv` files (`src/WavpackFile.cpp`). Unmodified subset, see `extern/wavpack/README.md`. |
| whisper.cpp b5454 prebuilt binaries (+ ggml, llama.cpp) | `extern/whisper-b5454/` | MIT (see `extern/whisper-b5454/README.md`) | Speech transcription engine: official release DLLs loaded at runtime (`LoadLibrary`), CPU-only via ggml's per-microarchitecture SIMD backends. Only the C API headers are vendored for compilation. |
| FFmpeg 7.1.1 (minimal audio-only build: libavformat, libavcodec, libavutil, libswresample) | `extern/ffmpeg/` | LGPL-2.1-or-later (`extern/ffmpeg/licensing/`) | Reads the audio track of video/audio files. Built without GPL/nonfree parts and without any video decoder; shipped as separate DLLs (replaceable). Source tag `n7.1.1` + exact configure options in `extern/ffmpeg/build.sh`. |
| AprilTag 3 (subset: detector, tag36h11) | `extern/apriltag/` | BSD-2-Clause (`extern/apriltag/LICENSE.md`) | Mobile app only: finds the sound map's printed markers. Unmodified upstream files, see `extern/apriltag/README.md`. |
| DeepFilterNet DSP port | `src/AI/DfStft.*`, `src/AI/DeepFilter*.*`, `include/AI/*` | GPL-3.0-only — Copyright (C) 2024 Intel Corporation | Ported from Intel's `openvino-plugins-ai-audacity` plugin (`mod-openvino/noise_suppression/deepfilternet/`). libtorch replaced by plain C++ on top of SpectroCraft's FFT infrastructure. Full licence text: `GPL-3.0-intel-deepfilternet.txt`. Attribution headers are kept in every ported file. |

## Model weights (not distributed with the source)

Model files are downloaded on demand to `%APPDATA%/SpectroCraft/models/<model-id>/`
(never committed to this repository). Sources and licences:

| Model | Source | Licence |
|---|---|---|
| DeepFilterNet 2 / 3 (OpenVINO IR) | `intel/deepfilternet-openvino` on Hugging Face | See model card in that repo |
| DenseUNet-LL (FP16, Open Model Zoo 2023.0) | Intel Open Source Model Zoo | Apache-2.0 (see model zoo page) |
| All Whisper ggml checkpoints, incl. quantized + large-v3-turbo (`ggml-*.bin`) | `ggerganov/whisper.cpp` on Hugging Face | See the whisper.cpp repo / original paper; weights are OpenAI's Whisper checkpoints — check the upstream terms before commercial use |
| MOSS-SoundEffect v2, Q8_0 GGUF (Effects > Generate AI, Small SFX) | `OpenMOSS-Team/MOSS-SoundEffect-v2.0`, converted in `audio-cpp/audio.cpp-gguf` on Hugging Face | Apache-2.0 |
| Magenta RealTime 2 Small / Base, Q8_0 GGUF (Effects > Generate AI, Small / Medium Music) | `google/magenta-realtime-2`, converted in `audio-cpp/Magenta-RealTime-2-GGUF` on Hugging Face | CC-BY-4.0 (weights) + Google's usage terms; Google claims no rights in generated outputs |

## Resulting licence of SpectroCraft

AGPL-3.0 (JUCE) + GPL-3.0-only (Intel DSP port) + LGPL-2.1 (SoXR) +
LGPL-2.1-or-later (SoundTouch, FFmpeg DLLs) + MIT (whisper.cpp) + Apache-2.0
(OpenVINO runtime) + BSD-3-Clause (WavPack) is compatible; the combined work remains **AGPL-3.0**.
See also `THIRD_PARTY_NOTICES.md` at the repository root.
