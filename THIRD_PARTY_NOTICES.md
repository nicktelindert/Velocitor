# Third-party licensing

The [MIT license](LICENSE) applies to Velocitor's own source code, including
Photex. It does not relicense third-party software, model weights, or original
Terminal Velocity game content.

## Original game data

Original game content remains copyrighted by its respective rights holders.
Users must supply their own legally obtained game data. Do not commit or bundle
original archives, executables, textures, models, levels, music, sound effects,
or movies in source distributions, binary releases, or installers.
Converted or AI-enhanced copies of original assets are not automatically free
to redistribute and must not be bundled either.

## Linked dependencies

| Component | Upstream license | Reference |
| --- | --- | --- |
| SDL3 | zlib | [SDL license](https://github.com/libsdl-org/SDL/blob/main/LICENSE.txt) |
| libopenmpt | BSD-3-Clause | [OpenMPT license](https://github.com/OpenMPT/openmpt/blob/master/LICENSE) |
| libpng | PNG Reference Library License | [libpng license](https://github.com/pnggroup/libpng/blob/libpng16/LICENSE) |
| FreeType | FTL/GPL-2.0 dual license | [FreeType license](https://github.com/freetype/freetype/blob/master/docs/FTL.TXT) |
| Vulkan loader | Primarily Apache-2.0, with permissively licensed exceptions | [Vulkan loader license](https://github.com/KhronosGroup/Vulkan-Loader/blob/main/LICENSE.txt) |

These components retain their own licenses. Preserve the copyright notices,
license texts, and other notices required by the exact versions distributed.
Also check transitive dependencies and platform runtime libraries when
packaging binaries.

## Bundled fonts

- **Anton** (`assets/fonts/Anton-Regular.ttf`): the modern menu typeface, an
  Impact-style heavy condensed design by Vernon Adams, licensed under the
  [SIL Open Font License 1.1](assets/fonts/OFL.txt). The license text ships
  alongside the font and must accompany any redistribution of the font file.

## External programs and models

- **FFmpeg:** recording starts a separate executable; Velocitor does not link
  FFmpeg libraries. FFmpeg is LGPL-2.1-or-later by default, with optional
  GPL-covered components. Its actual configuration and dependencies determine
  the applicable terms. If bundling it, check redistribution eligibility,
  include the required notices, and satisfy corresponding-source obligations.
  An `--enable-nonfree` build is not redistributable under FFmpeg's stated terms.
  See [FFmpeg's legal information](https://ffmpeg.org/legal.html).
- **Upscayl NCNN Vulkan runtime:** the optional AI enhancement starts an
  external AGPL-3.0 runtime. No runtime binary is committed to this repository,
  but release AppImages bundle the unmodified, pinned runtime next to the game
  and execute it as a separate process. AGPL-3.0 compliance is provided by
  shipping the runtime license and source reference inside the AppImage
  (`ai-clearreality/LICENSE` and `ai-clearreality/PROVENANCE.txt`); the runtime
  is used unmodified. See the
  [runtime license](https://github.com/upscayl/upscayl-ncnn/blob/master/LICENSE).
- **ClearRealityV1:** release AppImages bundle the converted model weights,
  relying on the author's Apache-2.0 declaration in the pinned HuggingFace
  repository that the model is downloaded from. Be aware that OpenModelDB
  lists a conflicting CC-BY-NC-SA-4.0 license for this model; that conflict is
  unresolved. Distributors should verify redistribution rights before
  publishing. The bundled component preserves the author's model card,
  license text, and conversion provenance. See the
  [pinned model card](https://huggingface.co/Kim2091/ClearRealityV1/blob/6bfd32e08342ad5d8ae5ac2fd6629a72d525c76e/README.md).
- **Build and conversion tools:** CMake, compilers, glslangValidator, and pnnx
  are tools, not linked game libraries. Using them does not by itself impose
  their licenses on independently authored input code. Redistributing the tools
  or incorporating their code requires checking their respective licenses.

## Release checklist

- Exclude original game data and derived asset caches.
- Keep external AI runtimes and model weights user-provided unless their
  redistribution requirements have been reviewed and satisfied. Release
  AppImages bundle the pinned Upscayl runtime and ClearRealityV1 model; the
  Apache-2.0 declaration in the author's model card is treated as
  authoritative, while the conflicting OpenModelDB listing remains documented
  above.
- Inventory the exact third-party binaries, versions, build options, and
  transitive dependencies included in a release.
- Ship their required license texts and notices and provide corresponding
  source or other compliance materials where required.
- Verify the provenance and license of any imported source code separately;
  the project's MIT license cannot override an upstream license.

This document is an inventory and packaging guide, not a complete license
bundle for redistributed third-party binaries.
