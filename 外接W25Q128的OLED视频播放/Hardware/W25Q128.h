#ifndef __W25Q128_H
#define __W25Q128_H

#include "stm32f10x.h"

/*
 * Software SPI wiring used by this project:
 *   PA4 -> /CS, PA5 -> CLK, PA6 <- DO (MISO), PA7 -> DI (MOSI)
 */
uint8_t W25Q128_Init(void);
uint32_t W25Q128_ReadID(void);
uint8_t W25Q128_Read(uint32_t Address, uint8_t *Buffer, uint32_t Length);
uint8_t W25Q128_ProgramPage(uint32_t Address, const uint8_t *Buffer, uint16_t Length);
uint8_t W25Q128_EraseSector(uint32_t Address);

#define W25Q128_CAPACITY_BYTES  (16UL * 1024UL * 1024UL)

#endif
