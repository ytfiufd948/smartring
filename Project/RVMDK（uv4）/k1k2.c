/**
  ******************************************************************************
  * @file    k1k2.c
  * @brief   野火 F103 指南者（STM32F103VET6）：K1 控制七色灯，K2 控制蜂鸣器
  * @note    K1：按一下灯开始七色循环变化，再按一下灯灭
  *          K2：按一下蜂鸣器常鸣，再按一下停止
  ******************************************************************************
  * 硬件连接（见《野火_指南者原理图_2020-05-06.pdf》）
  *
  *   RGB 全彩灯（共阳极接 3V3，引脚输出低电平才亮）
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
  * 程序思路
  *   1. 把 SysTick 配成 1ms 的时基，主循环轮询 COUNTFLAG 拿到 1ms 节拍；
  *   2. 每 10ms 扫一次按键，K1 / K2 都是“按一下把状态翻转一次”；
  *   3. 灯亮着的时候每 500ms 换一种颜色；
  *      整个过程不用长延时，按键响应及时，不会出现“按了没反应”。
  ******************************************************************************
  */

#include "stm32f10x.h"

/* ============================== 参数与引脚 ============================== */

#define COLOR_MS       500u                             /* 每种颜色停留 500ms */

#define LED_R_PIN      (1U << 5)                        /* PB5 红 */
#define LED_G_PIN      (1U << 0)                        /* PB0 绿 */
#define LED_B_PIN      (1U << 1)                        /* PB1 蓝 */
#define LED_ALL_PIN    (LED_R_PIN | LED_G_PIN | LED_B_PIN)

#define KEY1_PIN       (1U << 0)                        /* PA0  */
#define KEY2_PIN       (1U << 13)                       /* PC13 */

#define BEEP_PIN       (1U << 8)                        /* PA8  */

/* 七种颜色：每个元素表示“哪几路要点亮”，顺序为 红 绿 蓝 黄 青 紫 白 */
static const uint16_t ColorTable[7] =
{
    LED_R_PIN,
    LED_G_PIN,
    LED_B_PIN,
    LED_R_PIN | LED_G_PIN,
    LED_G_PIN | LED_B_PIN,
    LED_R_PIN | LED_B_PIN,
    LED_R_PIN | LED_G_PIN | LED_B_PIN
};

/* =============================== 初始化 =============================== */

/**
 * @brief  板级初始化：GPIO 时钟和各个引脚
 */
static void Board_Init(void)
{
    /* 1) GPIOA / GPIOB / GPIOC 的时钟都挂在 APB2 上 */
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_IOPBEN | RCC_APB2ENR_IOPCEN;

    /* 2) PB0 / PB1 / PB5 推挽输出，2MHz
     *    CRL 管 PB0~PB7，每个引脚占 4 位：CNF[1:0] + MODE[1:0]
     *    推挽 CNF = 00，MODE = 10(2MHz) -> 0x2
     */
    GPIOB->CRL &= ~((0xFu << 0) | (0xFu << 4) | (0xFu << 20));
    GPIOB->CRL |=  ((0x2u << 0) | (0x2u << 4) | (0x2u << 20));

    /* 3) PA8 推挽输出，2MHz（CRH 的 0~3 位） */
    GPIOA->CRH &= ~(0xFu << 0);
    GPIOA->CRH |=  (0x2u << 0);

    /* 4) PA0 上拉输入：CNF = 10，MODE = 00 -> 0x8 */
    GPIOA->CRL &= ~(0xFu << 0);
    GPIOA->CRL |=  (0x8u << 0);

    /* 5) PC13 上拉输入（CRH 的 20~23 位） */
    GPIOC->CRH &= ~(0xFu << 20);
    GPIOC->CRH |=  (0x8u << 20);

    /* 6) 上电状态：灯全灭（共阳极 -> 三路输出高电平），蜂鸣器不响 */
    GPIOB->BSRR = LED_ALL_PIN;
    GPIOA->BSRR = BEEP_PIN;
}

/* =============================== 1ms 时基 =============================== */

/**
 * @brief  把 SysTick 配置成 1ms 一次，只开计数不开中断
 */
static void Tick_Init(void)
{
    SysTick->LOAD = SystemCoreClock / 1000u - 1u;
    SysTick->VAL  = 0u;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;
}

/**
 * @brief  查询 1ms 是否到点（读 CTRL 会同时清掉 COUNTFLAG）
 * @return 1 = 刚过 1ms，0 = 还没到
 */
static uint8_t Tick_1ms(void)
{
    if ((SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) != 0u)
    {
        return 1u;
    }
    return 0u;
}

/* ============================== 灯与蜂鸣器 ============================== */

/**
 * @brief  点亮指定通道
 * @param  on_mask 要亮的通道，如 LED_R_PIN | LED_G_PIN 表示黄色；传 0 表示全灭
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
 * @brief  按键扫描，必须每 10ms 调用一次
 * @return KEY_NONE 没按 / KEY_1 K1 刚按下 / KEY_2 K2 刚按下
 * @note   连续 2 次采样（20ms）都是低电平才认账，用来消抖；
 *         st1 / st2 记住“已经按下”的状态，所以按住不放只会触发一次
 */
static uint8_t Key_Scan(void)
{
    static uint8_t cnt1 = 0u, st1 = 0u;      /* K1 的计数和稳定状态 */
    static uint8_t cnt2 = 0u, st2 = 0u;      /* K2 的计数和稳定状态 */
    uint8_t key  = KEY_NONE;
    uint8_t raw1 = ((GPIOA->IDR & KEY1_PIN) == 0u) ? 1u : 0u;
    uint8_t raw2 = ((GPIOC->IDR & KEY2_PIN) == 0u) ? 1u : 0u;

    /* ---- K1 ---- */
    if (raw1 == st1)
    {
        cnt1 = 0u;                            /* 状态没变，重新计数 */
    }
    else if (++cnt1 >= 2u)
    {
        cnt1 = 0u;
        st1  = raw1;                          /* 确认状态真的变了 */
        if (st1 != 0u)
        {
            key = KEY_1;                      /* 只在“按下”时返回键值 */
        }
    }

    /* ---- K2 ---- */
    if (raw2 == st2)
    {
        cnt2 = 0u;
    }
    else if (++cnt2 >= 2u)
    {
        cnt2 = 0u;
        st2  = raw2;
        if ((st2 != 0u) && (key == KEY_NONE))
        {
            key = KEY_2;
        }
    }

    return key;
}

/* ================================= 主函数 ================================= */

int main(void)
{
    uint8_t  lamp_on   = 0u;      /* 0 = 灯灭，1 = 灯在七色循环 */
    uint8_t  beep_on   = 0u;      /* 0 = 蜂鸣器停，1 = 蜂鸣器常鸣 */
    uint8_t  color     = 0u;      /* 当前颜色 0~6 */
    uint16_t scan_cnt  = 0u;      /* 按键扫描节拍计数 */
    uint16_t color_cnt = 0u;      /* 变色节拍计数 */

    Board_Init();
    Tick_Init();

    RGB_Show(0u);                 /* 上电灯灭 */
    GPIOA->BSRR = BEEP_PIN;       /* 上电蜂鸣器不响 */

    while (1)
    {
        if (Tick_1ms() == 0u)
        {
            continue;             /* 还没到 1ms，继续轮询 */
        }

        /* ---------- 每 10ms 扫一次按键 ---------- */
        scan_cnt++;
        if (scan_cnt >= 10u)
        {
            scan_cnt = 0u;

            switch (Key_Scan())
            {
                case KEY_1:                       /* K1：灯 开 / 关 */
                    lamp_on = (uint8_t)(!lamp_on);
                    color_cnt = 0u;
                    if (lamp_on != 0u)
                    {
                        RGB_Show(ColorTable[color]);   /* 亮起当前这一色 */
                    }
                    else
                    {
                        RGB_Show(0u);                  /* 三路全灭 */
                    }
                    break;

                case KEY_2:                       /* K2：蜂鸣器 响 / 停 */
                    beep_on = (uint8_t)(!beep_on);
                    if (beep_on != 0u)
                    {
                        GPIOA->BRR  = BEEP_PIN;        /* PA8 低 -> 导通 -> 响 */
                    }
                    else
                    {
                        GPIOA->BSRR = BEEP_PIN;        /* PA8 高 -> 关闭 */
                    }
                    break;

                default:
                    break;
            }
        }

        /* ---------- 灯亮时，每 COLOR_MS 换一色 ---------- */
        if (lamp_on != 0u)
        {
            color_cnt++;
            if (color_cnt >= COLOR_MS)
            {
                color_cnt = 0u;
                color++;
                if (color >= 7u)
                {
                    color = 0u;
                }
                RGB_Show(ColorTable[color]);
            }
        }
        else
        {
            color_cnt = 0u;                        /* 灯灭时清掉计时 */
        }
    }
}

/* ================================ 备注 ================================
 * 1. 板上是有源蜂鸣器，给低电平就连续响。若外接的是无源蜂鸣器，
 *    需要 2~4kHz 方波才会响，得另外用定时器输出 PWM。
 *
 * 2. 想改变色速度，就改 COLOR_MS：400 -> 慢一点，200 -> 快一点。
 *
 * 3. 想让灯灭之后下次从红色重新开始，把 case KEY_1 里开灯那句改成：
 *        color = 0u;  RGB_Show(ColorTable[color]);
 *
 * 4. 想做呼吸灯 / 渐变色，可以把 GPIO 输出换成 TIM3 三路 PWM：
 *    PB5 = TIM3_CH2（需要 AFIO 部分重映射）、PB0 = TIM3_CH3、PB1 = TIM3_CH4。
 * ==================================================================== */
