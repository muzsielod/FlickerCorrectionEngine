/*
 * FlickerCorrectionEngine command-line application.
 * Copyright (C) 2026 muzsielod
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See LICENSE.
 */

#include "flicker/flicker_correction.hpp"

#include <opencv2/imgcodecs.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void printUsage() {
    std::cout
        << "FlickerCorrectionEngine 0.1.0 (experimental)\n"
        << "Copyright (C) 2026 muzsielod - GPL-2.0-or-later\n"
        << "This program comes with NO WARRANTY. See LICENSE.\n\n"
        << "Usage:\n"
        << "  flicker-correct <input-image> <output-image> [--strength 0.0..1.0] [--force]\n\n"
        << "Supported input: formats readable by OpenCV as 8-bit colour images.\n"
        << "The input is never overwritten. Review output against the original.\n";
}

bool isJpegPath(const std::filesystem::path& path) {
    std::string extension = path.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
        [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return extension == ".jpg" || extension == ".jpeg";
}

std::vector<unsigned char> readBinaryFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Could not read file: " + path.string());
    }
    return std::vector<unsigned char>(
        std::istreambuf_iterator<char>(input),
        std::istreambuf_iterator<char>());
}

void writeBinaryFile(
    const std::filesystem::path& path,
    const std::vector<unsigned char>& bytes
) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw std::runtime_error("Could not write file: " + path.string());
    }
    output.write(reinterpret_cast<const char*>(bytes.data()),
        static_cast<std::streamsize>(bytes.size()));
    if (!output) {
        throw std::runtime_error("Failed while writing file: " + path.string());
    }
}

bool preserveJpegMetadata(
    const std::filesystem::path& source_path,
    const std::filesystem::path& output_path
) {
    const auto source = readBinaryFile(source_path);
    auto output = readBinaryFile(output_path);
    const auto isJpeg = [](const std::vector<unsigned char>& bytes) {
        return bytes.size() >= 4 &&
            bytes[0] == 0xFF && bytes[1] == 0xD8;
    };
    if (!isJpeg(source) || !isJpeg(output)) {
        return false;
    }

    // Copy EXIF/XMP (APP1), ICC (APP2), IPTC (APP13), Adobe (APP14),
    // other APP metadata and COM segments from the original JPEG.
    std::vector<unsigned char> metadata;
    std::size_t position = 2;
    while (position + 1 < source.size()) {
        const std::size_t marker_start = position;
        if (source[position] != 0xFF) break;
        while (position < source.size() && source[position] == 0xFF) ++position;
        if (position >= source.size()) break;

        const unsigned char marker = source[position++];
        if (marker == 0xDA || marker == 0xD9) break;
        if (marker == 0xD8 || marker == 0x01 ||
            (marker >= 0xD0 && marker <= 0xD7)) continue;
        if (position + 2 > source.size()) break;

        const std::size_t segment_length =
            (static_cast<std::size_t>(source[position]) << 8) |
            static_cast<std::size_t>(source[position + 1]);
        if (segment_length < 2 || position + segment_length > source.size()) break;

        if ((marker >= 0xE1 && marker <= 0xEF) || marker == 0xFE) {
            metadata.insert(metadata.end(),
                source.begin() + static_cast<std::ptrdiff_t>(marker_start),
                source.begin() + static_cast<std::ptrdiff_t>(position + segment_length));
        }
        position += segment_length;
    }

    if (metadata.empty()) return true;

    // Keep the new JPEG's JFIF APP0 header, then insert original metadata
    // before quantisation/Huffman tables and the image scan.
    position = 2;
    if (position + 4 <= output.size() && output[position] == 0xFF) {
        std::size_t marker_position = position;
        while (marker_position < output.size() && output[marker_position] == 0xFF)
            ++marker_position;
        if (marker_position < output.size() && output[marker_position] == 0xE0 &&
            marker_position + 3 <= output.size()) {
            const std::size_t length_position = marker_position + 1;
            const std::size_t segment_length =
                (static_cast<std::size_t>(output[length_position]) << 8) |
                static_cast<std::size_t>(output[length_position + 1]);
            const std::size_t segment_end = length_position + segment_length;
            if (segment_length >= 2 && segment_end <= output.size())
                position = segment_end;
        }
    }

    std::vector<unsigned char> combined;
    combined.reserve(output.size() + metadata.size());
    combined.insert(combined.end(), output.begin(),
        output.begin() + static_cast<std::ptrdiff_t>(position));
    combined.insert(combined.end(), metadata.begin(), metadata.end());
    combined.insert(combined.end(),
        output.begin() + static_cast<std::ptrdiff_t>(position), output.end());
    writeBinaryFile(output_path, combined);
    return true;
}

bool samePath(const std::filesystem::path& first,
              const std::filesystem::path& second) {
    std::error_code error;
    const auto first_absolute = std::filesystem::absolute(first, error).lexically_normal();
    if (error) {
        return false;
    }
    const auto second_absolute = std::filesystem::absolute(second, error).lexically_normal();
    if (error) {
        return false;
    }
    if (first_absolute == second_absolute) {
        return true;
    }
    error.clear();
    return std::filesystem::exists(first_absolute) &&
        std::filesystem::exists(second_absolute) &&
        std::filesystem::equivalent(first_absolute, second_absolute, error) &&
        !error;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        printUsage();
        return argc == 2 && std::string(argv[1]) == "--help" ? 0 : 2;
    }

    const std::filesystem::path input_path(argv[1]);
    const std::filesystem::path output_path(argv[2]);

    if (samePath(input_path, output_path)) {
        std::cerr << "Error: input and output paths must be different.\n";
        return 2;
    }

    fce::CorrectionOptions options;
    for (int index = 3; index < argc; ++index) {
        const std::string argument(argv[index]);
        if (argument == "--force") {
            options.force = true;
        } else if (argument == "--strength") {
            if (index + 1 >= argc) {
                std::cerr << "Error: --strength requires a value.\n";
                return 2;
            }
            try {
                std::size_t parsed = 0;
                options.strength = std::stod(argv[++index], &parsed);
                if (parsed != std::string(argv[index]).size() ||
                    options.strength < 0.0 || options.strength > 1.0) {
                    throw std::invalid_argument("out of range");
                }
            } catch (const std::exception&) {
                std::cerr << "Error: strength must be a number from 0.0 to 1.0.\n";
                return 2;
            }
        } else if (argument == "--help") {
            printUsage();
            return 0;
        } else {
            std::cerr << "Error: unknown option " << argument << ".\n";
            printUsage();
            return 2;
        }
    }

    try {
        // Keep the stored sensor orientation unchanged; the original EXIF
        // orientation tag remains valid when it is copied to corrected JPEGs.
        const cv::Mat source = cv::imread(
            input_path.string(),
            cv::IMREAD_COLOR | cv::IMREAD_IGNORE_ORIENTATION);
        if (source.empty()) {
            std::cerr << "Error: could not read input image: " << input_path << '\n';
            return 1;
        }

        fce::CorrectionDiagnostics diagnostics;
        const cv::Mat corrected =
            fce::correctHorizontalFlicker(source, options, &diagnostics);

        std::string input_extension = input_path.extension().string();
        std::string output_extension = output_path.extension().string();
        std::transform(input_extension.begin(), input_extension.end(),
            input_extension.begin(),
            [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        std::transform(output_extension.begin(), output_extension.end(),
            output_extension.begin(),
            [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });

        if (diagnostics.status != fce::CorrectionStatus::Corrected &&
            input_extension == output_extension) {
            // A no-op is a byte-for-byte pass-through. Do not re-encode JPEG
            // pixels or discard ICC/EXIF metadata when the detector rejects it.
            std::filesystem::copy_file(
                input_path, output_path,
                std::filesystem::copy_options::overwrite_existing);
        } else {
            std::vector<int> write_options;
            if (isJpegPath(output_path)) {
                write_options = {cv::IMWRITE_JPEG_QUALITY, 100};
            }

            if (!cv::imwrite(output_path.string(), corrected, write_options)) {
                std::cerr << "Error: could not write output image: " << output_path << '\n';
                return 1;
            }

            if (isJpegPath(input_path) && isJpegPath(output_path)) {
                if (!preserveJpegMetadata(input_path, output_path)) {
                    std::cerr << "Warning: JPEG metadata could not be preserved.\n";
                }
            }
        }

        std::cout << std::fixed << std::setprecision(3)
                  << diagnostics.message << '\n'
                  << "Confidence: " << diagnostics.confidence
                  << " | row-profile RMS: " << diagnostics.profile_rms
                  << " | dominant period: " << diagnostics.dominant_period_rows
                  << " rows\n"
                  << "Applied gain RMS: " << diagnostics.applied_gain_rms
                  << "\nOutput: " << output_path << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Error: " << error.what() << '\n';
        return 1;
    }
}
