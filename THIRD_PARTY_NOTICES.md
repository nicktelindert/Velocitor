# Third-party licensing

The [GNU GPL-3.0](LICENSE) applies to Velocitor's own source code, including
Photex. It does not relicense third-party software or original Terminal
Velocity game content.

## Original game data

Original game content remains copyrighted by its respective rights holders.
Users must supply their own legally obtained game data. Do not commit or bundle
original archives, executables, textures, models, levels, music, sound effects,
or movies in source distributions, binary releases, or installers.
Converted copies of original assets are not automatically free
to redistribute and must not be bundled either.

## Linked dependencies

| Component | Upstream license | Reference |
| --- | --- | --- |
| SDL3 | zlib | [SDL license](https://github.com/libsdl-org/SDL/blob/main/LICENSE.txt) |
| libopenmpt | BSD-3-Clause | [OpenMPT license](https://github.com/OpenMPT/openmpt/blob/master/LICENSE) |
| miniz (Windows updater) | MIT | [miniz license](https://github.com/richgel999/miniz/blob/3.0.2/LICENSE) |
| libpng | PNG Reference Library License | [libpng license](https://github.com/pnggroup/libpng/blob/libpng16/LICENSE) |
| ncnn (vendored via FetchContent) | BSD-3-Clause | [ncnn license](https://github.com/Tencent/ncnn/blob/master/LICENSE) |
| bc7enc (vendored via FetchContent) | MIT / Public Domain (Unlicense) | [bc7enc license](https://github.com/richgel999/bc7enc/blob/master/LICENSE) |
| Real-ESRGAN animevideov3 x2 model | MIT | [Real-ESRGAN-ncnn-vulkan](https://github.com/xinntao/Real-ESRGAN-ncnn-vulkan) |
| Real-ESRGAN x4plus model | BSD-3-Clause | [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN) |

These components retain their own licenses. Preserve the copyright notices,
license texts, and other notices required by the exact versions distributed.
Also check transitive dependencies and platform runtime libraries when
packaging binaries.

## AI upscaler

- **ncnn** (fetched at configure time from `github.com/Tencent/ncnn`): the
  BSD-3-Clause high-performance inference framework by Tencent; statically
  linked, with the Vulkan compute backend when a device is available and the
  CPU path otherwise.
- **Real-ESRGAN animevideov3 x2** (`assets/ai/realesr-animevideov3-x2.param/.bin`):
  the MIT-licensed model by Xintao Wang (xinntao/Real-ESRGAN, ncnn conversion
  from xinntao/Real-ESRGAN-ncnn-vulkan). It upscales the frontend artwork,
  the status bar and the notice banners 2x once at load time. Preserve the
  MIT copyright notice with any redistribution.
- **Real-ESRGAN x4plus** (`assets/ai/realesrgan-x4plus.param/.bin`): the
  BSD-3-Clause general-purpose model by Xintao Wang (xinntao/Real-ESRGAN,
  ncnn conversion from the official realesrgan-ncnn-vulkan package). The
  optional level-texture upscaling runs it at 4x and downsamples the result
  to the 2x the texture pipeline uses. A user-supplied 2x model in
  `assets/ai/level-x2.param/.bin` takes precedence. Preserve the BSD-3-Clause
  copyright notice with any redistribution.

## External programs

- **FFmpeg:** recording starts a separate executable; Velocitor does not link
  FFmpeg libraries. FFmpeg is LGPL-2.1-or-later by default, with optional
  GPL-covered components. Its actual configuration and dependencies determine
  the applicable terms. If bundling it, check redistribution eligibility,
  include the required notices, and satisfy corresponding-source obligations.
  An `--enable-nonfree` build is not redistributable under FFmpeg's stated terms.
  See [FFmpeg's legal information](https://ffmpeg.org/legal.html).
- **Build tools:** CMake, compilers, and glslangValidator
   are tools, not linked game libraries. Using them does not by itself impose
   their licenses on independently authored input code. Redistributing the tools
   or incorporating their code requires checking their respective licenses.

## Release checklist

- Exclude original game data and derived asset caches.
- Ship the GPL-3.0 license text with any binary release, and provide
  corresponding source for the combined work.
- Inventory the exact third-party binaries, versions, build options, and
  transitive dependencies included in a release.
- Ship their required license texts and notices and provide corresponding
  source or other compliance materials where required.
- Verify the provenance and license of any imported source code separately;
  the project's GPL-3.0 license cannot override an upstream license.

This document is an inventory and packaging guide, not a complete license
bundle for redistributed third-party binaries.
