#include "twincast/audio/dsp.hpp"

#include <algorithm>
#include <cmath>
#include <fftw3.h>

namespace twincast::audio {

DspAnalyzer::DspAnalyzer() {
    fft_in_ = fftwf_alloc_real(kFftSize);
    fft_out_ = fftwf_alloc_complex(kFftSize / 2 + 1);
    fft_plan_ = fftwf_plan_dft_r2c_1d(static_cast<int>(kFftSize),
                                      fft_in_,
                                      static_cast<fftwf_complex*>(fft_out_),
                                      FFTW_ESTIMATE);
}

DspAnalyzer::~DspAnalyzer() {
    if (fft_plan_) fftwf_destroy_plan(static_cast<fftwf_plan>(fft_plan_));
    if (fft_in_) fftwf_free(fft_in_);
    if (fft_out_) fftwf_free(fft_out_);
}

float DspAnalyzer::linear_to_db(float linear) noexcept {
    if (linear <= 1e-6f) return -96.0f;
    return std::max(-96.0f, 20.0f * std::log10(linear));
}

float DspAnalyzer::db_to_linear(float db) noexcept {
    if (db <= -96.0f) return 0.0f;
    return std::pow(10.0f, db / 20.0f);
}

void DspAnalyzer::measure_levels(const float* stereo_pcm, size_t frames,
                                 float& peak_l_db, float& peak_r_db,
                                 float& rms_l_db, float& rms_r_db) noexcept {
    if (!stereo_pcm || frames == 0) {
        peak_l_db = peak_r_db = rms_l_db = rms_r_db = -96.0f;
        return;
    }

    float max_l = 0.0f;
    float max_r = 0.0f;
    double sum_sq_l = 0.0;
    double sum_sq_r = 0.0;

    for (size_t i = 0; i < frames; ++i) {
        const float l = stereo_pcm[i * 2];
        const float r = stereo_pcm[i * 2 + 1];
        const float al = std::fabs(l);
        const float ar = std::fabs(r);
        if (al > max_l) max_l = al;
        if (ar > max_r) max_r = ar;
        sum_sq_l += static_cast<double>(l) * l;
        sum_sq_r += static_cast<double>(r) * r;
    }

    const float rms_l = static_cast<float>(std::sqrt(sum_sq_l / static_cast<double>(frames)));
    const float rms_r = static_cast<float>(std::sqrt(sum_sq_r / static_cast<double>(frames)));

    peak_l_db = linear_to_db(max_l);
    peak_r_db = linear_to_db(max_r);
    rms_l_db = linear_to_db(rms_l);
    rms_r_db = linear_to_db(rms_r);
}

void DspAnalyzer::compute_spectrum(const float* stereo_pcm, size_t frames,
                                   std::array<float, kSpectrumBands>& out_bands) {
    out_bands.fill(0.0f);
    if (!stereo_pcm || frames == 0 || !fft_plan_) return;

    const size_t n = std::min(frames, kFftSize);
    constexpr float two_pi = 6.28318530717958647692f;
    for (size_t i = 0; i < kFftSize; ++i) {
        if (i < n) {
            const float mono = 0.5f * (stereo_pcm[i * 2] + stereo_pcm[i * 2 + 1]);
            const float hann = 0.5f * (1.0f - std::cos(two_pi * static_cast<float>(i) / static_cast<float>(kFftSize - 1)));
            fft_in_[i] = mono * hann;
        } else {
            fft_in_[i] = 0.0f;
        }
    }

    fftwf_execute(static_cast<fftwf_plan>(fft_plan_));
    auto* out = static_cast<fftwf_complex*>(fft_out_);
    const size_t num_bins = kFftSize / 2;

    // Logarithmic band mapping from ~40Hz to ~18kHz
    for (size_t b = 0; b < kSpectrumBands; ++b) {
        const double frac0 = static_cast<double>(b) / static_cast<double>(kSpectrumBands);
        const double frac1 = static_cast<double>(b + 1) / static_cast<double>(kSpectrumBands);
        size_t bin0 = static_cast<size_t>(std::pow(static_cast<double>(num_bins), frac0));
        size_t bin1 = static_cast<size_t>(std::pow(static_cast<double>(num_bins), frac1));
        bin0 = std::clamp<size_t>(bin0, 1, num_bins - 1);
        bin1 = std::clamp<size_t>(std::max(bin0 + 1, bin1), 2, num_bins);

        float mag_sum = 0.0f;
        for (size_t k = bin0; k < bin1; ++k) {
            const float re = out[k][0];
            const float im = out[k][1];
            mag_sum += std::sqrt(re * re + im * im);
        }
        const float avg_mag = mag_sum / static_cast<float>(bin1 - bin0);
        const float db = linear_to_db(avg_mag / (static_cast<float>(kFftSize) * 0.25f));
        // Map [-72 dB .. 0 dB] -> [0.0 .. 1.0]
        out_bands[b] = std::clamp((db + 72.0f) / 72.0f, 0.0f, 1.0f);
    }
}

} // namespace twincast::audio
