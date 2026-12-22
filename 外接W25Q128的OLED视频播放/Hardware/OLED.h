#ifndef __OLED_H
#define __OLED_H

#include <stdint.h>

void OLED_Init(void);
void OLED_Clear(void);
void OLED_ShowString(uint8_t Line, uint8_t Column, char *String);
void OLED_ShowBMP(uint8_t X, uint8_t Y, uint8_t Width, uint8_t Height,
	const uint8_t *Bitmap, uint8_t Mode);

#endif
