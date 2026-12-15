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

#pragma once

#include <opencv2/core.hpp>

#include <string>

namespace fce {

enum class CorrectionStatus {
    Corrected,
    NoBandingDetected,
    ImageTooSmall
};

struct CorrectionOptions {
    // 0.0 disables correction; 1.0 applies the estimated correction in full.
    double strength = 0.80;

    // Automatic correction is applied only when both confidence and profile
    // amplitude meet their configured minimums.
    double min_confidence = 0.18;
    double min_profile_rms = 0.003;

    // Maximum absolute row gain, expressed in stops. 0.35 stops is about
    // -21.5% to +27.5% linear exposure compensation.
    double max_correction_stops = 0.35;

    // Longest banding period considered by the initial detector, in pixels.
    int max_period_rows = 1024;

    // Explicitly bypass the detector confidence gate. Use only after visual
    // confirmation; this cannot reconstruct clipped or missing information.
    bool force = false;
};

struct CorrectionDiagnostics {
    CorrectionStatus status = CorrectionStatus::NoBandingDetected;
    double confidence = 0.0;
    double profile_rms = 0.0;
    double applied_gain_rms = 0.0;
    int dominant_period_rows = 0;
    std::string message;
};

// Accepts an 8-bit, three-channel BGR image (the format returned by
// cv::imread(..., cv::IMREAD_COLOR)). Returns a new image and never modifies
// the input. If no reliable periodic banding is detected, the returned pixels
// are an exact copy of the input.
//
// The first version processes decoded RGB/JPEG pixels; it is not a RAW-domain
// processor. Callers should retain the original file and compare the result.
cv::Mat correctHorizontalFlicker(
    const cv::Mat& source_bgr,
    const CorrectionOptions& options = {},
    CorrectionDiagnostics* diagnostics = nullptr
);

} // namespace fce
