# Windows application

FlickerCorrection is a small WPF front end for the C++ correction engine.

## User workflow

1. Open a JPEG, PNG, TIFF, BMP or WebP photograph.
2. Click **Process**.
3. The application creates a new file beside the original, named
   `<original>_flicker-corrected.<extension>`.
4. The corrected copy appears beside the original preview. The source file is
   never overwritten.

The initial UI uses the common-mode row detector at 80% correction strength.
It analyses each column's vertical brightness variation, then looks for repeated
row changes shared across the image. If no sufficiently reliable periodic
banding is detected, the engine copies the source file byte-for-byte when the
output extension matches; it does not re-encode an unchanged JPEG.

## Build and package

Use Windows 10/11, Visual Studio Build Tools with C++, CMake 3.21+, .NET 8 SDK,
and vcpkg. Install OpenCV through the repository's vcpkg manifest.

Set `VCPKG_ROOT`, then run from PowerShell:

~~~powershell
.\scripts\build-windows.ps1
~~~

The distributable files are placed in `publish`. The app looks for the native
engine in `publish/engine`; keep the engine executable and its OpenCV runtime
DLLs together.

## Current limitations

- The native engine currently decodes 8-bit BGR images through OpenCV.
- Corrected JPEGs retain the source APP/COM metadata segments (including EXIF,
  XMP and ICC profiles); non-JPEG metadata retention is not yet implemented.
- Sony ARW files are not supported by this first UI build.
- The output is a corrected raster copy, not a Photoshop adjustment layer.
- Compare the result with the original. Strong clipping, localised flicker and
  lost sensor information cannot be perfectly reconstructed from one image.
