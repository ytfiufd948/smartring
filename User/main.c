#include "stm32f10x.h"

static void delay(volatile uint32_t n)
{
    while (n--)
    {
        volatile uint32_t i = 80;
        while (i--);
    }
}

int main(void)
{
    /* 1. ?? GPIOA ??(APB2) */
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN;

    /* 2. ?? PA8:????,50MHz
       CRH ? PA8 ?? MODE8[1:0] + CNF8[1:0] */
    GPIOA->CRH &= ~(GPIO_CRH_MODE8 | GPIO_CRH_CNF8);
    GPIOA->CRH |= GPIO_CRH_MODE8;   /* MODE8 = 11 -> ?? 50MHz,CNF8 = 00 -> ?? */

    /* 3. ??????? */
    GPIOA->BSRR = GPIO_BSRR_BS8;

    while (1)
    {
        GPIOA->BSRR = GPIO_BSRR_BR8;   /* PA8 ??? */
        delay(1000);

        GPIOA->BSRR = GPIO_BSRR_BS8;   /* PA8 ??? */
        delay(1000);
    }
}
