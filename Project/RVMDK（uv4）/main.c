/**
  ******************************************************************************
  * @file    main.c
  * @brief   野火 F103 指南者（STM32F103VET6）：K1 切换 RGB 七色灯，K2 开关蜂鸣器
  * @note    纯寄存器版，不调用标准库函数，Keil 里直接编译
  ******************************************************************************
  * 硬件连接（见《野火_指南者原理图_2020-05-06.pdf》）
  *
  *   RGB 全彩灯（共阳极接 3V3，所以引脚输出低电平才亮）
  *       PB5 ---- 470 欧 ---- R
  *       PB0 ---- 330 欧 ---- G
  *       PB1 ---- 100 欧 ---- B
  *
  *   独立按键（板载 4.7k 上拉，松开为高电平，按下为低电平）
  *       KEY1 ---- PA0
  *       KEY2 ---- PC13
  *
  *   蜂鸣器（S8550 三极管驱动，PA8 输出低电平 -> 三极管导通 -> 响）
  *       PA8 ---- 1k ---- Q1(S8550) ---- BEEP
  ******************************************************************************
  * 功能
  *   1. 上电默认亮红灯；
  *   2. 每按一次 K1：红 -> 绿 -> 蓝 -> 黄 -> 青 -> 紫 -> 白 -> 红 …… 循环；
  *   3. 每按一次 K2：蜂鸣器在“响”和“停”之间切换。
  ******************************************************************************
  */

#include "stm32f10x.h"

/* ============================== 引脚定义 ============================== */
/* 位号直接对应 GPIO 端口 ODR / IDR 的位，方便后面用 BSRR 一起操作 */
#define LED_R_PIN      (1U << 5)                        /* PB5 红 */
#define LED_G_PIN      (1U << 0)                        /* PB0 绿 */
#define LED_B_PIN      (1U << 1)                        /* PB1 蓝 */
#define LED_ALL_PIN    (LED_R_PIN | LED_G_PIN | LED_B_PIN)

#define KEY1_PIN       (1U << 0)                        /* PA0  */
#define KEY2_PIN       (1U << 13)                       /* PC13 */

#define BEEP_PIN       (1U << 8)                        /* PA8  */

/* 七种颜色：每个元素表示“哪几路要点亮” */
static const uint16_t ColorTable[7] =
{
    LED_R_PIN,                                          /* 红 */
    LED_G_PIN,                                          /* 绿 */
    LED_B_PIN,                                          /* 蓝 */
    LED_R_PIN | LED_G_PIN,                              /* 黄 */
    LED_G_PIN | LED_B_PIN,                              /* 青 */
    LED_R_PIN | LED_B_PIN,                              /* 紫 */
    LED_R_PIN | LED_G_PIN | LED_B_PIN                   /* 白 */
};

/* =============================== 初始化 =============================== */

/**
 * @brief  板级初始化：时钟、灯、按键、蜂鸣器的引脚
 */
static void Board_Init(void)
{
    /* 1) 打开 GPIOA / GPIOB / GPIOC 时钟，三个口都挂在 APB2 上 */
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_IOPBEN | RCC_APB2ENR_IOPCEN;

    /* 2) PB0 / PB1 / PB5 都是 CRL 管（CRL 管 PB0~PB7，每个引脚占 4 位）
     * 推挽输出 CNF=00，MODE=10(2MHz) -> 0x2
     */
    GPIOB->CRL &= ~((0xFu << 0) | (0xFu << 4) | (0xFu << 20));   /* PB0 位0~3、PB1 位4~7、PB5 位20~23 */
    GPIOB->CRL |=  ((0x2u << 0) | (0x2u << 4) | (0x2u << 20));

    /* 3) PA8：推挽输出，2MHz（CRH 的 0~3 位） */
    GPIOA->CRH &= ~(0xFu << 0);
    GPIOA->CRH |=  (0x2u << 0);

    /* 4) PA0：上拉输入（CNF=10，MODE=00 -> 0x8）
     *    板上已有 4.7k 外部上拉，这里再开内部上拉，双保险
     */
    GPIOA->CRL &= ~(0xFu << 0);
    GPIOA->CRL |=  (0x8u << 0);

    /* 5) PC13：上拉输入（CRH 的 20~23 位） */
    GPIOC->CRH &= ~(0xFu << 20);
    GPIOC->CRH |=  (0x8u << 20);

    /* 6) 初始状态：灯全灭、蜂鸣器不响
     *    共阳极灯为低电平点亮，所以全灭 = 三路都输出高电平
     *    BSRR 低 16 位写 1 -> 对应引脚置高（BRR 或 BSRR 高 16 位则置低）
     */
    GPIOB->BSRR = LED_ALL_PIN;
    GPIOA->BSRR = BEEP_PIN;
}

/* =============================== 工具函数 =============================== */

/**
 * @brief  毫秒级延时（SysTick 轮询，不开中断）
 * @param  ms 延时时间，单位 ms
 */
static void Delay_ms(uint32_t ms)
{
    SysTick->LOAD = SystemCoreClock / 1000u - 1u;
    SysTick->VAL  = 0u;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;

    while (ms-- != 0u)
    {
        while ((SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) == 0u)
        {
            /* 等 1ms 计满 */
        }
    }

    SysTick->CTRL = 0u;
}

/**
 * @brief  点亮指定颜色的通道组合
 * @param  on_mask 要亮的通道，例如 LED_R_PIN | LED_G_PIN 表示黄色
 * @note   共阳极：亮的通道写低电平（BSRR 高 16 位复位），不亮的写高电平
 */
static void RGB_Show(uint16_t on_mask)
{
    GPIOB->BSRR = ((uint32_t)on_mask << 16) | (uint16_t)((~on_mask) & LED_ALL_PIN);
}

/* =============================== 按键扫描 =============================== */

#define KEY_NONE   0u
#define KEY_1      1u
#define KEY_2      2u

/**
 * @brief  扫描按键，返回“刚刚被按下”的那一个
 * @return KEY_NONE 没按 / KEY_1 K1 按下 / KEY_2 K2 按下
 * @note   流程：发现低电平 -> 延时 20ms 再确认（软件消抖）-> 等松手 -> 返回键值
 *         等松手是为了按住不放时只触发一次，不会连续切换
 */
static uint8_t Key_Scan(void)
{
    /* K1：PA0 */
    if ((GPIOA->IDR & KEY1_PIN) == 0u)
    {
        Delay_ms(20u);
        if ((GPIOA->IDR & KEY1_PIN) == 0u)
        {
            while ((GPIOA->IDR & KEY1_PIN) == 0u)
            {
                /* 等按键松开 */
            }
            return KEY_1;
        }
    }

    /* K2：PC13 */
    if ((GPIOC->IDR & KEY2_PIN) == 0u)
    {
        Delay_ms(20u);
        if ((GPIOC->IDR & KEY2_PIN) == 0u)
        {
            while ((GPIOC->IDR & KEY2_PIN) == 0u)
            {
                /* 等按键松开 */
            }
            return KEY_2;
        }
    }

    return KEY_NONE;
}

/* ================================= 主函数 ================================= */

int main(void)
{
    uint8_t color   = 0u;      /* 当前颜色索引，0 = 红 */
    uint8_t beep_on = 0u;      /* 蜂鸣器状态：0 停，1 响 */

    Board_Init();

    RGB_Show(ColorTable[color]);          /* 上电先亮红灯 */

    while (1)
    {
        switch (Key_Scan())
        {
            case KEY_1:                   /* K1：切到下一种颜色 */
                color++;
                if (color >= 7u)
                {
                    color = 0u;
                }
                RGB_Show(ColorTable[color]);
                break;

            case KEY_2:                   /* K2：蜂鸣器开 / 关 */
                beep_on = (uint8_t)(!beep_on);
                if (beep_on != 0u)
                {
                    GPIOA->BRR  = BEEP_PIN;   /* PA8 输出低 -> PNP 导通 -> 响 */
                }
                else
                {
                    GPIOA->BSRR = BEEP_PIN;   /* PA8 输出高 -> 关 */
                }
                break;

            default:
                break;
        }
    }
}

/* ================================ 备注 ================================
 * 1. 板上是有源蜂鸣器，给低电平就会连续响。如果你外接的是无源蜂鸣器，
 *    它需要 2~4kHz 方波才响，把 KEY_2 里的开/关换成循环翻转 PA8 即可，
 *    例如每 185us 翻转一次（约 2.7kHz），用 for 循环空跑做微秒延时。
 *
 * 2. 七色灯的亮度本来就不一样：PB5 串 470 欧（红最暗）、PB0 串 330 欧、
 *    PB1 串 100 欧（蓝最亮），这是硬件为平衡三种颜色亮度做的设计，正常现象。
 *
 * 3. 如果想让 K1 只做“开灯 / 关灯”，把 case KEY_1 改成：
 *        RGB_Show(0);            （三个通道全灭）
 *    再按一次恢复 ColorTable[color] 即可。
 *
 * 4. 想做呼吸灯 / 渐变色，可以把 GPIO 输出换成 TIM3 三路 PWM：
 *    PB5 = TIM3_CH2（需要 AFIO 部分重映射）、PB0 = TIM3_CH3、PB1 = TIM3_CH4。
 * ==================================================================== */
