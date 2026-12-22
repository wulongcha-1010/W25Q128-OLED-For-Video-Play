#ifndef __VIDEO_STORAGE_H
#define __VIDEO_STORAGE_H

#include "stm32f10x.h"

/*
 * Call after OLED_Init(). The board listens on USART1 for a few seconds so
 * Tools/upload_video.py can store a video without putting it in internal Flash.
 * PA9 is USART1_TX and PA10 is USART1_RX.
 *
 * Returns 1 when a 128 Mbit W25Q128 is detected, otherwise 0.
 */
uint8_t VideoStorage_BootUpload(uint32_t WaitMilliseconds);

/*
 * Repeats the selected video forever. Returns 0 if the video does not exist
 * or Flash cannot be read.
 */
uint8_t VideoStorage_Play(uint16_t VideoId);

#endif
