/*
 * FlickerCorrectionEngine - horizontal flicker banding correction.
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

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <stdexcept>
#include <vector>

namespace fce {
namespace {

constexpr double kLogFloor = 1.0e-6;
constexpr double kPi = 3.14159265358979323846;

const std::array<float, 256>& decodeLut();

struct DetectionResult {
    std::vector<double> row_residual;
    double confidence = 0.0;
    double profile_rms = 0.0;
    int dominant_period_rows = 0;
};

void gaussianSmooth(
    const std::vector<double>& input,
    std::vector<double>& output,
    double sigma
) {
    if (input.empty()) {
        output.clear();
        return;
    }

    if (sigma <= 0.05) {
        output = input;
        return;
    }

    const int radius = std::max(1, static_cast<int>(std::ceil(3.0 * sigma)));
    std::vector<double> kernel(static_cast<std::size_t>(radius * 2 + 1));
    double kernel_sum = 0.0;

    for (int offset = -radius; offset <= radius; ++offset) {
        const double normalized = static_cast<double>(offset) / sigma;
        const double weight = std::exp(-0.5 * normalized * normalized);
        kernel[static_cast<std::size_t>(offset + radius)] = weight;
        kernel_sum += weight;
    }

    for (double& weight : kernel) {
        weight /= kernel_sum;
    }

    const int count = static_cast<int>(input.size());
    output.resize(input.size());

    for (int row = 0; row < count; ++row) {
        double value = 0.0;
        for (int offset = -radius; offset <= radius; ++offset) {
            // Replicate the end rows. The broad trend estimate is used only
            // to remove slow scene changes, not to create image detail.
            const int sample_row = std::clamp(row + offset, 0, count - 1);
            value += input[static_cast<std::size_t>(sample_row)] *
                kernel[static_cast<std::size_t>(offset + radius)];
        }
        output[static_cast<std::size_t>(row)] = value;
    }
}

double srgbToLinear(double value) {
    return value <= 0.04045
        ? value / 12.92
        : std::pow((value + 0.055) / 1.055, 2.4);
}

std::vector<double> estimateRowProfile(const cv::Mat& image) {
    const int height = image.rows;
    const int width = image.cols;
    std::vector<double> profile(static_cast<std::size_t>(height), 0.0);
    std::vector<double> samples;
    samples.reserve(static_cast<std::size_t>(width));

    for (int y = 0; y < height; ++y) {
        samples.clear();
        const cv::Vec3b* row = image.ptr<cv::Vec3b>(y);

        for (int x = 0; x < width; ++x) {
            const double blue = static_cast<double>(decodeLut()[row[x][0]]);
            const double green = static_cast<double>(decodeLut()[row[x][1]]);
            const double red = static_cast<double>(decodeLut()[row[x][2]]);
            const double luminance =
                0.0722 * blue + 0.7152 * green + 0.2126 * red;

            // Exclude near-black and clipped samples where a useful exposure
            // ratio is difficult to estimate. If the row is mostly dark,
            // retry with all non-black pixels below.
            if (luminance > 0.003 && luminance < 0.995) {
                samples.push_back(std::log(std::max(luminance, kLogFloor)));
            }
        }

        if (samples.size() < static_cast<std::size_t>(std::max(8, width / 32))) {
            samples.clear();
            for (int x = 0; x < width; ++x) {
                const double blue = static_cast<double>(decodeLut()[row[x][0]]);
                const double green = static_cast<double>(decodeLut()[row[x][1]]);
                const double red = static_cast<double>(decodeLut()[row[x][2]]);
                const double luminance =
                    0.0722 * blue + 0.7152 * green + 0.2126 * red;
                if (luminance > kLogFloor) {
                    samples.push_back(std::log(luminance));
                }
            }
        }

        if (samples.empty()) {
            profile[static_cast<std::size_t>(y)] =
                y > 0 ? profile[static_cast<std::size_t>(y - 1)] : 0.0;
            continue;
        }

        const auto middle = samples.begin() +
            static_cast<std::ptrdiff_t>(samples.size() / 2);
        std::nth_element(samples.begin(), middle, samples.end());
        profile[static_cast<std::size_t>(y)] = *middle;
    }

    return profile;
}

DetectionResult detectPeriodicRows(const cv::Mat& image, int max_period_rows) {
    DetectionResult result;
    const int height = image.rows;

    const std::vector<double> row_profile = estimateRowProfile(image);
    std::vector<double> broad_trend;
    const double trend_sigma = std::max(3.0, static_cast<double>(height) * 0.015);
    gaussianSmooth(row_profile, broad_trend, trend_sigma);

    result.row_residual.resize(static_cast<std::size_t>(height));
    double sum_squares = 0.0;
    double mean = 0.0;

    for (int y = 0; y < height; ++y) {
        const double residual =
            row_profile[static_cast<std::size_t>(y)] -
            broad_trend[static_cast<std::size_t>(y)];
        result.row_residual[static_cast<std::size_t>(y)] = residual;
        mean += residual;
    }
    mean /= static_cast<double>(height);

    for (double& residual : result.row_residual) {
        residual -= mean;
        sum_squares += residual * residual;
    }
    result.profile_rms = std::sqrt(sum_squares / static_cast<double>(height));

    if (result.profile_rms < 1.0e-8) {
        return result;
    }

    // A Hann window limits spectral leakage from the finite image boundary.
    cv::Mat spectrum_input(height, 1, CV_32F);
    for (int y = 0; y < height; ++y) {
        const double hann = height > 1
            ? 0.5 * (1.0 - std::cos(
                2.0 * kPi * static_cast<double>(y) /
                static_cast<double>(height - 1)))
            : 1.0;
        spectrum_input.at<float>(y, 0) = static_cast<float>(
            result.row_residual[static_cast<std::size_t>(y)] * hann);
    }

    cv::Mat spectrum;
    cv::dft(spectrum_input, spectrum, cv::DFT_COMPLEX_OUTPUT);

    const int min_period = std::clamp(max_period_rows, 2, std::max(2, height / 2));
    // Require at least three repeats in the frame. A single horizontal
    // scene edge can have a strong low-frequency spectrum but is not flicker.
    const int min_bin = std::max(3, height / min_period);
    const int max_bin = height / 2;
    if (min_bin > max_bin) {
        return result;
    }

    std::vector<double> power(static_cast<std::size_t>(max_bin + 1), 0.0);
    std::vector<double> selected_power;
    selected_power.reserve(static_cast<std::size_t>(max_bin - min_bin + 1));

    int strongest_bin = -1;
    double strongest_power = 0.0;
    double total_power = 0.0;

    for (int bin = min_bin; bin <= max_bin; ++bin) {
        const cv::Vec2f value = spectrum.at<cv::Vec2f>(bin, 0);
        const double energy =
            static_cast<double>(value[0]) * value[0] +
            static_cast<double>(value[1]) * value[1];
        power[static_cast<std::size_t>(bin)] = energy;
        selected_power.push_back(energy);
        total_power += energy;

        if (energy > strongest_power) {
            strongest_power = energy;
            strongest_bin = bin;
        }
    }

    if (strongest_bin < 0 || total_power <= 1.0e-12) {
        return result;
    }

    // Count the peak and its immediate neighbours to accommodate Hann-window
    // leakage. A coherent periodic signal concentrates energy in this band.
    double peak_band_power = 0.0;
    for (int bin = std::max(min_bin, strongest_bin - 1);
         bin <= std::min(max_bin, strongest_bin + 1);
         ++bin) {
        peak_band_power += power[static_cast<std::size_t>(bin)];
    }
    const double concentration = peak_band_power / total_power;

    auto median_position = selected_power.begin() +
        static_cast<std::ptrdiff_t>(selected_power.size() / 2);
    std::nth_element(
        selected_power.begin(), median_position, selected_power.end());
    const double median_power = std::max(*median_position, 1.0e-12);
    const double prominence = strongest_power / median_power;
    const double prominence_score =
        std::clamp((prominence - 1.5) / 18.0, 0.0, 1.0);

    const int estimated_period = std::max(
        2, static_cast<int>(std::lround(
            static_cast<double>(height) / strongest_bin)));

    // A genuine repeating illumination pattern should correlate with itself
    // after one period. Localised scene edges do not repeat across the frame.
    double correlation_sum = 0.0;
    double first_energy = 0.0;
    double second_energy = 0.0;
    for (int y = 0; y + estimated_period < height; ++y) {
        const double first = result.row_residual[static_cast<std::size_t>(y)];
        const double second =
            result.row_residual[static_cast<std::size_t>(y + estimated_period)];
        correlation_sum += first * second;
        first_energy += first * first;
        second_energy += second * second;
    }
    const double denominator = std::sqrt(first_energy * second_energy);
    const double periodic_correlation = denominator > 1.0e-12
        ? correlation_sum / denominator
        : 0.0;
    const double repetition_score =
        std::clamp((periodic_correlation - 0.15) / 0.70, 0.0, 1.0);

    result.confidence = std::clamp(
        concentration * repetition_score *
            (0.85 + 0.15 * prominence_score),
        0.0, 1.0);
    result.dominant_period_rows = estimated_period;

    // Suppress single-row profile noise before applying the measured gain.
    std::vector<double> smoothed_residual;
    gaussianSmooth(result.row_residual, smoothed_residual, 0.65);
    result.row_residual = std::move(smoothed_residual);
    return result;
}

const std::array<float, 256>& decodeLut() {
    static const std::array<float, 256> table = [] {
        std::array<float, 256> values{};
        for (std::size_t i = 0; i < values.size(); ++i) {
            values[i] = static_cast<float>(
                srgbToLinear(static_cast<double>(i) / 255.0));
        }
        return values;
    }();
    return table;
}

const std::array<unsigned char, 65536>& encodeLut() {
    static const std::array<unsigned char, 65536> table = [] {
        std::array<unsigned char, 65536> values{};
        for (std::size_t i = 0; i < values.size(); ++i) {
            const double linear = static_cast<double>(i) / 65535.0;
            const double encoded = linear <= 0.0031308
                ? 12.92 * linear
                : 1.055 * std::pow(linear, 1.0 / 2.4) - 0.055;
            values[i] = static_cast<unsigned char>(
                std::clamp(std::lround(encoded * 255.0), 0L, 255L));
        }
        return values;
    }();
    return table;
}

} // namespace

cv::Mat correctHorizontalFlicker(
    const cv::Mat& source_bgr,
    const CorrectionOptions& options,
    CorrectionDiagnostics* diagnostics
) {
    if (source_bgr.empty()) {
        throw std::invalid_argument("Input image is empty.");
    }
    if (source_bgr.type() != CV_8UC3) {
        throw std::invalid_argument(
            "Expected an 8-bit, three-channel BGR image.");
    }

    CorrectionDiagnostics local_diagnostics;
    CorrectionDiagnostics& report =
        diagnostics != nullptr ? *diagnostics : local_diagnostics;
    report = CorrectionDiagnostics{};

    if (source_bgr.rows < 32 || source_bgr.cols < 16) {
        report.status = CorrectionStatus::ImageTooSmall;
        report.message = "Image is too small for reliable row-profile analysis.";
        return source_bgr.clone();
    }

    const double strength = std::clamp(options.strength, 0.0, 1.0);
    if (strength <= 0.0) {
        report.status = CorrectionStatus::NoBandingDetected;
        report.message = "Correction strength is zero; image left unchanged.";
        return source_bgr.clone();
    }

    const DetectionResult detection =
        detectPeriodicRows(source_bgr, options.max_period_rows);
    report.confidence = detection.confidence;
    report.profile_rms = detection.profile_rms;
    report.dominant_period_rows = detection.dominant_period_rows;

    const bool passes_gate =
        detection.confidence >= std::clamp(options.min_confidence, 0.0, 1.0) &&
        detection.profile_rms >= std::max(0.0, options.min_profile_rms);

    if (!options.force && !passes_gate) {
        report.status = CorrectionStatus::NoBandingDetected;
        report.message =
            "No sufficiently strong periodic horizontal banding signature detected.";
        return source_bgr.clone();
    }

    const double max_stops =
        std::clamp(options.max_correction_stops, 0.01, 2.0);
    const double max_log_gain = max_stops * std::log(2.0);
    const auto& decode = decodeLut();
    const auto& encode = encodeLut();

    cv::Mat corrected(source_bgr.size(), source_bgr.type());
    double gain_square_sum = 0.0;

    for (int y = 0; y < source_bgr.rows; ++y) {
        const double requested_log_gain =
            -strength * detection.row_residual[static_cast<std::size_t>(y)];
        const double applied_log_gain =
            std::clamp(requested_log_gain, -max_log_gain, max_log_gain);
        const double gain = std::exp(applied_log_gain);
        gain_square_sum += applied_log_gain * applied_log_gain;

        const cv::Vec3b* input_row = source_bgr.ptr<cv::Vec3b>(y);
        cv::Vec3b* output_row = corrected.ptr<cv::Vec3b>(y);

        for (int x = 0; x < source_bgr.cols; ++x) {
            for (int channel = 0; channel < 3; ++channel) {
                const double linear =
                    static_cast<double>(decode[input_row[x][channel]]) * gain;
                const auto lut_index = static_cast<std::size_t>(
                    std::clamp(std::lround(
                        std::clamp(linear, 0.0, 1.0) * 65535.0),
                        0L, 65535L));
                output_row[x][channel] = encode[lut_index];
            }
        }
    }

    report.status = CorrectionStatus::Corrected;
    report.applied_gain_rms = std::sqrt(
        gain_square_sum / static_cast<double>(source_bgr.rows));
    report.message = "Periodic row variation corrected with bounded linear-light gains.";
    return corrected;
}

} // namespace fce
