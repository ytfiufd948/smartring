/*******************************************************************************
 * 文件名 ：zhongduan.c
 * 硬件   ：野火 指南者 STM32F103VET6（依据《野火_指南者原理图_2020-05-06.pdf》）
 * 工程   ：iSO-STM32（标准外设库 SPL）
 * 功能   ：按键走 EXTI 外部中断
 *           K1（PA0  -> EXTI0      ）：按一下 RGB 灯开始七色循环，再按一下熄灭
 *           K2（PC13 -> EXTI13     ）：按一下蜂鸣器常鸣，再按一下停止（原逻辑不变）
 *           换色在 SysTick 中断里每 500ms 走一步，主循环空转
 *
 * 原理图对应关系（对着图核过，别改错）：
 *   RGB 全彩灯 D3 共阳接 3V3，低电平点亮
 *       PB5 -- 470R -- R
 *       PB0 -- 330R -- G
 *       PB1 -- 100R -- B
 *   按键 KEY1/KEY2：4.7K 下拉 + 104 电容，按下接 3V3，所以是“按下为高电平”
 *       KEY1 -- PA0
 *       KEY2 -- PC13
 *   蜂鸣器：PA8 -- 1K -- Q1(S8550 PNP)，PA8 低电平 -> 三极管导通 -> 响
 *
 * 注意   ：1. 本文件带 main 函数，工程里不要再同时编译 k1k2.c（也是 main），
 *             否则报 “Symbol main multiply defined”。
 *           2. 中断里不要用 Delay 消抖：SysTick 优先级最低，等它会卡死。
 *             这里用 g_ms 时间窗过滤抖动。
 *           3. EXTI13 和 EXTI10~15 共用一个中断入口 EXTI15_10_IRQHandler，
 *             函数名写成 EXTI13_IRQHandler 是进不去的（启动文件里没这个名字）。
 *           4. 想确认中断有没有进来：在 EXTI0_IRQHandler 第一行加一句
 *                 RGB_Show(RGB_ALL_PIN);
 *             按 K1 灯全亮，说明中断没问题，再删掉这句。
 ******************************************************************************/

#include "stm32f10x.h"

/*====================== 一、硬件连接（按原理图） ============================*/
/* RGB 全彩灯：共阳，低电平点亮 */
#define RGB_PORT            GPIOB
#define RGB_R_PIN           GPIO_Pin_5          /* PB5 -> R（470R） */
#define RGB_G_PIN           GPIO_Pin_0          /* PB0 -> G（330R） */
#define RGB_B_PIN           GPIO_Pin_1          /* PB1 -> B（100R） */
#define RGB_ALL_PIN         (RGB_R_PIN | RGB_G_PIN | RGB_B_PIN)
#define RGB_ACTIVE_LOW      1                   /* 1：共阳，低电平点亮（这块板子就是） */

/* K1 / K2 */
#define KEY1_PORT           GPIOA
#define KEY1_PIN            GPIO_Pin_0
#define KEY1_PORTSOURCE     GPIO_PortSourceGPIOA
#define KEY1_PINSOURCE      GPIO_PinSource0
#define KEY1_LINE           EXTI_Line0
#define KEY1_IRQn           EXTI0_IRQn

#define KEY2_PORT           GPIOC
#define KEY2_PIN            GPIO_Pin_13
#define KEY2_PORTSOURCE     GPIO_PortSourceGPIOC
#define KEY2_PINSOURCE      GPIO_PinSource13
#define KEY2_LINE           EXTI_Line13
#define KEY2_IRQn           EXTI15_10_IRQn      /* 13 号线挂在 15~10 这组里 */

/* 按键有效电平：1 = 按下为高电平（本板：4.7K 下拉，按键接 3V3）
 *               0 = 按下为低电平（按键接 GND、上拉的板子改成 0） */
#define KEY_PRESS_LEVEL     1

/* 蜂鸣器：低电平响 */
#define BEEP_PORT           GPIOA
#define BEEP_PIN            GPIO_Pin_8
#define BEEP_ACTIVE_LOW     1

/* 时间参数 */
#define COLOR_MS            500u                /* 每个颜色停 500ms */
#define KEY_GAP_MS          50u                 /* 消抖时间窗 */

/*====================== 二、全局变量 ========================================*/
volatile uint32_t g_ms       = 0;               /* 毫秒计数，SysTick 里累加 */
volatile uint8_t  g_run      = 0;               /* 彩灯是否在循环 */
volatile uint8_t  g_color    = 0;               /* 当前颜色 0~6 */
volatile uint32_t g_color_ms = 0;               /* 上次换色时间 */
volatile uint8_t  g_beep_on  = 0;               /* 蜂鸣器状态 */

static volatile uint32_t s_key1_ms = 0;         /* K1 上次触发时间 */
static volatile uint32_t s_key2_ms = 0;         /* K2 上次触发时间 */

/* 七色表：红、绿、蓝、黄、青、紫、白（用通道掩码表示） */
static const uint16_t s_color_mask[7] =
{
    RGB_R_PIN,                                  /* 红 */
    RGB_G_PIN,                                  /* 绿 */
    RGB_B_PIN,                                  /* 蓝 */
    RGB_R_PIN | RGB_G_PIN,                      /* 黄 */
    RGB_G_PIN | RGB_B_PIN,                      /* 青 */
    RGB_R_PIN | RGB_B_PIN,                      /* 紫 */
    RGB_ALL_PIN                                 /* 白 */
};

/*====================== 三、外设控制函数 ====================================*/
/* 点亮 on_mask 里的通道，其余熄灭 */
static void RGB_Show(uint16_t on_mask)
{
    uint8_t r = ((on_mask & RGB_R_PIN) != 0) ? 1 : 0;
    uint8_t g = ((on_mask & RGB_G_PIN) != 0) ? 1 : 0;
    uint8_t b = ((on_mask & RGB_B_PIN) != 0) ? 1 : 0;

#if (RGB_ACTIVE_LOW == 1)
    r = (uint8_t)!r;
    g = (uint8_t)!g;
    b = (uint8_t)!b;
#endif

    if (r != 0) { GPIO_SetBits(RGB_PORT, RGB_R_PIN);   }
    else        { GPIO_ResetBits(RGB_PORT, RGB_R_PIN); }

    if (g != 0) { GPIO_SetBits(RGB_PORT, RGB_G_PIN);   }
    else        { GPIO_ResetBits(RGB_PORT, RGB_G_PIN); }

    if (b != 0) { GPIO_SetBits(RGB_PORT, RGB_B_PIN);   }
    else        { GPIO_ResetBits(RGB_PORT, RGB_B_PIN); }
}

/* 蜂鸣器：1 响，0 停（板子上是 PNP 驱动，低电平才响） */
static void Beep_Ctrl(uint8_t on)
{
    g_beep_on = on;

#if (BEEP_ACTIVE_LOW == 1)
    if (on != 0) { GPIO_ResetBits(BEEP_PORT, BEEP_PIN);   }
    else         { GPIO_SetBits(BEEP_PORT, BEEP_PIN);     }
#else
    if (on != 0) { GPIO_SetBits(BEEP_PORT, BEEP_PIN);     }
    else         { GPIO_ResetBits(BEEP_PORT, BEEP_PIN);   }
#endif
}

/*====================== 四、GPIO / EXTI 初始化 ==============================*/
static void GPIO_Config(void)
{
    GPIO_InitTypeDef gpio;

    /* 用 EXTI 必须打开 AFIO 时钟，漏了中断永远不触发，而且不报错 */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB |
                           RCC_APB2Periph_GPIOC | RCC_APB2Periph_AFIO, ENABLE);

    /* RGB：推挽输出，先输出高 = 共阳全灭 */
    GPIO_SetBits(RGB_PORT, RGB_ALL_PIN);
    gpio.GPIO_Pin   = RGB_ALL_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(RGB_PORT, &gpio);

    /* 蜂鸣器：推挽输出，上电关掉 */
    GPIO_SetBits(BEEP_PORT, BEEP_PIN);
    gpio.GPIO_Pin   = BEEP_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    GPIO_Init(BEEP_PORT, &gpio);

    /* 按键：本板按下为高电平，用下拉输入（外部还有 4.7K 下拉） */
    gpio.GPIO_Pin = KEY1_PIN;
#if (KEY_PRESS_LEVEL == 1)
    gpio.GPIO_Mode = GPIO_Mode_IPD;
#else
    gpio.GPIO_Mode = GPIO_Mode_IPU;
#endif
    GPIO_Init(KEY1_PORT, &gpio);

    gpio.GPIO_Pin = KEY2_PIN;
    GPIO_Init(KEY2_PORT, &gpio);
}

static void EXTI_Config(void)
{
    EXTI_InitTypeDef exti;
    NVIC_InitTypeDef nvic;

    /* 1. 把 EXTI 线映射到实际引脚（第 n 号引脚只能用第 n 号线） */
    GPIO_EXTILineConfig(KEY1_PORTSOURCE, KEY1_PINSOURCE);
    GPIO_EXTILineConfig(KEY2_PORTSOURCE, KEY2_PINSOURCE);

    /* 2. 按下为高电平 -> 上升沿；按下为低电平 -> 下降沿 */
    exti.EXTI_Mode    = EXTI_Mode_Interrupt;
    exti.EXTI_LineCmd = ENABLE;
#if (KEY_PRESS_LEVEL == 1)
    exti.EXTI_Trigger = EXTI_Trigger_Rising;
#else
    exti.EXTI_Trigger = EXTI_Trigger_Falling;
#endif

    exti.EXTI_Line = KEY1_LINE;
    EXTI_Init(&exti);

    exti.EXTI_Line = KEY2_LINE;
    EXTI_Init(&exti);

    /* 3. NVIC */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);

    nvic.NVIC_IRQChannel                   = KEY1_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = 1;
    nvic.NVIC_IRQChannelSubPriority        = 1;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic);

    nvic.NVIC_IRQChannel                   = KEY2_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = 1;
    nvic.NVIC_IRQChannelSubPriority        = 2;
    NVIC_Init(&nvic);
}

/*====================== 五、SysTick：1ms 时基 + 自动换色 ====================*/
void SysTick_Handler(void)
{
    g_ms++;

    if (g_run != 0)
    {
        if ((uint32_t)(g_ms - g_color_ms) >= COLOR_MS)
        {
            g_color_ms = g_ms;
            g_color++;
            if (g_color >= 7u)
            {
                g_color = 0u;
            }
            RGB_Show(s_color_mask[g_color]);
        }
    }
}

/*====================== 六、外部中断服务函数 ================================*/
/* K1 -> EXTI0：启动 / 停止七色循环 */
void EXTI0_IRQHandler(void)
{
    if (EXTI_GetITStatus(KEY1_LINE) != RESET)
    {
        EXTI_ClearITPendingBit(KEY1_LINE);              /* 先清标志，否则会反复进中断 */

        if ((uint32_t)(g_ms - s_key1_ms) > KEY_GAP_MS)  /* 时间窗消抖 */
        {
            s_key1_ms = g_ms;

            if (g_run == 0)                             /* 启动：从红色开始 */
            {
                g_run      = 1;
                g_color    = 0;
                g_color_ms = g_ms;
                RGB_Show(s_color_mask[0]);
            }
            else                                        /* 再按一下：全灭 */
            {
                g_run = 0;
                RGB_Show(0);
            }
        }
    }
}

/* K2 -> EXTI13（入口是 EXTI15_10）：蜂鸣器 响 / 停 */
void EXTI15_10_IRQHandler(void)
{
    if (EXTI_GetITStatus(KEY2_LINE) != RESET)
    {
        EXTI_ClearITPendingBit(KEY2_LINE);

        if ((uint32_t)(g_ms - s_key2_ms) > KEY_GAP_MS)
        {
            s_key2_ms = g_ms;
            Beep_Ctrl((uint8_t)!g_beep_on);
        }
    }
}

/*====================== 七、主函数 ==========================================*/
int main(void)
{
    SysTick_Config(SystemCoreClock / 1000);     /* 1ms 一次，换色和消抖都靠它 */
    GPIO_Config();
    EXTI_Config();

    RGB_Show(0);                                /* 上电全灭 */
    Beep_Ctrl(0);                               /* 上电蜂鸣器关 */

    while (1)
    {
        /* 按键在 EXTI 里处理，换色在 SysTick 里处理，这里空转 */
    }
}
