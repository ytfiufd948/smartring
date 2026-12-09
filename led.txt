/**
 * @file    main.c
 * @brief   STM32F103VET6 驱动 PB0/PB1/PB5 外接 RGB 灯，循环显示七色
 * @target  Keil uVision5 (ARMCC / ARMCLANG)
 * @note    纯寄存器操作，不依赖标准外设库
 *
 * 硬件连接（可按实际修改）：
 *   PB0 -> R（红）
 *   PB1 -> G（绿）
 *   PB5 -> B（蓝）
 *
 * 七色：红、绿、蓝、黄、青、品红、白
 */

/* STM32F103VET6 属于大容量(HD)产品；若 Keil 工程已定义则不会重复定义 */
#ifndef STM32F10X_HD
#define STM32F10X_HD
#endif

#include "stm32f10x.h"

/* ================= 用户配置 ================= */

/* LED 有效电平：
 *   0 = 共阳极接法，IO 输出低电平时点亮
 *   1 = 共阴极接法，IO 输出高电平时点亮
 * 根据你的硬件二选一即可。
 */
#define LED_ON_LEVEL        0u

/* 每种颜色停留时间(ms) */
#define LED_DELAY_MS        500u

/* ================= 引脚定义 ================= */
#define LED_R_MASK          (1u << 0)       /* PB0 */
#define LED_G_MASK          (1u << 1)       /* PB1 */
#define LED_B_MASK          (1u << 5)       /* PB5 */
#define LED_MASK_ALL        (LED_R_MASK | LED_G_MASK | LED_B_MASK)

/* 七色编码：bit2=R, bit1=G, bit0=B */
static const uint8_t SevenColorBits[7] =
{
    0x04,   /* 红   R       */
    0x02,   /* 绿     G     */
    0x01,   /* 蓝       B   */
    0x06,   /* 黄   R+G     */
    0x03,   /* 青     G+B   */
    0x05,   /* 品红 R+  B   */
    0x07    /* 白   R+G+B   */
};

/* ================= 1ms 时基 ================= */
static volatile uint32_t g_u32Tick = 0u;

void SysTick_Handler(void)
{
    g_u32Tick++;
}

static void Delay_ms(uint32_t u32Ms)
{
    uint32_t u32Start = g_u32Tick;
    while ((g_u32Tick - u32Start) < u32Ms)
    {
        /* 等待 SysTick 中断累加 */
    }
}

/* ================= 底层操作 ================= */

/**
 * @brief  控制单个引脚点亮/熄灭
 * @param  u32PinMask: 引脚位掩码，如 LED_R_MASK
 * @param  u8On: 1=点亮, 0=熄灭
 */
static void LED_SetOne(uint32_t u32PinMask, uint8_t u8On)
{
    if (u8On)
    {
#if (LED_ON_LEVEL == 1u)
        GPIOB->BSRR =  u32PinMask;          /* 输出高 -> 点亮 */
#else
        GPIOB->BSRR = (u32PinMask << 16);   /* 输出低 -> 点亮 */
#endif
    }
    else
    {
#if (LED_ON_LEVEL == 1u)
        GPIOB->BSRR = (u32PinMask << 16);   /* 输出低 -> 熄灭 */
#else
        GPIOB->BSRR =  u32PinMask;          /* 输出高 -> 熄灭 */
#endif
    }
}

/**
 * @brief  设置 RGB 组合颜色
 * @param  u8RgbBits: bit2=R, bit1=G, bit0=B
 */
static void LED_SetColor(uint8_t u8RgbBits)
{
    LED_SetOne(LED_R_MASK, (u8RgbBits & 0x04u) ? 1u : 0u);
    LED_SetOne(LED_G_MASK, (u8RgbBits & 0x02u) ? 1u : 0u);
    LED_SetOne(LED_B_MASK, (u8RgbBits & 0x01u) ? 1u : 0u);
}

/**
 * @brief  初始化 PB0/PB1/PB5 为推挽输出，初始全灭
 */
static void LED_GPIO_Init(void)
{
    /* 1. 使能 GPIOB 时钟（APB2） */
    RCC->APB2ENR |= RCC_APB2ENR_IOPBEN;

    /* 2. PB0/PB1/PB5 配置为通用推挽输出，50MHz
     *    CRL 每引脚占 4bit：CNF=00, MODE=11 -> 0x3
     */
    GPIOB->CRL &= ~(0x0Fu <<  0u);          /* PB0: 先清再设 */
    GPIOB->CRL |=  (0x03u <<  0u);

    GPIOB->CRL &= ~(0x0Fu <<  4u);          /* PB1 */
    GPIOB->CRL |=  (0x03u <<  4u);

    GPIOB->CRL &= ~(0x0Fu << 20u);          /* PB5 */
    GPIOB->CRL |=  (0x03u << 20u);

    /* 3. 初始状态：全部熄灭（输出无效电平） */
#if (LED_ON_LEVEL == 1u)
    GPIOB->BSRR = (LED_MASK_ALL << 16);     /* 输出低，熄灭 */
#else
    GPIOB->BSRR =  LED_MASK_ALL;            /* 输出高，熄灭 */
#endif
}

/* ================= 主函数 ================= */
int main(void)
{
    uint8_t i;

    SystemInit();                           /* 系统时钟初始化（通常 72MHz） */
    SysTick_Config(SystemCoreClock / 1000u);/* 配置 1ms  systick 中断 */

    LED_GPIO_Init();

    while (1)
    {
        for (i = 0u; i < 7u; i++)
        {
            LED_SetColor(SevenColorBits[i]);
            Delay_ms(LED_DELAY_MS);
        }
    }
}
