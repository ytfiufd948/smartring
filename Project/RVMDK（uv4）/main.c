/**
  ******************************************************************************
  * @file    main.c
  * @brief   野火 F103 指南者（STM32F103VET6）RGB 全彩灯 —— 彩色流水灯
  * @note    单颗 RGB 灯，TIM3 三路 PWM 混色，颜色沿色相环平滑流动
  * @note    Keil MDK（ARMCC / ARMCLANG），标准外设库工程，纯寄存器操作
  ******************************************************************************
  * 硬件连接（野火指南者原理图 LED 部分）：
  *     PB5 --- TIM3_CH2 --- 红灯 R （串 470Ω）
  *     PB0 --- TIM3_CH3 --- 绿灯 G （串 330Ω）
  *     PB1 --- TIM3_CH4 --- 蓝灯 B （串 100Ω）
  *   三色 LED 的阳极公共端接 3V3，即共阳极：引脚输出低电平时点亮。
  *
  * 关键点：
  *   1. PB5 只有在 TIM3 部分重映射（AFIO_MAPR.TIM3_REMAP = 10）时才作为 CH2，
  *      所以必须配置 AFIO，否则红灯没有 PWM 输出。
  *   2. PSC = 71 → 计数时钟 1MHz；ARR = 255 → PWM 约 3.9kHz，
  *      于是 CCR 的值 0~255 正好就是该通道的亮度，写起来最直观。
  *   3. 共阳极接法下把通道设为“低电平有效”（CCxP = 1），
  *      CCR 越大 → 低电平时间越长 → 灯越亮。
  *
  * 修改建议：
  *   · 只想看七色硬切换，把 EFFECT_MODE 改成 EFFECT_SEVEN；
  *   · 觉得刺眼，把 BRIGHT_MAX 改小（如 120）；
  *   · 觉得变色太快，把 HUE_STEP 改小或 FRAME_MS 改大；
  *   · 白色偏色，微调 GAIN_R / GAIN_G / GAIN_B 三色补偿。
  ******************************************************************************
  */

#include "stm32f10x.h"

/* ============================== 可调参数 ============================== */

#define BRIGHT_MAX        200u    /* 整体亮度上限 0~255，越小越柔和 */
#define FRAME_MS          15u     /* 每帧停留时间(ms)，越小流转越快 */
#define HUE_STEP          3u      /* 每帧色相增量，0~1535 为完整一圈 */

#define EFFECT_RAINBOW    0       /* 效果 0：彩虹渐变（推荐） */
#define EFFECT_SEVEN      1       /* 效果 1：七色跳变 */
#define EFFECT_MODE       EFFECT_RAINBOW

/* 三色亮度补偿：蓝灯串 100Ω 最亮、红灯串 470Ω 最暗，可微调让白色更白 */
#define GAIN_R            255u
#define GAIN_G            220u
#define GAIN_B            170u

/* ======================= PWM 通道与灯珠的对应关系 ======================= */
/* 硬件改接时只需改这三行 */
#define RGB_R_CCR         (TIM3->CCR2)     /* PB5 */
#define RGB_G_CCR         (TIM3->CCR3)     /* PB0 */
#define RGB_B_CCR         (TIM3->CCR4)     /* PB1 */

#if (EFFECT_MODE == EFFECT_SEVEN)
/* 七色表：每行 {R, G, B}，亮度 0~255 */
static const uint8_t SevenColor[7][3] =
{
    {255u,   0u,   0u},   /* 红   */
    {255u, 255u,   0u},   /* 黄   */
    {  0u, 255u,   0u},   /* 绿   */
    {  0u, 255u, 255u},   /* 青   */
    {  0u,   0u, 255u},   /* 蓝   */
    {255u,   0u, 255u},   /* 品红 */
    {255u, 255u, 255u}    /* 白   */
};
#endif

/* ================================ 初始化 ================================ */

/**
 * @brief  RGB 灯初始化：PB5/PB0/PB1 复用为 TIM3 三路 PWM 输出
 */
static void RGB_Init(void)
{
    /* 1) 开时钟：GPIOB、AFIO 挂在 APB2；TIM3 挂在 APB1 */
    RCC->APB2ENR |= RCC_APB2ENR_IOPBEN | RCC_APB2ENR_AFIOEN;
    RCC->APB1ENR |= RCC_APB1ENR_TIM3EN;

    /* 2) TIM3 部分重映射：CH2 由 PA7 改到 PB5（CH3/PB0、CH4/PB1 本来就在）
     *    AFIO_MAPR 的 TIM3_REMAP[1:0] = 10 表示部分重映射
     */
    AFIO->MAPR = (AFIO->MAPR & ~(3u << 10)) | (2u << 10);

    /* 3) PB0 / PB1 / PB5 配置为复用推挽输出、50MHz
     *    GPIOx_CRL 每 4 位管一个引脚：CNF = 10（复用推挽），MODE = 11（50MHz）→ 0xB
     */
    GPIOB->CRL &= ~((0xFu << 0) | (0xFu << 4) | (0xFu << 20));
    GPIOB->CRL |=  ((0xBu << 0) | (0xBu << 4) | (0xBu << 20));

    /* 4) 时基：72MHz / (71 + 1) = 1MHz 计数；ARR = 255
     *    → PWM 频率 = 1MHz / 256 ≈ 3.9kHz，远高于人眼闪烁频率
     */
    TIM3->PSC = 71;
    TIM3->ARR = 255;
    TIM3->CR1 = 0;                         /* 向上计数，ARR/CCR 不预装载，改值立即生效 */

    /* 5) CH2 / CH3 / CH4 设为 PWM1 模式（CNT < CCR 时输出有效电平），使能 CCR 预装载 */
    TIM3->CCMR1 = (6u << 12) | (1u << 11);                         /* OC2M = 110, OC2PE = 1 */
    TIM3->CCMR2 = (6u << 4) | (1u << 3) | (6u << 12) | (1u << 11); /* OC3M / OC3PE / OC4M / OC4PE */

    /* 6) 共阳极 → 低电平点亮，通道设为低电平有效（CCxP = 1），并使能输出 */
    TIM3->CCER = (1u << 4)  | (1u << 5)     /* CC2E | CC2P */
               | (1u << 8)  | (1u << 9)     /* CC3E | CC3P */
               | (1u << 12) | (1u << 13);   /* CC4E | CC4P */

    /* 7) 先全灭再启动计数 */
    RGB_R_CCR = 0;
    RGB_G_CCR = 0;
    RGB_B_CCR = 0;
    TIM3->CR1 |= TIM_CR1_CEN;
}

/* ================================ 工具函数 ================================ */

/**
 * @brief  毫秒延时（SysTick 轮询方式，不开中断，不与工程里其他 SysTick 用法冲突）
 * @param  ms 延时毫秒数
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
            /* 等待 1ms 计满 */
        }
    }

    SysTick->CTRL = 0u;
}

/**
 * @brief  单通道亮度换算：0~255 的原始值 × 通道补偿 × 总亮度上限
 * @param  v    原始亮度 0~255
 * @param  gain 通道补偿 0~255（255 表示不衰减）
 * @return 写入 CCR 的值（0~255）
 */
static uint16_t Level(uint8_t v, uint8_t gain)
{
    return (uint16_t)(((uint32_t)v * (uint32_t)gain * BRIGHT_MAX) / (255u * 255u));
}

#if (EFFECT_MODE == EFFECT_RAINBOW)
/**
 * @brief  色相环 → RGB
 * @param  hue 色相 0~1535，每 256 为一个区间：
 *             0 = 红，256 = 黄，512 = 绿，768 = 青，1024 = 蓝，1280 = 品红
 * @param  r/g/b 输出三通道亮度 0~255
 */
static void Hue_To_RGB(uint16_t hue, uint8_t *r, uint8_t *g, uint8_t *b)
{
    uint16_t h = hue % 1536u;
    uint16_t x = h & 0x00FFu;              /* 当前区间内的位置 0~255 */

    if (h < 256u)       { *r = 255u;                *g = (uint8_t)x;          *b = 0u;    }  /* 红 → 黄 */
    else if (h < 512u)  { *r = (uint8_t)(255u - x); *g = 255u;                *b = 0u;    }  /* 黄 → 绿 */
    else if (h < 768u)  { *r = 0u;                  *g = 255u;                *b = (uint8_t)x; }  /* 绿 → 青 */
    else if (h < 1024u) { *r = 0u;                  *g = (uint8_t)(255u - x); *b = 255u;  }  /* 青 → 蓝 */
    else if (h < 1280u) { *r = (uint8_t)x;          *g = 0u;                  *b = 255u;  }  /* 蓝 → 品红 */
    else                { *r = 255u;                *g = 0u;                  *b = (uint8_t)(255u - x); }  /* 品红 → 红 */
}
#endif

/* ================================= 主函数 ================================= */

int main(void)
{
    RGB_Init();                            /* 时钟、GPIO、TIM3 一次配好 */

#if (EFFECT_MODE == EFFECT_RAINBOW)
    /* ---------- 彩虹渐变：色相匀速旋转，颜色平滑“流”过整圈 ---------- */
    {
        uint16_t hue = 0u;
        uint8_t  r, g, b;

        while (1)
        {
            Hue_To_RGB(hue, &r, &g, &b);

            RGB_R_CCR = Level(r, GAIN_R);
            RGB_G_CCR = Level(g, GAIN_G);
            RGB_B_CCR = Level(b, GAIN_B);

            Delay_ms(FRAME_MS);

            hue += HUE_STEP;
            if (hue >= 1536u)
            {
                hue -= 1536u;
            }
        }
    }
#else
    /* ---------- 七色跳变：红、黄、绿、青、蓝、品红、白依次切换 ---------- */
    {
        uint8_t idx = 0u;

        while (1)
        {
            RGB_R_CCR = Level(SevenColor[idx][0], GAIN_R);
            RGB_G_CCR = Level(SevenColor[idx][1], GAIN_G);
            RGB_B_CCR = Level(SevenColor[idx][2], GAIN_B);

            Delay_ms(500u);

            idx++;
            if (idx >= 7u)
            {
                idx = 0u;
            }
        }
    }
#endif
}
