/******************************************************************************
* File Name:   main.c
*
* Description: This is the source code for the OV7675 camera and radar streaming
*              over USB application for ModusToolbox.
*
* Related Document: See README.md
*
*
*  Created on: 2025-12-08
*  Company: Rutronik Elektronische Bauelemente GmbH
*  Address: Industriestraße 2, 75228 Ispringen, Germany
*  Author: RJ030
*
*******************************************************************************
* Copyright 2023-2025, Cypress Semiconductor Corporation (an Infineon company) or
* an affiliate of Cypress Semiconductor Corporation.  All rights reserved.
*
* This software, including source code, documentation and related
* materials ("Software") is owned by Cypress Semiconductor Corporation
* or one of its affiliates ("Cypress") and is protected by and subject to
* worldwide patent protection (United States and foreign),
* United States copyright laws and international treaty provisions.
* Therefore, you may use this Software only as provided in the license
* agreement accompanying the software package from which you
* obtained this Software ("EULA").
* If no EULA applies, Cypress hereby grants you a personal, non-exclusive,
* non-transferable license to copy, modify, and compile the Software
* source code solely for use in connection with Cypress's
* integrated circuit products.  Any reproduction, modification, translation,
* compilation, or representation of this Software except as specified
* above is prohibited without the express written permission of Cypress.
*
* Disclaimer: THIS SOFTWARE IS PROVIDED AS-IS, WITH NO WARRANTY OF ANY KIND,
* EXPRESS OR IMPLIED, INCLUDING, BUT NOT LIMITED TO, NONINFRINGEMENT, IMPLIED
* WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE. Cypress
* reserves the right to make changes to the Software without notice. Cypress
* does not assume any liability arising out of the application or use of the
* Software or any product or circuit described in the Software. Cypress does
* not authorize its products for use in any products where a malfunction or
* failure of the Cypress product may reasonably be expected to result in
* significant property damage, injury or death ("High Risk Product"). By
* including Cypress's product in a High Risk Product, the manufacturer
* of such system or application assumes all risk of such use and in doing
* so agrees to indemnify Cypress against all liability.
*
* Rutronik Elektronische Bauelemente GmbH Disclaimer: The evaluation board
* including the software is for testing purposes only and,
* because it has limited functions and limited resilience, is not suitable
* for permanent use under real conditions. If the evaluation board is
* nevertheless used under real conditions, this is done at one’s responsibility;
* any liability of Rutronik is insofar excluded
*******************************************************************************/

#include "cybsp.h"
#include "cy_pdl.h"
//#include "cyhal.h"
#include <stdlib.h>
#include <string.h>
#include "arm_math.h"
#include <math.h>
#include <stdio.h>
// Access to retarget-io initialization
// used to have printf over KitProg3
#include "driver/retarget_io/retarget_io_init.h"

// Driver of the OV7675 camera (over DVP for stream and I2C for configuration)
#include "driver/ov7675/mtb_dvp_camera_ov7675.h"

// Driver for USBD support (using emUSB from Seeger)
#include "driver/usbd/usbd.h"

// Driver for radar (BGT60TR13C)
#include "driver/radar/radar.h"

#include "crc.h"

/**
 * @def COM_OVERHEAD
 * Size of the header packet (USB communication)
 * Used for synchronization and validation
 */
#define COM_OVERHEAD	8

/**
 * @def COM_CMD_SIZE
 * Size of a command from computer to PSoC Edge
 */
#define COM_CMD_SIZE	1

/**
 * @def COM_CMD_START_STREAM
 * Command enabling to start the streaming of data
 */
#define COM_CMD_START_STREAM	49

#define FFT_SIZE       128
#define TEST_FREQUENCY 8
#define TEST_AMPLITUDE 1000.0f
#define RANGE_FFT_SIZE       128
#define RADAR_SAMPLE_RATE    2352941.0f
#define RADAR_START_FREQ     61020000000.0f
#define RADAR_END_FREQ       61480000000.0f

/* TODO: Ganti dengan durasi ramp aktual dari konfigurasi sensor. */
#define RADAR_RTU_VALUE  594.0f
#define RADAR_SYSCLK     80000000.0f

#define RADAR_RAMP_TIME \
    (RADAR_RTU_VALUE * 8.0f / RADAR_SYSCLK)
static arm_rfft_fast_instance_f32 fft_instance;

static float32_t fft_input[FFT_SIZE];
static float32_t fft_output[FFT_SIZE];
static arm_rfft_fast_instance_f32 range_fft;
static float32_t range_input[RANGE_FFT_SIZE];
static float32_t range_output[RANGE_FFT_SIZE];
static uint32_t range_frame_counter = 0;
//static uint32_t last_range_print_ms = 0;

static void radar_range_process(const uint16_t *data)
{
    float32_t mean = 0.0f;

    for (uint32_t i = 0; i < RANGE_FFT_SIZE; i++)
        mean += (float32_t)data[i];

    mean /= RANGE_FFT_SIZE;

    /* DC removal + Hann window */
    for (uint32_t i = 0; i < RANGE_FFT_SIZE; i++)
    {
       float32_t angle =
    (2.0f * PI * (float32_t)i) /
    (float32_t)(RANGE_FFT_SIZE - 1U);

float32_t window =
    0.5f * (1.0f - cosf(angle));

        range_input[i] = ((float32_t)data[i] - mean) * window;
    }

    arm_rfft_fast_f32(&range_fft,
                      range_input,
                      range_output,
                      0);

    float32_t max_magnitude = 0.0f;
    uint32_t peak_bin = 0;

    for (uint32_t i = 1; i < RANGE_FFT_SIZE / 2; i++)
    {
        float32_t real = range_output[2 * i];
        float32_t imag = range_output[2 * i + 1];

        float32_t magnitude = real * real + imag * imag;

        if (magnitude > max_magnitude)
        {
            max_magnitude = magnitude;
            peak_bin = i;
        }
    }

    float32_t beat_frequency =
        (float32_t)peak_bin * RADAR_SAMPLE_RATE / RANGE_FFT_SIZE;

    float32_t slope =
        (RADAR_END_FREQ - RADAR_START_FREQ) / RADAR_RAMP_TIME;

    float32_t range_m =
        299792458.0f * beat_frequency / (2.0f * slope);

    printf("Radar Range | Peak Bin: %lu | "
       "Beat Frequency: %.1f Hz | "
       "Estimated Range: %.3f m\r\n",
       (unsigned long)peak_bin,
       beat_frequency,
       range_m);
}

static void cmsis_fft_test(void)
{
    arm_status status;

    status = arm_rfft_fast_init_128_f32(&fft_instance);

    if (status != ARM_MATH_SUCCESS)
    {
        printf("CMSIS FFT initialization FAILED: %d\r\n", status);
        return;
    }

    /* Generate a sine wave with frequency bin 8 */
    for (uint32_t i = 0; i < FFT_SIZE; i++)
    {
        fft_input[i] = TEST_AMPLITUDE *
                       arm_sin_f32(2.0f * PI * TEST_FREQUENCY *
                                   (float32_t)i / FFT_SIZE);
    }

    /* Execute 128-point real FFT */
    arm_rfft_fast_f32(&fft_instance,
                      fft_input,
                      fft_output,
                      0);

    /* Find peak frequency bin, excluding DC */
    float32_t max_value = 0.0f;
    uint32_t peak_bin = 0;

    for (uint32_t i = 1; i < FFT_SIZE / 2; i++)
    {
        float32_t real = fft_output[2 * i];
        float32_t imag = fft_output[2 * i + 1];

        float32_t magnitude = sqrtf(real * real + imag * imag);

        if (magnitude > max_value)
        {
            max_value = magnitude;
            peak_bin = i;
        }
    }

    printf("\r\n===== CMSIS-DSP FFT TEST =====\r\n");
    printf("FFT size      : %d\r\n", FFT_SIZE);
    printf("Input bin     : %d\r\n", TEST_FREQUENCY);
    printf("Detected bin  : %lu\r\n", (unsigned long)peak_bin);
    printf("Peak magnitude: %.2f\r\n", max_value);
    printf("FFT result    : %s\r\n",
           (peak_bin == TEST_FREQUENCY) ? "PASS" : "FAIL");
}


int main(void)
{
    uint8_t *comm_buffer = NULL;
    uint16_t *radar_data = NULL;

    uint16_t radar_num_samples = 0;
    size_t radar_data_size = 0;

    usbd_t *usb_handle;

    int send_data = 0;
    uint8_t counterint = 0;

    cy_rslt_t result;

    // Initialize device and board peripherals
    result = cybsp_init();
    if (CY_RSLT_SUCCESS != result)
    {
        CY_ASSERT(0);
    }

    // Initialize retarget IO
    init_retarget_io();

    // Enable global interrupts
    __enable_irq();

    printf("PSOC EDGE BGT60TR13C Radar Streaming over USB\r\n");

    // Get radar frame size
    radar_num_samples = (uint16_t)radar_get_num_samples_per_frame();

    if (radar_num_samples == 0)
    {
        printf("Invalid radar sample count\r\n");
        return 0;
    }

    radar_data_size = (size_t)radar_num_samples * sizeof(uint16_t);

    printf("Radar samples per frame: %u\r\n", radar_num_samples);
    printf("Radar frame size: %lu bytes\r\n",
           (unsigned long)radar_data_size);

    // Allocate radar data buffer
    radar_data = malloc(radar_data_size);
    if (radar_data == NULL)
    {
        printf("Cannot allocate radar_data\r\n");
        return 0;
    }

    // Allocate USB communication buffer
    comm_buffer = malloc(radar_data_size + COM_OVERHEAD);
    if (comm_buffer == NULL)
    {
        printf("Cannot allocate comm_buffer\r\n");
        free(radar_data);
        return 0;
    }

    // Initialize USB CDC
    // This call blocks until USB cable is connected
    usb_handle = usbd_create();

    // Initialize BGT60TR13C radar
    if (radar_init() != 0)
    {
        printf("Cannot initialize radar sensor\r\n");
        free(comm_buffer);
        free(radar_data);
        return 0;
    }

	if (arm_rfft_fast_init_f32(&range_fft, RANGE_FFT_SIZE)
        != ARM_MATH_SUCCESS)
{
    printf("Range FFT initialization FAILED\r\n");
    return 0;
}
    printf("Radar initialized - Start streaming\r\n");
	cmsis_fft_test();
    for (;;)
    {
        uint8_t cmd = 0;

        // Check for USB command
        if (usbd_read(usb_handle, &cmd, COM_CMD_SIZE) == COM_CMD_SIZE)
        {
            printf("Received command: %d\r\n", cmd);

            if (cmd == COM_CMD_START_STREAM)
            {
				Cy_GPIO_Inv(CYBSP_USER_LED1_PORT, CYBSP_USER_LED1_PIN);
                send_data = 1;
                counterint = 0;
            }
            else
            {
                send_data = 0;
            }
        }

        // Check radar data availability
        if (radar_is_data_available())
        {
            if (radar_read_data(radar_data, radar_num_samples) != 0)
            {
                printf("Error reading radar data\r\n");
            }
            else
            {

				range_frame_counter++;

if (range_frame_counter >= 10U)
{
    range_frame_counter = 0;
    radar_range_process(radar_data);
}
				//printf("Available to read data radar\r\n");
                // Toggle radar alive LED
                Cy_GPIO_Inv(CYBSP_USER_LED1_PORT,
                            CYBSP_USER_LED1_PIN);

                // Copy radar samples into communication buffer
                memcpy(&comm_buffer[COM_OVERHEAD],
                       (uint8_t *)radar_data,
                       radar_data_size);

                // Construct packet header
                comm_buffer[0] = 0x55;
                comm_buffer[1] = 0x55;
                comm_buffer[2] = counterint++;

                *((uint32_t *)&comm_buffer[3]) =
                    (uint32_t)radar_data_size;

                // Calculate payload CRC
                comm_buffer[7] =
                    crc_compute(&comm_buffer[COM_OVERHEAD],
                                radar_data_size);

                // Send radar packet over USB
                if (send_data == 1)
                {
                    Cy_GPIO_Write(CYBSP_USER_LED2_PORT,
                                  CYBSP_USER_LED2_PIN,
                                  1);

                    if (usbd_write(usb_handle,
                                   comm_buffer,
                                   radar_data_size + COM_OVERHEAD) != 0)
                    {
                        printf("Failed to write radar data over USB\r\n");
                        send_data = 0;
                    }

                    Cy_GPIO_Write(CYBSP_USER_LED2_PORT,
                                  CYBSP_USER_LED2_PIN,
                                  0);
                }
            }
        }
    }
}
