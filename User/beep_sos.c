/**
 * @file    beep_sos.c
 * @brief   野火指南者 STM32F103VET6 —— 蜂鸣器循环播放 SOS（摩尔斯电码）
 * @note    纯寄存器操作，不依赖标准外设库；可直接替换 User/main.c 的内容使用
 *
 * 硬件（依据《野火_指南者原理图》第3页）：
 *   BEEP 网络 -> PA8，经 74HC1G66GW 模拟开关 + NPN 三极管驱动蜂鸣器
 *   PA8 = 高电平 -> 三极管导通 -> 蜂鸣器响；低电平 -> 停
 *
 * SOS 节奏（国际摩尔斯标准，1 单元 = UNIT_MS）：
 *   点 = 1 单元响  + 1 单元停
 *   划 = 3 单元响  + 1 单元停
 *   字母之间停 3 单元，整组之间停 7 单元
 */

#include "stm32f10x.h"

/* ================= 用户可调参数 ================= */

#define UNIT_MS             150U    /* 基本时间单位(ms)，越小节奏越快 */
#define BEEP_ACTIVE_HIGH    1       /* 1 = 高电平响（指南者）；0 = 低电平响 */

/* ================= 引脚与电平操作 ================= */

#define BEEP_PORT           GPIOA
#define BEEP_PIN            8U

#if (BEEP_ACTIVE_HIGH)
  #define BEEP_ON()         (BEEP_PORT->BSRR = GPIO_BSRR_BS8)   /* PA8 输出高 */
  #define BEEP_OFF()        (BEEP_PORT->BSRR = GPIO_BSRR_BR8)   /* PA8 输出低 */
#else
  #define BEEP_ON()         (BEEP_PORT->BSRR = GPIO_BSRR_BR8)
  #define BEEP_OFF()        (BEEP_PORT->BSRR = GPIO_BSRR_BS8)
#endif

/* ================= 毫秒延时（查询 SysTick，不开中断） ================= */

/**
 * @brief  毫秒级延时
 * @note   SysTick 为 24 位递减计数器，72MHz 下最多约 233ms 会溢出，
 *         所以按 100ms 一段分段计时；不开启 SysTick 中断，避免与其他代码冲突。
 */
static void Delay_ms(uint32_t ms)
{
    uint32_t n;

    while (ms > 0U)
    {
        n = (ms > 100U) ? 100U : ms;

        SysTick->LOAD = (uint32_t)(SystemCoreClock / 1000U * n) - 1U;
        SysTick->VAL  = 0U;
        /* 时钟源选内核时钟(HCLK)，不开启中断 */
        SysTick->CTRL = SysTick_CTRL_ENABLE_Msk | SysTick_CTRL_CLKSOURCE_Msk;

        while ((SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) == 0U)
        {
            /* 等待计数到 0 */
        }

        SysTick->CTRL = 0U;     /* 关闭计数器 */
        ms -= n;
    }
}

/* ================= 蜂鸣器发声 ================= */

/**
 * @brief  响一声
 * @param  on_ms: 持续时间(ms)，调用返回后蜂鸣器已关闭
 */
static void Beep_Once(uint32_t on_ms)
{
    BEEP_ON();
    Delay_ms(on_ms);
    BEEP_OFF();
}

/**
 * @brief  PA8 初始化为 50MHz 推挽输出，初始关闭蜂鸣器
 * @note   PA8 在 CRH 中，每引脚 4bit：CNF8[1:0] + MODE8[1:0]
 *         CNF=00 通用推挽，MODE=11 输出 50MHz
 */
static void Beep_Init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN;                 /* 开 GPIOA 时钟(APB2) */

    BEEP_PORT->CRH &= ~(GPIO_CRH_CNF8 | GPIO_CRH_MODE8);
    BEEP_PORT->CRH |=  GPIO_CRH_MODE8;

    BEEP_OFF();
}

/* ================= 主函数 ================= */

int main(void)
{
    Beep_Init();

    while (1)
    {
        /* ---------- S：滴 滴 滴（3 个点） ---------- */
        Beep_Once(1U * UNIT_MS);  Delay_ms(1U * UNIT_MS);
        Beep_Once(1U * UNIT_MS);  Delay_ms(1U * UNIT_MS);
        Beep_Once(1U * UNIT_MS);  Delay_ms(3U * UNIT_MS);   /* 字母间隔 */

        /* ---------- O：嗒—— 嗒—— 嗒——（3 个划） ---------- */
        Beep_Once(3U * UNIT_MS);  Delay_ms(1U * UNIT_MS);
        Beep_Once(3U * UNIT_MS);  Delay_ms(1U * UNIT_MS);
        Beep_Once(3U * UNIT_MS);  Delay_ms(3U * UNIT_MS);   /* 字母间隔 */

        /* ---------- S：滴 滴 滴（3 个点） ---------- */
        Beep_Once(1U * UNIT_MS);  Delay_ms(1U * UNIT_MS);
        Beep_Once(1U * UNIT_MS);  Delay_ms(1U * UNIT_MS);
        Beep_Once(1U * UNIT_MS);  Delay_ms(7U * UNIT_MS);   /* 整组间隔，然后重播 */
    }
}
