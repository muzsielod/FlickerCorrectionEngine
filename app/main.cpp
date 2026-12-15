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

#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>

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
        const cv::Mat source = cv::imread(input_path.string(), cv::IMREAD_COLOR);
        if (source.empty()) {
            std::cerr << "Error: could not read input image: " << input_path << '\n';
            return 1;
        }

        fce::CorrectionDiagnostics diagnostics;
        const cv::Mat corrected =
            fce::correctHorizontalFlicker(source, options, &diagnostics);

        if (!cv::imwrite(output_path.string(), corrected)) {
            std::cerr << "Error: could not write output image: " << output_path << '\n';
            return 1;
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
