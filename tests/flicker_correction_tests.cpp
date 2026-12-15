/*
 * FlickerCorrectionEngine tests.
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

#include <opencv2/core.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string>

namespace {

void require(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

double rowMean(const cv::Mat& image, int y) {
    const cv::Vec3b* row = image.ptr<cv::Vec3b>(y);
    double sum = 0.0;
    for (int x = 0; x < image.cols; ++x) {
        sum += (static_cast<double>(row[x][0]) +
                static_cast<double>(row[x][1]) +
                static_cast<double>(row[x][2])) / 3.0;
    }
    return sum / static_cast<double>(image.cols);
}

double rowVariationRms(const cv::Mat& image) {
    double mean = 0.0;
    for (int y = 0; y < image.rows; ++y) {
        mean += rowMean(image, y);
    }
    mean /= static_cast<double>(image.rows);

    double sum_squares = 0.0;
    for (int y = 0; y < image.rows; ++y) {
        const double difference = rowMean(image, y) - mean;
        sum_squares += difference * difference;
    }
    return std::sqrt(sum_squares / static_cast<double>(image.rows));
}

void testPeriodicBandingIsReduced() {
    constexpr int height = 512;
    constexpr int width = 192;
    constexpr int period = 16;
    constexpr double amplitude = 0.12;

    cv::Mat banded(height, width, CV_8UC3);
    for (int y = 0; y < height; ++y) {
        const double exposure = std::exp(
            amplitude * std::sin(2.0 * 3.14159265358979323846 *
                static_cast<double>(y) / period));
        const unsigned char value = static_cast<unsigned char>(
            std::clamp(std::lround(128.0 * exposure), 0L, 255L));
        banded.row(y).setTo(cv::Scalar(value, value, value));
    }

    fce::CorrectionOptions options;
    options.strength = 1.0;
    fce::CorrectionDiagnostics diagnostics;
    const cv::Mat corrected =
        fce::correctHorizontalFlicker(banded, options, &diagnostics);

    require(diagnostics.status == fce::CorrectionStatus::Corrected,
            "periodic synthetic flicker should pass the detector");
    require(diagnostics.dominant_period_rows > 0,
            "dominant period should be reported");
    require(rowVariationRms(corrected) < rowVariationRms(banded) * 0.35,
            "periodic row exposure variation should be substantially reduced");
    require(cv::countNonZero(banded.reshape(1) != corrected.reshape(1)) > 0,
            "corrected image should differ from the banded source");
}

void testFlatImageIsLeftUnchanged() {
    cv::Mat flat(256, 192, CV_8UC3, cv::Scalar(100, 100, 100));
    fce::CorrectionDiagnostics diagnostics;
    const cv::Mat corrected =
        fce::correctHorizontalFlicker(flat, {}, &diagnostics);

    require(diagnostics.status == fce::CorrectionStatus::NoBandingDetected,
            "flat image should not be classified as flicker");
    require(cv::countNonZero(flat.reshape(1) != corrected.reshape(1)) == 0,
            "image without detected flicker must be unchanged");
}


void testLongPeriodFlickerIsDetectedInStructuredImage() {
    constexpr int height = 1365;
    constexpr int width = 192;
    constexpr double period = 300.0;
    constexpr double amplitude = 0.075;

    cv::Mat image(height, width, CV_8UC3);
    for (int y = 0; y < height; ++y) {
        const double vertical_scene =
            0.24 + 0.035 * std::sin(2.0 * 3.14159265358979323846 * y / 900.0);
        const double flicker = std::exp(
            amplitude * std::sin(
                2.0 * 3.14159265358979323846 * y / period));

        for (int x = 0; x < width; ++x) {
            const double horizontal_scene = 0.82 + 0.32 *
                static_cast<double>(x) / static_cast<double>(width);
            const double linear = std::clamp(
                vertical_scene * horizontal_scene * flicker, 0.005, 0.90);
            const double encoded = linear <= 0.0031308
                ? 12.92 * linear
                : 1.055 * std::pow(linear, 1.0 / 2.4) - 0.055;
            const auto value = static_cast<unsigned char>(
                std::clamp(std::lround(encoded * 255.0), 0L, 255L));
            image.at<cv::Vec3b>(y, x) = cv::Vec3b(value, value, value);
        }
    }

    fce::CorrectionDiagnostics diagnostics;
    const cv::Mat corrected =
        fce::correctHorizontalFlicker(image, {}, &diagnostics);

    require(diagnostics.status == fce::CorrectionStatus::Corrected,
            "broad, repeated flicker should be detected in a structured image");
    require(diagnostics.confidence >= 0.18,
            "long-period flicker confidence should pass the default gate");
    require(diagnostics.dominant_period_rows >= 250 &&
            diagnostics.dominant_period_rows <= 350,
            "long-period flicker spacing should be estimated near 300 rows");
    require(cv::countNonZero(image.reshape(1) != corrected.reshape(1)) > 0,
            "long-period flicker correction should modify the image");
}

void testHorizontalSceneEdgeIsNotCorrectedAutomatically() {
    cv::Mat scene(256, 192, CV_8UC3);
    scene.rowRange(0, 128).setTo(cv::Scalar(55, 55, 55));
    scene.rowRange(128, 256).setTo(cv::Scalar(180, 180, 180));

    fce::CorrectionDiagnostics diagnostics;
    const cv::Mat corrected =
        fce::correctHorizontalFlicker(scene, {}, &diagnostics);

    require(diagnostics.status == fce::CorrectionStatus::NoBandingDetected,
            "a single broad horizontal scene edge should not pass the periodicity gate");
    require(cv::countNonZero(scene.reshape(1) != corrected.reshape(1)) == 0,
            "scene edge must remain unchanged when flicker is not detected");
}

} // namespace

int main() {
    testPeriodicBandingIsReduced();
    testFlatImageIsLeftUnchanged();
    testLongPeriodFlickerIsDetectedInStructuredImage();
    testHorizontalSceneEdgeIsNotCorrectedAutomatically();
    std::cout << "All FlickerCorrectionEngine tests passed.\n";
    return EXIT_SUCCESS;
}
