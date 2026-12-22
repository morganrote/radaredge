#ifndef RADAR_DSP_H
#define RADAR_DSP_H

#include <stdint.h>
#include <arm_math.h>

#define RADAR_FFT_SIZE       128U
#define RADAR_FFT_BINS       (RADAR_FFT_SIZE / 2U)

typedef struct
{
    uint32_t peak_bin;
    float32_t peak_magnitude;
} radar_dsp_result_t;

void radar_dsp_init(void);

void radar_dsp_process(
    const uint16_t *samples,
    float32_t *magnitude,
    radar_dsp_result_t *result
);

#endif