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
    const int width = image.cols;
    const auto& decode = decodeLut();

    // Estimate a common row-wise illumination signal. For each column, remove
    // its own slowly varying vertical scene content first. A flicker band
    // affects most columns at the same row; facial features and other local
    // image details generally do not. This is more robust than taking one
    // median brightness value across an entire row.
    cv::Mat log_luminance(height, width, CV_32F);
    for (int y = 0; y < height; ++y) {
        const cv::Vec3b* input_row = image.ptr<cv::Vec3b>(y);
        float* output_row = log_luminance.ptr<float>(y);

        for (int x = 0; x < width; ++x) {
            const double blue = decode[input_row[x][0]];
            const double green = decode[input_row[x][1]];
            const double red = decode[input_row[x][2]];
            const double luminance =
                0.0722 * blue + 0.7152 * green + 0.2126 * red;
            output_row[x] = static_cast<float>(
                std::log(std::max(luminance, kLogFloor)));
        }
    }

    cv::Mat vertical_baseline;
    const double vertical_sigma =
        std::max(5.0, static_cast<double>(height) * 0.03);
    cv::GaussianBlur(
        log_luminance,
        vertical_baseline,
        cv::Size(1, 0),
        0.0,
        vertical_sigma,
        cv::BORDER_REPLICATE
    );

    result.row_residual.resize(static_cast<std::size_t>(height));
    std::vector<double> samples;
    samples.reserve(static_cast<std::size_t>(width));

    for (int y = 0; y < height; ++y) {
        const float* log_row = log_luminance.ptr<float>(y);
        const float* baseline_row = vertical_baseline.ptr<float>(y);
        samples.clear();

        for (int x = 0; x < width; ++x) {
            const double luminance = std::exp(log_row[x]);
            if (luminance > 0.003 && luminance < 0.995) {
                samples.push_back(
                    static_cast<double>(log_row[x] - baseline_row[x]));
            }
        }

        // If a row contains very little mid-tone information, use all
        // non-black pixels rather than inventing a profile value.
        if (samples.size() < static_cast<std::size_t>(std::max(8, width / 32))) {
            samples.clear();
            for (int x = 0; x < width; ++x) {
                if (std::exp(log_row[x]) > kLogFloor) {
                    samples.push_back(
                        static_cast<double>(log_row[x] - baseline_row[x]));
                }
            }
        }

        if (samples.empty()) {
            result.row_residual[static_cast<std::size_t>(y)] = 0.0;
            continue;
        }

        const auto middle = samples.begin() +
            static_cast<std::ptrdiff_t>(samples.size() / 2);
        std::nth_element(samples.begin(), middle, samples.end());
        result.row_residual[static_cast<std::size_t>(y)] = *middle;
    }

    double mean = 0.0;
    for (double value : result.row_residual) {
        mean += value;
    }
    mean /= static_cast<double>(height);

    double sum_squares = 0.0;
    for (double& value : result.row_residual) {
        value -= mean;
        sum_squares += value * value;
    }
    result.profile_rms =
        std::sqrt(sum_squares / static_cast<double>(height));

    if (result.profile_rms < 1.0e-8) {
        return result;
    }

    // Window the common-mode row signal before the DFT. Wider band spacing
    // is supported; the previous 256-row ceiling rejected broad indoor-light
    // flicker patterns in high-resolution photographs.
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

    // Keep at least three repeats in the frame to avoid interpreting a
    // single horizontal scene boundary as a flicker cycle.
    const int maximum_supported_period = std::max(2, height / 3);
    const int search_period = std::clamp(
        max_period_rows, 2, maximum_supported_period);
    const int min_bin = std::max(
        3, (height + search_period - 1) / search_period);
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

    const int spectral_period = std::max(
        2, static_cast<int>(std::lround(
            static_cast<double>(height) / strongest_bin)));

    // DFT resolution is coarse when only a few cycles fit in the frame.
    // Search near the spectral estimate for the actual repeat interval rather
    // than requiring correlation at one rounded FFT-bin period.
    const int minimum_lag = std::max(
        2, static_cast<int>(std::floor(spectral_period * 0.85)));
    const int maximum_lag = std::min(
        maximum_supported_period,
        static_cast<int>(std::ceil(spectral_period * 1.15)));

    double best_correlation = -1.0;
    int best_period = spectral_period;

    for (int lag = minimum_lag; lag <= maximum_lag; ++lag) {
        double sum_a = 0.0;
        double sum_b = 0.0;
        double sum_a2 = 0.0;
        double sum_b2 = 0.0;
        double sum_ab = 0.0;
        const int count = height - lag;

        for (int y = 0; y < count; ++y) {
            const double a = result.row_residual[static_cast<std::size_t>(y)];
            const double b =
                result.row_residual[static_cast<std::size_t>(y + lag)];
            sum_a += a;
            sum_b += b;
            sum_a2 += a * a;
            sum_b2 += b * b;
            sum_ab += a * b;
        }

        if (count < 3) {
            continue;
        }

        const double covariance =
            sum_ab - (sum_a * sum_b / count);
        const double energy_a =
            sum_a2 - (sum_a * sum_a / count);
        const double energy_b =
            sum_b2 - (sum_b * sum_b / count);
        const double denominator = std::sqrt(
            std::max(0.0, energy_a) * std::max(0.0, energy_b));
        const double correlation = denominator > 1.0e-12
            ? covariance / denominator
            : 0.0;

        if (correlation > best_correlation) {
            best_correlation = correlation;
            best_period = lag;
        }
    }

    const double repetition_score =
        std::clamp((best_correlation - 0.15) / 0.70, 0.0, 1.0);
    result.confidence = std::clamp(
        concentration * repetition_score *
            (0.85 + 0.15 * prominence_score),
        0.0, 1.0);
    result.dominant_period_rows = best_period;

    // Reconstruct only the coherent periodic component. This avoids applying
    // correction to unrelated, non-periodic row changes in the photograph.
    constexpr int kHarmonics = 4;
    cv::Mat design(height, kHarmonics * 2, CV_64F);
    cv::Mat target(height, 1, CV_64F);

    for (int y = 0; y < height; ++y) {
        target.at<double>(y, 0) =
            result.row_residual[static_cast<std::size_t>(y)];
        for (int harmonic = 1; harmonic <= kHarmonics; ++harmonic) {
            const double angle =
                2.0 * kPi * harmonic * y / best_period;
            design.at<double>(y, (harmonic - 1) * 2) = std::sin(angle);
            design.at<double>(y, (harmonic - 1) * 2 + 1) = std::cos(angle);
        }
    }

    cv::Mat coefficients;
    if (!cv::solve(design, target, coefficients, cv::DECOMP_SVD)) {
        result.confidence = 0.0;
        result.row_residual.assign(static_cast<std::size_t>(height), 0.0);
        return result;
    }

    double fitted_mean = 0.0;
    for (int y = 0; y < height; ++y) {
        double fitted = 0.0;
        for (int harmonic = 1; harmonic <= kHarmonics; ++harmonic) {
            const double angle =
                2.0 * kPi * harmonic * y / best_period;
            const double sine =
                coefficients.at<double>((harmonic - 1) * 2, 0);
            const double cosine =
                coefficients.at<double>((harmonic - 1) * 2 + 1, 0);
            fitted += sine * std::sin(angle) + cosine * std::cos(angle);
        }
        result.row_residual[static_cast<std::size_t>(y)] = fitted;
        fitted_mean += fitted;
    }

    fitted_mean /= static_cast<double>(height);
    for (double& value : result.row_residual) {
        value -= fitted_mean;
    }

    std::vector<double> smoothed_periodic;
    gaussianSmooth(result.row_residual, smoothed_periodic, 0.65);
    result.row_residual = std::move(smoothed_periodic);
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
