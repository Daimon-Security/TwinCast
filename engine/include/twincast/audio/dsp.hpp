#pragma once

#include "twincast/core/types.hpp"
#include <array>
#include <cstddef>

namespace twincast::audio {

struct MeterSnapshot {
    float peak_l_db = -96.0f;
    float peak_r_db = -96.0f;
    float rms_l_db = -96.0f;
    float rms_r_db = -96.0f;
    bool silence_detected = false;
    std::array<float, kSpectrumBands> spectrum{}; // 0.0 .. 1.0 normalized
};

class DspAnalyzer {
public:
    DspAnalyzer();
    ~DspAnalyzer();

    DspAnalyzer(const DspAnalyzer&) = delete;
    DspAnalyzer& operator=(const DspAnalyzer&) = delete;

    // Computes Peak/RMS in dBFS from interleaved stereo frames (real-time safe).
    static void measure_levels(const float* stereo_pcm, size_t frames,
                               float& peak_l_db, float& peak_r_db,
                               float& rms_l_db, float& rms_r_db) noexcept;

    // Computes 24-band real FFT spectrum via FFTW3f (call from telemetry/worker thread).
    void compute_spectrum(const float* stereo_pcm, size_t frames,
                          std::array<float, kSpectrumBands>& out_bands);

    static float linear_to_db(float linear) noexcept;
    static float db_to_linear(float db) noexcept;

private:
    static constexpr size_t kFftSize = 1024;
    float* fft_in_ = nullptr;
    void* fft_out_ = nullptr;  // fftwf_complex*
    void* fft_plan_ = nullptr; // fftwf_plan
};

} // namespace twincast::audio
