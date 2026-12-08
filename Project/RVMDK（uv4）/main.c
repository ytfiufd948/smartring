#include "stm32f10x.h"
/**
  ******************************************************************************
  * @file    stm32f10x_conf.h
  * @author  MCD Application Team
  * @version V3.6.0
  * @date    21-September-2015
  * @brief   Library configuration file.
  ******************************************************************************
  */

#ifndef __STM32F10x_CONF_H
#define __STM32F10x_CONF_H

#include "stm32f10x.h"

/* ??????,????? GPIO?RCC */
#define _STM32F10X_GPIO
#define _STM32F10X_RCC

/* ????????,????? */
//#define _STM32F10X_AFIO
//#define _STM32F10X_EXTI
//#define _STM32F10X_USART
//#define _STM32F10X_TIM
//#define _STM32F10X_ADC

#ifdef _STM32F10X_GPIO
  #include "stm32f10x_gpio.h"
#endif
#ifdef _STM32F10X_RCC
  #include "stm32f10x_rcc.h"
#endif

#ifdef  USE_FULL_ASSERT
/**
  * @brief  The assert_param macro is used for function's parameters check.
  * @param  expr: If expr is false, it calls assert_failed function
  *   which reports the name of the source file and the source
  *   line number of the call that failed.
  *   If expr is true, it returns no value.
  * @retval None
  */
  #define assert_param(expr) ((expr) ? (void)0 : assert_failed((uint8_t *)__FILE__, __LINE__))
  void assert_failed(uint8_t* file, uint32_t line);
#else
  #define assert_param(expr) ((void)0)
#endif

#endif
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
