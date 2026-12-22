#include "stm32f10x.h"
#include "OLED.h"
#include "VideoStorage.h"

/*
 * This is the four-digit hexadecimal video selector, not 1024 bytes of pixels.
 * Use the same value with Tools/upload_video.py before resetting the board.
 */
#define VIDEO_ID  0x0001

int main(void)
{
	char ReadyText[] = "  W25Q128 Ready";
	char NotReadyText[] = "W25Q128 FAIL";
	char PlayingText[] = "PLAYING";
	char MissingText[] = "VIDEO NOT FOUND";

	OLED_Init();
	OLED_Clear();
	OLED_ShowString(1, 1, ReadyText);

	/*
	 * USART1 listens for the uploader for two seconds. After an upload it
	 * offers another two-second slot, so several videos can be stored.
	 */
	if (!VideoStorage_BootUpload(2000))
	{
		OLED_Clear();
		OLED_ShowString(1, 1, NotReadyText);
		while (1)
		{
		}
	}

	OLED_Clear();
	OLED_ShowString(1, 1, PlayingText);

	if (!VideoStorage_Play(VIDEO_ID))
	{
		OLED_Clear();
		OLED_ShowString(1, 1, MissingText);
		while (1)
		{
		}
	}
	while (1)
	{
	}
}
