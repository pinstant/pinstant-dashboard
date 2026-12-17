/* Screen saver motion when the input texture would be flat. No audio output. */
#ifndef SE_IDLE_MOTION_H
#define SE_IDLE_MOTION_H
#include <stdint.h>
#include <math.h>

static inline void se_idle_motion(uint8_t fft[512], uint8_t wave[512], uint64_t now_us)
{
    // Overlapping slow envelopes, with more energy in the lower bands.
    // Interpolate at 16-bin intervals to keep this cheap at 60 Hz.
    double t = (double)now_us * 1e-6;
    float previous = 0;
    for (int k = 0; k <= 32; ++k) {
        float a = (float)sin(1.6 * t - 0.54 * k);
        float b = (float)sin(2.3 * t + 1.78 * k);
        float level = (119 + 58 * a + 42 * b) / (1 + 0.05f * k);
        if (k) for (int j = 0; j < 16; ++j)
            fft[(k - 1) * 16 + j] = (uint8_t)(previous + (level - previous) * (j / 16.0f));
        previous = level;
    }
    // A rotating phasor plus a second harmonic for waveform shaders.
    float x = (float)cos(t * 2.1), y = (float)sin(t * 2.1);
    float angle = (float)(0.034 + 0.013 * sin(t * 0.6));
    float c = cosf(angle), s = sinf(angle);
    for (int j = 0; j < 512; ++j) {
        wave[j] = (uint8_t)(128 + 68 * y + 54 * x * y);
        float next = x * c - y * s;
        y = x * s + y * c;
        x = next;
    }
}
#endif
