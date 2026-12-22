#include "stm32f10x.h"
#include "VideoStorage.h"
#include "W25Q128.h"
#include "OLED.h"
#include <string.h>

#define DIR_SECTOR_SIZE       0x1000UL
#define DIR_A_ADDRESS         0x000000UL
#define DIR_B_ADDRESS         0x001000UL
#define DATA_START_ADDRESS    0x002000UL
#define DIR_HEADER_SIZE       16U
#define DIR_ENTRY_SIZE        24U
#define DIR_MAX_ENTRIES       ((DIR_SECTOR_SIZE - DIR_HEADER_SIZE) / DIR_ENTRY_SIZE)

#define FRAME_BYTES           1024UL
#define UPLOAD_PACKET_BYTES   128U
#define UPLOAD_PACKET_SIZE    130U
#define UART_BAUD_RATE        460800UL

#define RESP_READY            0xA1U
#define RESP_PACKET_OK        0xA2U
#define RESP_COMPLETE         0xA3U
#define RESP_BAD_HEADER       0xE1U
#define RESP_BAD_PACKET       0xE2U
#define RESP_NO_SPACE         0xE3U
#define RESP_FLASH_ERROR      0xE4U
#define RESP_PACKET_CRC       0xE5U
#define RESP_DIRECTORY_ERROR  0xE6U

static uint8_t DirectoryBuffer[DIR_SECTOR_SIZE];
static uint8_t DirectoryScratch[DIR_SECTOR_SIZE];
static uint8_t FrameBuffer[FRAME_BYTES];
static uint8_t PacketBuffer[UPLOAD_PACKET_SIZE];
static uint8_t DirectoryLoaded;
static uint8_t ActiveDirectory = 0xFF;

static uint16_t Get16(const uint8_t *p)
{
	return ((uint16_t)p[0] << 8) | p[1];
}

static uint32_t Get32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) |
	       ((uint32_t)p[1] << 16) |
	       ((uint32_t)p[2] << 8) |
	       p[3];
}

static void Put16(uint8_t *p, uint16_t Value)
{
	p[0] = (uint8_t)(Value >> 8);
	p[1] = (uint8_t)Value;
}

static void Put32(uint8_t *p, uint32_t Value)
{
	p[0] = (uint8_t)(Value >> 24);
	p[1] = (uint8_t)(Value >> 16);
	p[2] = (uint8_t)(Value >> 8);
	p[3] = (uint8_t)Value;
}

static uint16_t Crc16(const uint8_t *Data, uint16_t Length)
{
	uint16_t Crc = 0xFFFF;
	uint16_t i;
	uint8_t Bit;

	for (i = 0; i < Length; i ++)
	{
		Crc ^= (uint16_t)Data[i] << 8;
		for (Bit = 0; Bit < 8; Bit ++)
		{
			if (Crc & 0x8000)
			{
				Crc = (uint16_t)((Crc << 1) ^ 0x1021);
			}
			else
			{
				Crc <<= 1;
			}
		}
	}
	return Crc;
}

static uint32_t DirectoryCrc(const uint8_t *Data)
{
	uint32_t Crc = 0xFFFFFFFFUL;
	uint16_t i;
	uint8_t Bit;

	/* Bytes 12..15 hold the CRC itself and are excluded. */
	for (i = 0; i < DIR_SECTOR_SIZE; i ++)
	{
		if (i < 12 || i >= 16)
		{
			Crc ^= (uint32_t)Data[i] << 24;
			for (Bit = 0; Bit < 8; Bit ++)
			{
				if (Crc & 0x80000000UL)
				{
					Crc = (Crc << 1) ^ 0x04C11DB7UL;
				}
				else
				{
					Crc <<= 1;
				}
			}
		}
	}
	return Crc ^ 0xFFFFFFFFUL;
}

static uint8_t EntryIsValid(const uint8_t *Entry)
{
	uint16_t Id = Get16(Entry + 4);
	uint16_t Fps = Get16(Entry + 6);
	uint32_t Address = Get32(Entry + 8);
	uint32_t Frames = Get32(Entry + 12);
	uint32_t Bytes = Get32(Entry + 16);
	uint32_t Capacity = W25Q128_CAPACITY_BYTES;

	(void)Id;
	if (Get32(Entry) != 0x56494431UL ||
		Get16(Entry + 20) != Crc16(Entry, 20))
	{
		return 0;
	}
	if (Capacity < DATA_START_ADDRESS || Fps < 1 || Fps > 60 ||
		Frames == 0 || Frames > Capacity / FRAME_BYTES)
	{
		return 0;
	}
	if (Bytes != Frames * FRAME_BYTES ||
		Address < DATA_START_ADDRESS ||
		(Address & 0x0FFFUL) != 0 ||
		Address >= Capacity ||
		Bytes > Capacity - Address)
	{
		return 0;
	}
	return 1;
}

static uint8_t DirectoryIsValid(const uint8_t *Data, uint8_t *Count, uint32_t *Generation)
{
	uint8_t i;
	uint8_t StoredCount = Data[5];

	if (Data[0] != 'W' || Data[1] != '2' || Data[2] != '5' ||
		Data[3] != 'D' || Data[4] != 1 ||
		StoredCount > DIR_MAX_ENTRIES)
	{
		return 0;
	}
	if (Get32(Data + 12) != DirectoryCrc(Data))
	{
		return 0;
	}
	for (i = 0; i < StoredCount; i ++)
	{
		if (!EntryIsValid(Data + DIR_HEADER_SIZE + (uint16_t)i * DIR_ENTRY_SIZE))
		{
			return 0;
		}
	}
	*Count = StoredCount;
	*Generation = Get32(Data + 8);
	return 1;
}

static uint8_t PageIsBlank(const uint8_t *Page)
{
	uint16_t i;
	for (i = 0; i < 256; i ++)
	{
		if (Page[i] != 0xFF)
		{
			return 0;
		}
	}
	return 1;
}

static uint8_t CommitDirectory(void)
{
	uint8_t Target;
	uint8_t VerifyBuffer[256];
	uint16_t Page;

	Put32(DirectoryBuffer + 12, 0);
	Put32(DirectoryBuffer + 12, DirectoryCrc(DirectoryBuffer));
	Target = (ActiveDirectory == 0) ? 1 : 0;

	if (!W25Q128_EraseSector(Target ? DIR_B_ADDRESS : DIR_A_ADDRESS))
	{
		return 0;
	}
	for (Page = 0; Page < DIR_SECTOR_SIZE; Page += 256)
	{
		if (!PageIsBlank(DirectoryBuffer + Page))
		{
			if (!W25Q128_ProgramPage(
				(Target ? DIR_B_ADDRESS : DIR_A_ADDRESS) + Page,
				DirectoryBuffer + Page, 256))
			{
				return 0;
			}
		}
	}

	/* Read the new copy back before it becomes the active directory. */
	for (Page = 0; Page < DIR_SECTOR_SIZE; Page += 256)
	{
		if (!W25Q128_Read(
			(Target ? DIR_B_ADDRESS : DIR_A_ADDRESS) + Page,
			VerifyBuffer, 256) ||
			memcmp(VerifyBuffer, DirectoryBuffer + Page, 256) != 0)
		{
			return 0;
		}
	}
	ActiveDirectory = Target;
	return 1;
}

static uint8_t LoadDirectory(void)
{
	uint8_t CountA;
	uint8_t CountB;
	uint32_t GenerationA;
	uint32_t GenerationB;
	uint8_t ValidA;
	uint8_t ValidB;

	if (DirectoryLoaded)
	{
		return 1;
	}
	if (!W25Q128_Read(DIR_A_ADDRESS, DirectoryScratch, DIR_SECTOR_SIZE) ||
		!W25Q128_Read(DIR_B_ADDRESS, DirectoryBuffer, DIR_SECTOR_SIZE))
	{
		return 0;
	}
	ValidA = DirectoryIsValid(DirectoryScratch, &CountA, &GenerationA);
	ValidB = DirectoryIsValid(DirectoryBuffer, &CountB, &GenerationB);

	if (ValidA && ValidB)
	{
		if ((int32_t)(GenerationA - GenerationB) >= 0)
		{
			memcpy(DirectoryBuffer, DirectoryScratch, DIR_SECTOR_SIZE);
			ActiveDirectory = 0;
		}
		else
		{
			ActiveDirectory = 1;
		}
		DirectoryLoaded = 1;
		return 1;
	}
	if (ValidA)
	{
		memcpy(DirectoryBuffer, DirectoryScratch, DIR_SECTOR_SIZE);
		ActiveDirectory = 0;
		DirectoryLoaded = 1;
		return 1;
	}
	if (ValidB)
	{
		ActiveDirectory = 1;
		DirectoryLoaded = 1;
		return 1;
	}

	/* A blank/unrelated external Flash gets a fresh, CRC-protected directory. */
	memset(DirectoryBuffer, 0xFF, DIR_SECTOR_SIZE);
	DirectoryBuffer[0] = 'W';
	DirectoryBuffer[1] = '2';
	DirectoryBuffer[2] = '5';
	DirectoryBuffer[3] = 'D';
	DirectoryBuffer[4] = 1;
	DirectoryBuffer[5] = 0;
	Put32(DirectoryBuffer + 8, 1);
	ActiveDirectory = 0xFF;
	if (!CommitDirectory())
	{
		return 0;
	}
	DirectoryLoaded = 1;
	return 1;
}

static int16_t FindVideo(uint16_t VideoId)
{
	uint8_t i;
	for (i = 0; DirectoryBuffer[5] != 0xFF && i < DirectoryBuffer[5]; i ++)
	{
		if (Get16(DirectoryBuffer + DIR_HEADER_SIZE + (uint16_t)i * DIR_ENTRY_SIZE + 4) == VideoId)
		{
			return i;
		}
	}
	return -1;
}

static uint32_t AlignSector(uint32_t Value)
{
	return (Value + DIR_SECTOR_SIZE - 1) & ~(DIR_SECTOR_SIZE - 1);
}

static uint8_t AllocateVideoSpace(uint32_t Bytes, uint32_t *Address)
{
	uint32_t End = DATA_START_ADDRESS;
	uint32_t UsedBytes = AlignSector(Bytes);
	uint32_t Capacity = W25Q128_CAPACITY_BYTES;
	uint32_t EntryEnd;
	uint8_t i;
	uint8_t *Entry;

	for (i = 0; i < DirectoryBuffer[5]; i ++)
	{
		Entry = DirectoryBuffer + DIR_HEADER_SIZE + (uint16_t)i * DIR_ENTRY_SIZE;
		EntryEnd = Get32(Entry + 8) + AlignSector(Get32(Entry + 16));
		if (EntryEnd > End)
		{
			End = EntryEnd;
		}
	}
	if (Capacity < DATA_START_ADDRESS || End > Capacity ||
		UsedBytes > Capacity - End)
	{
		return 0;
	}
	*Address = End;
	return 1;
}

static uint8_t StoreDirectoryEntry(uint16_t VideoId, uint16_t Fps,
	uint32_t Address, uint32_t Frames, uint32_t Bytes)
{
	uint8_t Entry[DIR_ENTRY_SIZE];
	int16_t Index = FindVideo(VideoId);
	uint8_t Destination;

	if (Index < 0)
	{
		if (DirectoryBuffer[5] >= DIR_MAX_ENTRIES)
		{
			return 0;
		}
		Destination = DirectoryBuffer[5];
		DirectoryBuffer[5] ++;
	}
	else
	{
		Destination = (uint8_t)Index;
	}

	memset(Entry, 0xFF, sizeof(Entry));
	Put32(Entry, 0x56494431UL);
	Put16(Entry + 4, VideoId);
	Put16(Entry + 6, Fps);
	Put32(Entry + 8, Address);
	Put32(Entry + 12, Frames);
	Put32(Entry + 16, Bytes);
	Put16(Entry + 20, Crc16(Entry, 20));
	memcpy(DirectoryBuffer + DIR_HEADER_SIZE + (uint16_t)Destination * DIR_ENTRY_SIZE,
		Entry, DIR_ENTRY_SIZE);
	Put32(DirectoryBuffer + 8, Get32(DirectoryBuffer + 8) + 1);

	return CommitDirectory();
}

static void SysTick_StartFreeRunning(void)
{
	SysTick->CTRL = 0;
	SysTick->LOAD = 0x00FFFFFFUL;
	SysTick->VAL = 0;
	SysTick->CTRL = 0x00000005UL;
}

static void Uart_Init(void)
{
	GPIO_InitTypeDef GPIO_InitStructure;
	USART_InitTypeDef USART_InitStructure;

	RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_USART1, ENABLE);

	GPIO_InitStructure.GPIO_Pin = GPIO_Pin_9;
	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_PP;
	GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
	GPIO_Init(GPIOA, &GPIO_InitStructure);

	GPIO_InitStructure.GPIO_Pin = GPIO_Pin_10;
	GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IPU;
	GPIO_Init(GPIOA, &GPIO_InitStructure);

	USART_InitStructure.USART_BaudRate = UART_BAUD_RATE;
	USART_InitStructure.USART_WordLength = USART_WordLength_8b;
	USART_InitStructure.USART_StopBits = USART_StopBits_1;
	USART_InitStructure.USART_Parity = USART_Parity_No;
	USART_InitStructure.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
	USART_InitStructure.USART_Mode = USART_Mode_Tx | USART_Mode_Rx;
	USART_Init(USART1, &USART_InitStructure);
	USART_Cmd(USART1, ENABLE);
}

static void Uart_SendByte(uint8_t Byte)
{
	while ((USART1->SR & USART_FLAG_TXE) == 0);
	USART1->DR = Byte;
}

static void Uart_SendPrompt(void)
{
	char *Text = "W25READY\r\n";
	while (*Text != '\0')
	{
		Uart_SendByte((uint8_t)*Text ++);
	}
}

static uint8_t Uart_ReadExact(uint8_t *Buffer, uint16_t Length, uint32_t TimeoutMs)
{
	uint16_t Index = 0;
	uint32_t Last = SysTick->VAL;
	uint32_t Now;
	uint32_t Elapsed = 0;
	uint32_t TimeoutCycles = (SystemCoreClock / 1000UL) * TimeoutMs;

	while (Index < Length)
	{
		Now = SysTick->VAL;
		if (Now != Last)
		{
			Elapsed += Last - Now;
			if (Now > Last)
			{
				Elapsed += SysTick->LOAD + 1;
			}
			Last = Now;
		}
		if (Elapsed >= TimeoutCycles)
		{
			return 0;
		}
		if (USART1->SR & USART_FLAG_RXNE)
		{
			Buffer[Index ++] = (uint8_t)USART1->DR;
		}
	}
	return 1;
}

static uint8_t HandleUpload(const uint8_t *Header)
{
	uint8_t Fps = Header[6];
	uint16_t VideoId = Get16(Header + 8);
	uint32_t Frames = Get32(Header + 10);
	uint32_t Bytes = Get32(Header + 14);
	uint32_t Address;
	uint32_t Chunk;
	uint32_t Offset;
	uint32_t Chunks;
	uint8_t Retry;
	uint8_t Response;
	uint32_t Capacity = W25Q128_CAPACITY_BYTES;

	if (Capacity < DATA_START_ADDRESS || Fps < 1 || Fps > 60 ||
		Frames == 0 || Frames > Capacity / FRAME_BYTES ||
		Bytes != Frames * FRAME_BYTES ||
		!AllocateVideoSpace(Bytes, &Address))
	{
		Uart_SendByte(RESP_NO_SPACE);
		return 0;
	}

	Uart_SendByte(RESP_READY);
	Chunks = Bytes / UPLOAD_PACKET_BYTES;
	for (Chunk = 0; Chunk < Chunks; Chunk ++)
	{
		Retry = 0;
		for (;;)
		{
			if (!Uart_ReadExact(PacketBuffer, UPLOAD_PACKET_SIZE, 3000))
			{
				Uart_SendByte(RESP_BAD_PACKET);
				return 0;
			}
			if (Crc16(PacketBuffer, UPLOAD_PACKET_BYTES) !=
				Get16(PacketBuffer + UPLOAD_PACKET_BYTES))
			{
				Uart_SendByte(RESP_PACKET_CRC);
				if (Retry ++ >= 3)
				{
					return 0;
				}
				continue;
			}
			break;
		}

		Offset = Chunk * UPLOAD_PACKET_BYTES;
		if ((Offset & 0x0FFFUL) == 0 &&
			!W25Q128_EraseSector(Address + Offset))
		{
			Uart_SendByte(RESP_FLASH_ERROR);
			return 0;
		}
		if (!W25Q128_ProgramPage(Address + Offset, PacketBuffer,
			UPLOAD_PACKET_BYTES))
		{
			Uart_SendByte(RESP_FLASH_ERROR);
			return 0;
		}
		if (Chunk + 1 == Chunks)
		{
			if (!StoreDirectoryEntry(VideoId, Fps, Address, Frames, Bytes))
			{
				Uart_SendByte(RESP_DIRECTORY_ERROR);
				return 0;
			}
			Response = RESP_COMPLETE;
		}
		else
		{
			Response = RESP_PACKET_OK;
		}
		Uart_SendByte(Response);
	}
	return 1;
}

static void HandleCommand(const uint8_t *Header)
{
	uint8_t Command = Header[5];

	if (!DirectoryLoaded && !LoadDirectory())
	{
		Uart_SendByte(RESP_FLASH_ERROR);
		return;
	}
	if (Command == 2)
	{
		/* Keep the current directory intact until the empty replacement is stored. */
		memset(DirectoryBuffer + DIR_HEADER_SIZE, 0xFF,
			DIR_SECTOR_SIZE - DIR_HEADER_SIZE);
		DirectoryBuffer[5] = 0;
		Put32(DirectoryBuffer + 8, Get32(DirectoryBuffer + 8) + 1);
		if (CommitDirectory())
		{
			Uart_SendByte(RESP_COMPLETE);
		}
		else
		{
			Uart_SendByte(RESP_DIRECTORY_ERROR);
		}
		return;
	}
	if (Command != 1)
	{
		Uart_SendByte(RESP_BAD_HEADER);
		return;
	}
	HandleUpload(Header);
}

uint8_t VideoStorage_BootUpload(uint32_t WaitMilliseconds)
{
	uint8_t Session;

	if (!W25Q128_Init() || !LoadDirectory())
	{
		return 0;
	}
	Uart_Init();
	SysTick_StartFreeRunning();

	/* A few sessions allow several clips to be uploaded before one reset. */
	for (Session = 0; Session < 4; Session ++)
	{
		Uart_SendPrompt();
		if (!Uart_ReadExact(PacketBuffer, 20, WaitMilliseconds))
		{
			break;
		}
		if (PacketBuffer[0] != 'W' || PacketBuffer[1] != '2' ||
			PacketBuffer[2] != '5' || PacketBuffer[3] != 'V' ||
			PacketBuffer[4] != 1 ||
			Get16(PacketBuffer + 18) != Crc16(PacketBuffer, 18))
		{
			Uart_SendByte(RESP_BAD_HEADER);
			continue;
		}
		HandleCommand(PacketBuffer);
	}
	return 1;
}

static void Timing_Init(void)
{
	*(volatile uint32_t *)0xE000EDFCUL |= (1UL << 24);
	*(volatile uint32_t *)0xE0001004UL = 0;
	*(volatile uint32_t *)0xE0001000UL |= 1UL;
}

uint8_t VideoStorage_Play(uint16_t VideoId)
{
	int16_t Index;
	uint8_t *Entry;
	uint32_t Address;
	uint32_t Frames;
	uint32_t Frame;
	uint32_t StartCycle;
	uint32_t FrameCycles;
	uint16_t Fps;

	if (!DirectoryLoaded && !LoadDirectory())
	{
		return 0;
	}
	Index = FindVideo(VideoId);
	if (Index < 0)
	{
		return 0;
	}
	Entry = DirectoryBuffer + DIR_HEADER_SIZE + (uint16_t)Index * DIR_ENTRY_SIZE;
	Address = Get32(Entry + 8);
	Frames = Get32(Entry + 12);
	Fps = Get16(Entry + 6);
	FrameCycles = SystemCoreClock / Fps;
	Timing_Init();

	for (;;)
	{
		for (Frame = 0; Frame < Frames; Frame ++)
		{
			StartCycle = *(volatile uint32_t *)0xE0001004UL;
			if (!W25Q128_Read(Address + Frame * FRAME_BYTES,
				FrameBuffer, FRAME_BYTES))
			{
				return 0;
			}
			OLED_ShowBMP(0, 0, 128, 64, FrameBuffer, 1);
			while (*(volatile uint32_t *)0xE0001004UL - StartCycle < FrameCycles)
			{
			}
		}
	}
}
