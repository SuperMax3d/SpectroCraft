# Third-party notices

SpectroCraft itself is licensed under the GNU Affero General Public License
v3.0 (see `LICENSE`). It includes, links against or loads at runtime the
third-party components listed below. Each remains under its own licence; the
full licence texts ship in the folders indicated. More background (usage,
build options, model weights) is in `third_party/licenses/NOTICE.md`.

## Libraries included in the source tree or distributed with the binaries

| Component | Version | Licence | Licence file(s) | Upstream |
|---|---|---|---|---|
| JUCE framework | 9.0.4 | AGPL-3.0 (dual-licensed with the commercial JUCE licence; SpectroCraft uses it under the AGPLv3) | `extern/JUCE/LICENSE.md` | https://juce.com — https://github.com/juce-framework/JUCE |
| FFmpeg (libavformat, libavcodec, libavutil, libswresample; audio-only build, no GPL / nonfree parts) | 7.1.1 | LGPL-2.1-or-later | `extern/ffmpeg/licensing/LICENSE.md`, `extern/ffmpeg/licensing/COPYING.LGPLv2.1` | https://ffmpeg.org — source tag `n7.1.1`, configure options in `extern/ffmpeg/build.sh` |
| SoundTouch audio processing library — Copyright (c) Olli Parviainen | 1.7.1 | LGPL-2.1-or-later | `extern/soundtouch/LICENSE.txt` | https://www.surina.net/soundtouch |
| SoX Resampler library (SoXR) — Copyright (c) 2007-18 robs@users.sourceforge.net | 0.1.3 | LGPL-2.1-or-later | `extern/soxr/LICENCE`, `extern/soxr/COPYING.LGPL`, `extern/soxr/AUTHORS` | https://sourceforge.net/projects/soxr/ |
| WavPack (library; the part that reads and writes PCM and floating point files) — Copyright (c) 1998 - 2025 David Bryant | 5.9.0 | BSD-3-Clause | `extern/wavpack/COPYING` | https://www.wavpack.com — https://github.com/dbry/WavPack |
| Intel Distribution of OpenVINO Toolkit runtime (openvino, CPU plugin, IR frontend, oneTBB redistributables) | 2024.6 | Apache-2.0 | `extern/OpenVINO/licensing/LICENSE`, `extern/OpenVINO/licensing/Apache_license.txt`, `extern/OpenVINO/licensing/redist.txt` | https://github.com/openvinotoolkit/openvino |
| whisper.cpp prebuilt binaries (whisper, ggml, ggml-base, ggml-cpu-*, llama) — Copyright (c) Georgi Gerganov and the whisper.cpp / ggml contributors | b5454 | MIT | `extern/whisper-b5454/README.md` (licence section) | https://github.com/ggml-org/whisper.cpp |
| AprilTag 3 (detector and tag36h11 family; mobile app only) — Copyright (C) 2013-2016, The Regents of The University of Michigan | commit b7c0ebe | BSD-2-Clause | `extern/apriltag/LICENSE.md` | https://github.com/AprilRobotics/apriltag |
| Source Sans 3 typeface (Regular, Semibold; embedded as the UI font) — Copyright 2010-2024 Adobe, with Reserved Font Name 'Source' | 3.052 | SIL Open Font License 1.1 | `third_party/licenses/SourceSans3-OFL.md` | https://github.com/adobe-fonts/source-sans |

## Code ported from third-party projects

| Component | Licence | Where | Upstream |
|---|---|---|---|
| DeepFilterNet DSP and DenseUNet model runner ported from Intel's OpenVINO AI plugins for Audacity — Copyright (C) 2024 Intel Corporation | GPL-3.0-only | `src/AI/DfStft.*`, `src/AI/DeepFilter*.*`, `src/AI/DenseUnetModel.*`, `include/AI/*`; licence text in `third_party/licenses/GPL-3.0-intel-deepfilternet.txt` | https://github.com/intel/openvino-plugins-ai-audacity |

## Components downloaded on demand (not distributed with SpectroCraft)

These are fetched by the user from their upstream locations at first use and
stay under their upstream terms:

- AI model weights (DeepFilterNet, DenseUNet, Whisper checkpoints): see the
  "Model weights" table in `third_party/licenses/NOTICE.md`.
- The audio.cpp command-line tool (`audiocpp_cli`, release v0.9.7, with the
  ggml and C++ runtime DLLs of its Windows builds) and its SAM-Audio /
  HTDemucs / FlashSR / AudioSR model files, used by Stem Separation and Super
  Resolution: https://github.com/0xShug0/audio.cpp and the
  `audio-cpp` organisation on Hugging Face. Check those repositories for their
  licences before redistributing them.
- The Generate AI models (issue #131), chosen because their licences allow
  personal and commercial use:
  - MOSS-SoundEffect v2 (Small SFX) by the OpenMOSS team: Apache-2.0,
    https://huggingface.co/OpenMOSS-Team/MOSS-SoundEffect-v2.0 (GGUF
    conversion from `audio-cpp/audio.cpp-gguf`).
  - Magenta RealTime 2 Small and Base (Small Music, Medium Music) by Google
    DeepMind: weights under CC-BY-4.0, code under Apache-2.0, plus Google's
    usage terms (no content that infringes the rights of others; Google
    claims no rights in the outputs), https://huggingface.co/google/magenta-realtime-2
    (GGUF conversion from `audio-cpp/Magenta-RealTime-2-GGUF`).
  Stable Audio 3 is not offered: the Stability AI Community License limits
  free commercial use to organisations under USD 1M of yearly revenue and
  requires registration.

## Licence texts

- GNU LGPL v2.1: `extern/ffmpeg/licensing/COPYING.LGPLv2.1`,
  `extern/soundtouch/LICENSE.txt`, `extern/soxr/COPYING.LGPL`
- Apache License 2.0: `extern/OpenVINO/licensing/Apache_license.txt`
- GNU GPL v3: `third_party/licenses/GPL-3.0-intel-deepfilternet.txt`
- SIL Open Font License 1.1: `third_party/licenses/SourceSans3-OFL.md`
- BSD 2-Clause: `extern/apriltag/LICENSE.md`
- BSD 3-Clause: `extern/wavpack/COPYING`
- GNU AGPL v3: `LICENSE`
