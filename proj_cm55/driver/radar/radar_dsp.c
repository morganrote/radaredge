#include "radar_dsp.h"
#include <math.h>

static arm_cfft_instance_f32 fft_instance;

static float32_t fft_input[RADAR_FFT_SIZE * 2U];
static float32_t hann_window[RADAR_FFT_SIZE];

static uint8_t initialized = 0;

void radar_dsp_init(void)
{
    arm_cfft_init_f32(&fft_instance, RADAR_FFT_SIZE);

    /* Generate Hann window */
    for (uint32_t i = 0; i < RADAR_FFT_SIZE; i++)
    {
        hann_window[i] =
            0.5f * (1.0f - cosf(
                (2.0f * PI * i) / (RADAR_FFT_SIZE - 1U)
            ));
    }

    initialized = 1;
}

void radar_dsp_process(
    const uint16_t *samples,
    float32_t *magnitude,
    radar_dsp_result_t *result
)
{
    if (!initialized || samples == NULL ||
        magnitude == NULL || result == NULL)
    {
        return;
    }

    float32_t mean = 0.0f;

    /* Calculate DC offset */
    for (uint32_t i = 0; i < RADAR_FFT_SIZE; i++)
    {
        mean += (float32_t)samples[i];
    }

    mean /= (float32_t)RADAR_FFT_SIZE;

    /* DC removal + Hann window */
    for (uint32_t i = 0; i < RADAR_FFT_SIZE; i++)
    {
        float32_t value = (float32_t)samples[i] - mean;

        fft_input[2U * i] = value * hann_window[i];
        fft_input[2U * i + 1U] = 0.0f;
    }

    /* 128-point forward complex FFT */
    arm_cfft_f32(&fft_instance, fft_input, 0, 1);

    /* Magnitude spectrum: positive frequency bins */
    result->peak_bin = 0;
    result->peak_magnitude = 0.0f;

    for (uint32_t i = 0; i < RADAR_FFT_BINS; i++)
    {
        float32_t real = fft_input[2U * i];
        float32_t imag = fft_input[2U * i + 1U];

        magnitude[i] = sqrtf(real * real + imag * imag);

        /* Ignore DC bin */
        if (i > 0U && magnitude[i] > result->peak_magnitude)
        {
            result->peak_magnitude = magnitude[i];
            result->peak_bin = i;
        }
    }
}