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

The algorithm estimates a common row-wise illumination signal by removing each image column's slowly varying vertical content before aggregating the residual across the row. It then checks spectral concentration and repeat correlation, supports wider band spacing (up to 1,024 rows by default, subject to at least three repeats in the frame), fits the coherent periodic component, and applies a bounded inverse row gain. This is intended to avoid relying on one global row-median profile, which can be dominated by a portrait subject or background.

A no-detection result is now a byte-for-byte copy when input and output formats match: it does not re-encode JPEG pixels or discard metadata. For corrected JPEGs, the CLI writes at quality 100 and copies the original JPEG APP/COM segments (including EXIF/XMP, ICC and IPTC metadata) into the corrected file. This is not a universal reconstruction method: clipped bands, strong horizontal scene structures, mixed lighting, and spatially local flicker may not be recoverable from a single image. Always compare the result with the original.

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
2. [x] Implement the common-mode row-profile correction engine and CLI, including wide-period flicker detection.
3. [x] Add synthetic regression tests and Windows/Linux CI configuration.
4. [ ] Validate correction strength and false-positive behaviour against original-resolution A6400 JPEGs showing the artefact.
5. [x] Add an initial Windows GUI with original/corrected previews and one-click processing.
6. [ ] Improve metadata preservation, add higher-bit-depth processing and validate with original-resolution A6400 JPEGs.
7. [ ] Build a Photoshop UXP Hybrid panel around the same native C++ engine.
8. [ ] Add ARW support and evaluate RAW-domain correction.
9. [ ] Integrate the validated engine into Darkroom PC.

## License

This project is licensed under the GNU General Public License, version 2 or (at your option) any later version. See LICENSE.

This program is distributed WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU GPL for details.
