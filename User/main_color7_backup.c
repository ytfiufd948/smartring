#include "stm32f10x.h"

#define LED_R   (1U << 0)   // PB0
#define LED_G   (1U << 1)   // PB1
#define LED_B   (1U << 5)   // PB5
#define LED_MSK (LED_R | LED_G | LED_B)

void Delay(uint32_t n);

int main(void)
{
    uint8_t i;
    const uint8_t color[7][3] = {
        {1,0,0}, {0,1,0}, {0,0,1}, {1,1,0}, {0,1,1}, {1,0,1}, {1,1,1}
    };

    /* 1. ?? GPIOB ?? */
    RCC->APB2ENR |= (1U << 3);

    /* 2. ?? PB0/PB1/PB5 ????? 50MHz */
    GPIOB->CRL &= 0xFF0FF0F0;   // ?? PB0?PB1?PB5 ???
    GPIOB->CRL |= 0x00300033;   // CNF=00, MODE=11

    GPIOB->ODR &= ~LED_MSK;     // ????

    while (1)
    {
        for (i = 0; i < 7; i++)
        {
            uint16_t val = 0;
            if (color[i][0]) val |= LED_R;
            if (color[i][1]) val |= LED_G;
            if (color[i][2]) val |= LED_B;
            GPIOB->ODR = (GPIOB->ODR & ~LED_MSK) | val;
            Delay(0xFFFFF);
        }
    }
}

void Delay(uint32_t n)
{
    while (n--);
}
