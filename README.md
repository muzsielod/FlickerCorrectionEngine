# FlickerCorrectionEngine

A conservative post-processing engine for detecting and reducing horizontal exposure banding caused by flickering indoor lighting interacting with rolling-shutter sensor readout. The initial target is photographs from the Sony A6400, while keeping the processing core camera-independent.

> **Development status: experimental.** The repository contains a C++ processing library, command-line tool, and an initial one-click Windows WPF interface. It is not a Sony camera firmware plugin and does not change source files in place. A Photoshop UXP Hybrid panel and direct ARW/RAW support are later milestones.

## Goals

- Detect periodic horizontal luminance variation rather than treating every horizontal edge as flicker.
- Estimate a row-wise exposure correction in linear-light RGB.
- Preserve image detail, skin texture, colour and natural photographic grain.
- Leave images untouched when the detector does not find a sufficiently strong flicker signature.
- Keep original files unchanged and write corrected output to a separate path.
- Support batch processing in a future desktop front end.

## Initial scope

The first implementation targets JPEG, PNG and TIFF through OpenCV. ARW decoding is intentionally deferred until the JPEG correction engine has been validated against full-resolution A6400 examples. RAW support will require a dedicated decoder such as LibRaw and a separate RAW-domain processing path.

The algorithm is deliberately conservative. It analyses a robust per-row log-luminance profile, removes broad vertical scene trends, checks both narrow-band spectral concentration and repeat correlation across the frame, and applies a bounded inverse row gain. Requiring repeated structure helps reject isolated horizontal scene edges. This is not a universal reconstruction method: clipped bands, strong subject edges, mixed lighting, and spatially local flicker may not be recoverable from a single image. Always compare the result with the original.

The initial OpenCV command-line path decodes to 8-bit colour pixels. It does not yet preserve all camera metadata/EXIF fields, and it is not a replacement for a RAW processor. The desktop application must address metadata retention before being treated as a finished photo workflow.

## Build

Requirements:
- CMake 3.21 or newer
- C++17 compiler
- OpenCV 4.x (core, imgproc, imgcodecs)

### Windows (Visual Studio + vcpkg)

Install OpenCV with vcpkg, then configure with the vcpkg toolchain:

~~~powershell
cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE="$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
~~~

### Linux

Install the OpenCV development package, then:

~~~bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
~~~

## Windows application

An initial WPF interface is available under `windows/FlickerCorrectionApp`. It provides a simple workflow: open a photograph, click **Process**, and receive a corrected copy beside the original. The original is never overwritten.

See [windows/README.md](windows/README.md) for requirements and packaging instructions. On Windows, set `VCPKG_ROOT` and run:

~~~powershell
.\scripts\build-windows.ps1
~~~

The packaged application and its native engine are written to `publish`.

## Command line

~~~text
flicker-correct input.jpg output.jpg [--strength 0.0..1.0] [--force]
~~~

- --strength: correction amount; defaults to a conservative value.
- --force: bypasses the automatic confidence gate. Use only when you have visually confirmed banding; it does not make missing image information recoverable.

The tool reports its estimated periodicity/confidence and whether correction was applied. It never overwrites the input path.

## Quality principles

- No artificial grain, denoising, skin retouching, sharpening or beauty processing.
- No global colour grading or creative look.
- No automatic correction when the evidence for periodic banding is weak.
- Corrections are made in linear-light RGB to avoid applying exposure gains directly in gamma-encoded JPEG values.
- The correction is bounded to reduce the risk of amplifying noise or clipping.

## Roadmap

1. [x] Establish project structure and GPL-2.0-or-later licensing.
2. [x] Implement the first conservative row-profile correction engine and CLI.
3. [x] Add synthetic regression tests and Windows/Linux CI configuration.
4. [ ] Validate the correction against original-resolution A6400 JPEGs showing the artefact.
5. [x] Add an initial Windows GUI with original/corrected previews and one-click processing.
6. [ ] Improve metadata preservation, add higher-bit-depth processing and validate with original-resolution A6400 JPEGs.
7. [ ] Build a Photoshop UXP Hybrid panel around the same native C++ engine.
8. [ ] Add ARW support and evaluate RAW-domain correction.
9. [ ] Integrate the validated engine into Darkroom PC.

## License

This project is licensed under the GNU General Public License, version 2 or (at your option) any later version. See LICENSE.

This program is distributed WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU GPL for details.
