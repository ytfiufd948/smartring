/**
 * @file    beep_sos_pwm.c
 * @brief   野火指南者 STM32F103VET6 —— 蜂鸣器循环播放 SOS（摩尔斯电码，TIM1-PWM 驱动）
 * @note    纯寄存器操作，不依赖标准外设库；文件带独立 main()，可直接当作主程序编译
 *
 * 硬件（依据《野火_指南者原理图_2020-05-06》第3页 蜂鸣器部分）：
 *   PA8 --R19(1K)--> Q4(NPN) 基极，基极另有 R12(10K) 下拉到 GND
 *   Q4 集电极接蜂鸣器负端，蜂鸣器正端接 3V3，D6(1N4148) 反向并联做续流
 *   => PA8 输出高电平，Q4 导通，蜂鸣器响；输出低电平，蜂鸣器停
 *   注意：板上 PA8 与蜂鸣器之间有一个调帽（跳线帽），必须插上才会响
 *
 * 为什么用 PWM 而不是单纯拉高：
 *   该蜂鸣器为电磁式无源蜂鸣器，只给直流不会响，必须给 2~4kHz 方波；
 *   用 TIM1_CH1(PA8) 输出 2.7kHz、50% 占空比的方波，靠“开/关输出”来做滴答节奏。
 *   若你的板子上是有源蜂鸣器，把 BUZZER_ACTIVE 改成 1 即可（改成普通 IO 拉高）。
 *
 * SOS 节奏（国际摩尔斯标准，1 单元 = UNIT_MS）：
 *   点 = 响 1 单元 + 停 1 单元
 *   划 = 响 3 单元 + 停 1 单元
 *   字母之间停 3 单元，整组（SOS）之间停 7 单元
 */

#include "stm32f10x.h"

/* ============================ 用户可调参数 ============================ */

#define UNIT_MS         120u    /* 基本时间单位(ms)：120 是标准速率，改小节奏更快 */
#define TONE_HZ         2700u   /* 无源蜂鸣器驱动频率(Hz)：2~4kHz 最响，2.7k 常见谐振点 */
#define DUTY_PERCENT    50u     /* PWM 占空比(%)：50 最响也最省心 */
#define BUZZER_ACTIVE   0       /* 0 = 无源蜂鸣器(本板，PWM驱动)；1 = 有源蜂鸣器(直流电平驱动) */

/* ============================ 毫秒延时 ============================ */

/**
 * @brief  毫秒级延时
 * @note   SysTick 是 24 位递减计数器，72MHz 下最长约 233ms 就会溢出，
 *         所以按 100ms 一段分段计时；只查询 COUNTFLAG，不开 SysTick 中断。
 */
static void Delay_ms(uint32_t ms)
{
    uint32_t n;

    while (ms > 0u)
    {
        n = (ms > 100u) ? 100u : ms;

        SysTick->LOAD = (uint32_t)(SystemCoreClock / 1000u * n) - 1u;
        SysTick->VAL  = 0u;
        SysTick->CTRL = SysTick_CTRL_ENABLE_Msk | SysTick_CTRL_CLKSOURCE_Msk;

        while ((SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) == 0u)
        {
            /* 等计数到 0 */
        }

        SysTick->CTRL = 0u;     /* 关掉计数器，避免影响别的代码 */
        ms -= n;
    }
}

/* ============================ 蜂鸣器驱动 ============================ */

#if (BUZZER_ACTIVE)

/* ---- 有源蜂鸣器：当普通 IO 用，拉高即响 ---- */
static void Beep_Init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN;

    GPIOA->CRH &= ~(GPIO_CRH_CNF8 | GPIO_CRH_MODE8);
    GPIOA->CRH |=  GPIO_CRH_MODE8;      /* PA8 通用推挽输出 50MHz */

    GPIOA->BSRR = GPIO_BSRR_BR8;        /* 初始不响 */
}

static void Beep_On(void)  { GPIOA->BSRR = GPIO_BSRR_BS8; }
static void Beep_Off(void) { GPIOA->BSRR = GPIO_BSRR_BR8; }

#else

/* ---- 无源蜂鸣器：TIM1_CH1(PA8) 输出方波，用 MOE 位开关输出 ---- */
static void Beep_Init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_TIM1EN;

    /* PA8 -> 复用推挽输出 50MHz：CRH 中 CNF8=10(复用推挽)、MODE8=11 */
    GPIOA->CRH &= ~(GPIO_CRH_CNF8 | GPIO_CRH_MODE8);
    GPIOA->CRH |=  GPIO_CRH_CNF8_1 | GPIO_CRH_MODE8;

    /* 时基：72MHz / (71+1) = 1MHz 计数时钟 */
    TIM1->PSC  = 72u - 1u;
    /* ARR = 1MHz / f - 1，得到 2.7kHz 左右的方波 */
    TIM1->ARR  = (1000000u / TONE_HZ) - 1u;
    /* 占空比 = CCR1 / (ARR+1) */
    TIM1->CCR1 = ((1000000u / TONE_HZ) * DUTY_PERCENT) / 100u;

    /* 通道1：PWM 模式1、预装载使能、高电平有效、打开输出 */
    TIM1->CCMR1 &= ~(TIM_CCMR1_OC1M | TIM_CCMR1_CC1S);
    TIM1->CCMR1 |=  TIM_CCMR1_OC1M_2 | TIM_CCMR1_OC1M_1 | TIM_CCMR1_OC1PE;
    TIM1->CCER  &= ~(TIM_CCER_CC1P | TIM_CCER_CC1NP);
    TIM1->CCER  |=  TIM_CCER_CC1E;

    /* 高级定时器必须置 MOE 主输出使能，PWM 才会送到引脚 */
    TIM1->BDTR |= TIM_BDTR_MOE;

    /* 自动重装载预装载 + 启动计数；UG 让 PSC/ARR 立刻生效 */
    TIM1->CR1  |= TIM_CR1_ARPE;
    TIM1->EGR   = TIM_EGR_UG;
    TIM1->SR   &= ~TIM_SR_UIF;
    TIM1->CR1  |= TIM_CR1_CEN;

    TIM1->BDTR &= ~TIM_BDTR_MOE;        /* 初始关输出，不响 */
}

static void Beep_On(void)  { TIM1->BDTR |=  TIM_BDTR_MOE; }
static void Beep_Off(void) { TIM1->BDTR &= ~TIM_BDTR_MOE; }

#endif  /* BUZZER_ACTIVE */

/* ============================ 摩尔斯节拍 ============================ */

/** 点：响 1 单元，停 1 单元 */
static void Morse_Dot(void)
{
    Beep_On();
    Delay_ms(1u * UNIT_MS);
    Beep_Off();
    Delay_ms(1u * UNIT_MS);
}

/** 划：响 3 单元，停 1 单元 */
static void Morse_Dash(void)
{
    Beep_On();
    Delay_ms(3u * UNIT_MS);
    Beep_Off();
    Delay_ms(1u * UNIT_MS);
}

/** 字母间隔：标准要停 3 单元，元素后已停 1 单元，这里补 2 单元 */
static void Morse_LetterGap(void)
{
    Delay_ms(2u * UNIT_MS);
}

/** 单词/整组间隔：标准要停 7 单元，这里补 6 单元 */
static void Morse_WordGap(void)
{
    Delay_ms(6u * UNIT_MS);
}

/* ============================ SOS 播放 ============================ */

/**
 * @brief  播放一遍 SOS（... --- ...），约 34 个单元，120ms 单位下约 4 秒
 */
void SOS_PlayOnce(void)
{
    /* S：滴 滴 滴 */
    Morse_Dot();
    Morse_Dot();
    Morse_Dot();
    Morse_LetterGap();

    /* O：嗒— 嗒— 嗒— */
    Morse_Dash();
    Morse_Dash();
    Morse_Dash();
    Morse_LetterGap();

    /* S：滴 滴 滴 */
    Morse_Dot();
    Morse_Dot();
    Morse_Dot();
    Morse_WordGap();
}

/**
 * @brief  初始化并在死循环里反复播放 SOS
 */
void SOS_Loop(void)
{
    Beep_Init();

    while (1)
    {
        SOS_PlayOnce();
    }
}

/* ============================ 主函数 ============================ */

int main(void)
{
    SOS_Loop();

    return 0;   /* 不会执行到这里 */
}
