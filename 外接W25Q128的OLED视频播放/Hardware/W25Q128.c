#include "stm32f10x.h"
#include "W25Q128.h"
#include "Delay.h"
#include <string.h>

#define W25_CS_PIN       GPIO_Pin_4
#define W25_CLK_PIN      GPIO_Pin_5
#define W25_DO_PIN       GPIO_Pin_6
#define W25_DI_PIN       GPIO_Pin_7

#define W25_CMD_WRITE_ENABLE  0x06
#define W25_CMD_READ_STATUS1  0x05
#define W25_CMD_READ_DATA     0x03
#define W25_CMD_PAGE_PROGRAM  0x02
#define W25_CMD_SECTOR_ERASE  0x20
#define W25_CMD_JEDEC_ID      0x9F
#define W25_CMD_RELEASE_POWER_DOWN 0xAB

static void W25_CS(uint8_t High)
{
	if (High)
	{
		GPIOA->BSRR = W25_CS_PIN;
	}
	else
	{
		GPIOA->BRR = W25_CS_PIN;
	}
}

static uint8_t W25_Transfer(uint8_t Byte)
{
	uint8_t i;
	uint8_t Result = 0;

	for (i = 0; i < 8; i ++)
	{
		if (Byte & (0x80 >> i))
		{
			GPIOA->BSRR = W25_DI_PIN;
		}
		else
		{
			GPIOA->BRR = W25_DI_PIN;
		}

		/* SPI mode 0: MISO is sampled while CLK is high. */
		GPIOA->BSRR = W25_CLK_PIN;
		__NOP();
		__NOP();
		Result <<= 1;
		if (GPIOA->IDR & W25_DO_PIN)
		{
			Result |= 0x01;
		}
		__NOP();
		__NOP();
		GPIOA->BRR = W25_CLK_PIN;
	}
	return Result;
}

static void W25_SendAddress(uint32_t Address24)
{
	W25_Transfer((uint8_t)(Address24 >> 16));
	W25_Transfer((uint8_t)(Address24 >> 8));
	W25_Transfer((uint8_t)Address24);
}

static uint8_t W25_WaitReady(void)
{
	uint32_t i;

	W25_CS(0);
	W25_Transfer(W25_CMD_READ_STATUS1);
	for (i = 0; i < 2000000UL; i ++)
	{
		if ((W25_Transfer(0xFF) & 0x01) == 0)
		{
			W25_CS(1);
			return 1;
		}
	}
	W25_CS(1);
	return 0;
}

static uint8_t W25_WriteEnable(void)
{
	W25_CS(0);
	W25_Transfer(W25_CMD_WRITE_ENABLE);
	W25_CS(1);
	__NOP();
	return 1;
}

uint8_t W25Q128_Init(void)
{
	GPIO_InitTypeDef GPIO_InitStructure;
	uint32_t ID;

	RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);

	GPIO_InitStructure.GPIO_Pin = W25_CS_PIN | W25_CLK_PIN | W25_DI_PIN;
	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;
	GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
	GPIO_Init(GPIOA, &GPIO_InitStructure);

	GPIO_InitStructure.GPIO_Pin = W25_DO_PIN;
	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IPU;
	GPIO_Init(GPIOA, &GPIO_InitStructure);

	W25_CS(1);
	GPIOA->BRR = W25_CLK_PIN;
	GPIOA->BRR = W25_DI_PIN;

	W25_CS(0);
	W25_Transfer(W25_CMD_RELEASE_POWER_DOWN);
	W25_CS(1);
	Delay_us(10);

	ID = W25Q128_ReadID();
	/*
	 * JEDEC ID layout is manufacturer/type/capacity. For example,
	 * W25Q128 returns 0xEF4018. The capacity code is therefore in the lowest
	 * byte, not in the highest byte as an older version of this driver assumed.
	 */
	if ((ID & 0xFF) != 0x18)
	{
		return 0;
	}
	return 1;
}

uint32_t W25Q128_ReadID(void)
{
	uint32_t ID;

	W25_CS(0);
	W25_Transfer(W25_CMD_JEDEC_ID);
	ID = (uint32_t)W25_Transfer(0xFF) << 16;
	ID |= (uint32_t)W25_Transfer(0xFF) << 8;
	ID |= W25_Transfer(0xFF);
	W25_CS(1);
	return ID;
}

uint8_t W25Q128_Read(uint32_t Address, uint8_t *Buffer, uint32_t Length)
{
	uint32_t i;

	if (Address >= W25Q128_CAPACITY_BYTES ||
		Length > W25Q128_CAPACITY_BYTES - Address)
	{
		return 0;
	}
	W25_CS(0);
	W25_Transfer(W25_CMD_READ_DATA);
	W25_SendAddress(Address);
	for (i = 0; i < Length; i ++)
	{
		Buffer[i] = W25_Transfer(0xFF);
	}
	W25_CS(1);
	return 1;
}

uint8_t W25Q128_ProgramPage(uint32_t Address, const uint8_t *Buffer, uint16_t Length)
{
	uint16_t i;

	if (Length == 0 || Length > 256 ||
		(Address & 0xFFUL) + Length > 256 ||
		Address >= W25Q128_CAPACITY_BYTES ||
		Length > W25Q128_CAPACITY_BYTES - Address)
	{
		return 0;
	}
	if (!W25_WaitReady())
	{
		return 0;
	}
	W25_WriteEnable();
	W25_CS(0);
	W25_Transfer(W25_CMD_PAGE_PROGRAM);
	W25_SendAddress(Address);
	for (i = 0; i < Length; i ++)
	{
		W25_Transfer(Buffer[i]);
	}
	W25_CS(1);
	return W25_WaitReady();
}

uint8_t W25Q128_EraseSector(uint32_t Address)
{
	if (Address >= W25Q128_CAPACITY_BYTES)
	{
		return 0;
	}
	Address &= ~0xFFFUL;
	if (!W25_WaitReady())
	{
		return 0;
	}
	W25_WriteEnable();
	W25_CS(0);
	W25_Transfer(W25_CMD_SECTOR_ERASE);
	W25_SendAddress(Address);
	W25_CS(1);
	return W25_WaitReady();
}
