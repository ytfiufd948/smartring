/*******************************************************************************
 * @file    shizhong.c
 * @brief   SysTick 精准 500ms 节拍 + 串口字符命令控制 RGB 灯与蜂鸣器
 *
 * 硬件（依据《野火_指南者原理图_2020-05-06》）
 *   RGB 全彩灯 D3：公共端接 3V3，低电平点亮
 *        R -> PB5（470R）   G -> PB0（330R）   B -> PB1（100R）
 *   蜂鸣器：PA8 --R119(1K)--> Q4(S8050, NPN) 基极，集电极串蜂鸣器接 3V3
 *        PA8 输出高电平（或 2~4kHz 方波）-> 三极管导通 -> 蜂鸣器发声
 *        注意：板上 PA8 与蜂鸣器之间有跳线帽，必须插上才会响
 *   串口：CH340G 转 USB，PA9 = USART1_TX，PA10 = USART1_RX，115200 8-N-1
 *
 * 功能
 *   1. SysTick 每 500ms 中断一次（HCLK/8 分频，装载值精确，无累积误差）
 *   2. 每个节拍读取串口最近收到的一个字符（char 型变量 g_in_char）
 *        '1' -> RGB 灯亮          '2' -> RGB 灯灭
 *        '3' -> 蜂鸣器响          '4' -> 蜂鸣器停
 *        其他字符 -> 灯与蜂鸣器都不动作，保持原状态
 *
 * 使用：野火多功能调试助手 -> 串口助手 -> COM 口 -> 115200 8-N-1 ->
 *       打开串口 -> 在发送框输入 1/2/3/4 -> 发送（可勾选“发送新行”，程序会忽略回车换行）
 ******************************************************************************/

#include "stm32f10x.h"

/*=============================== 用户可调参数 ===============================*/
#define UART_BAUDRATE       115200u     /* 串口波特率，和调试助手保持一致        */
#define SYSTICK_PERIOD_MS   500u        /* SysTick 节拍周期：500ms               */
#define BEEP_PWM_MODE       1           /* 1 = 无源蜂鸣器(PWM 方波)；0 = 有源蜂鸣器(直流高电平) */
#define TONE_HZ             2700u       /* 无源蜂鸣器的驱动频率，2~4kHz 最响      */
#define DUTY_PERCENT        50u         /* PWM 占空比，50% 最响                  */

/*=============================== 引脚定义 ==================================*/
/* RGB 全彩灯：低电平点亮，三位任意一位拉低即对应颜色亮 */
#define RGB_PORT            GPIOB
#define RGB_PIN_R           GPIO_Pin_5
#define RGB_PIN_G           GPIO_Pin_0
#define RGB_PIN_B           GPIO_Pin_1
#define RGB_ALL_PIN         (RGB_PIN_R | RGB_PIN_G | RGB_PIN_B)

/* 蜂鸣器 */
#define BEEP_PORT           GPIOA
#define BEEP_PIN            GPIO_Pin_8

/*=============================== 全局变量 ==================================*/
/* 串口收到的数据只保留最后一个字符，类型为 char */
volatile char     g_in_char   = 0;
volatile uint8_t  g_in_ready  = 0;      /* 1 = 有新的字符待处理            */
volatile uint8_t  g_tick_500  = 0;      /* 1 = 500ms 节拍到                */
volatile uint32_t g_tick_cnt  = 0;      /* 开机以来经过的 500ms 节拍数      */

/*=============================== 串口发送 ==================================*/
static void UART1_SendByte(uint8_t data)
{
    while (USART_GetFlagStatus(USART1, USART_FLAG_TXE) == RESET)
    {
        /* 等发送寄存器空 */
    }
    USART_SendData(USART1, data);
}

static void UART1_SendString(const char *str)
{
    while (*str != '\0')
    {
        UART1_SendByte((uint8_t)(*str));
        str++;
    }
}

static void UART1_SendU32(uint32_t value)
{
    char    buf[11];
    uint8_t i = 0;

    if (value == 0u)
    {
        UART1_SendByte('0');
        return;
    }

    while (value != 0u)
    {
        buf[i] = (char)('0' + (value % 10u));
        value /= 10u;
        i++;
    }

    while (i != 0u)
    {
        i--;
        UART1_SendByte((uint8_t)buf[i]);
    }
}

/*=============================== RGB 灯 ====================================*/
static void RGB_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);

    GPIO_SetBits(RGB_PORT, RGB_ALL_PIN);            /* 先输出高电平 = 熄灭 */

    gpio.GPIO_Pin   = RGB_ALL_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(RGB_PORT, &gpio);
}

static void RGB_On(void)
{
    GPIO_ResetBits(RGB_PORT, RGB_ALL_PIN);          /* 三路全拉低 = 白光亮 */
}

static void RGB_Off(void)
{
    GPIO_SetBits(RGB_PORT, RGB_ALL_PIN);            /* 三路全拉高 = 熄灭   */
}

/*=============================== 蜂鸣器 ====================================*/
#if (BEEP_PWM_MODE)

/* 无源蜂鸣器：TIM1_CH1(PA8) 输出 2.7kHz 方波，靠 MOE 位开关输出 */
static void Beep_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_TIM1, ENABLE);

    /* PA8 -> 复用推挽输出 50MHz */
    gpio.GPIO_Pin   = BEEP_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(BEEP_PORT, &gpio);

    /* 时基：72MHz / 72 = 1MHz 计数时钟 */
    TIM1->PSC  = 72u - 1u;
    TIM1->ARR  = (1000000u / TONE_HZ) - 1u;
    TIM1->CCR1 = ((1000000u / TONE_HZ) * DUTY_PERCENT) / 100u;

    /* 通道1：PWM 模式1、预装载使能、高电平有效、打开输出 */
    TIM1->CCMR1 &= ~(TIM_CCMR1_OC1M | TIM_CCMR1_CC1S);
    TIM1->CCMR1 |=  TIM_CCMR1_OC1M_2 | TIM_CCMR1_OC1M_1 | TIM_CCMR1_OC1PE;
    TIM1->CCER  &= ~(TIM_CCER_CC1P | TIM_CCER_CC1NP);
    TIM1->CCER  |=  TIM_CCER_CC1E;

    /* 高级定时器必须置 MOE 主输出使能，PWM 才会送到引脚 */
    TIM1->BDTR |= TIM_BDTR_MOE;

    TIM1->CR1  |= TIM_CR1_ARPE;
    TIM1->EGR   = TIM_EGR_UG;                       /* 让 PSC/ARR 立刻生效 */
    TIM1->SR   &= ~TIM_SR_UIF;
    TIM1->CR1  |= TIM_CR1_CEN;

    TIM1->BDTR &= ~TIM_BDTR_MOE;                    /* 初始关输出 = 不响 */
}

static void Beep_On(void)  { TIM1->BDTR |=  TIM_BDTR_MOE; }
static void Beep_Off(void) { TIM1->BDTR &= ~TIM_BDTR_MOE; }

#else

/* 有源蜂鸣器：PA8 当普通 IO，拉高即响 */
static void Beep_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);

    GPIO_ResetBits(BEEP_PORT, BEEP_PIN);            /* 初始不响 */

    gpio.GPIO_Pin   = BEEP_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(BEEP_PORT, &gpio);
}

static void Beep_On(void)  { GPIO_SetBits(BEEP_PORT, BEEP_PIN); }
static void Beep_Off(void) { GPIO_ResetBits(BEEP_PORT, BEEP_PIN); }

#endif

/*=============================== 串口1 初始化 ==============================*/
static void USART1_Init(void)
{
    GPIO_InitTypeDef  gpio;
    USART_InitTypeDef usart;
    NVIC_InitTypeDef  nvic;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_USART1 |
                           RCC_APB2Periph_AFIO, ENABLE);

    /* PA9  USART1_TX  复用推挽 */
    gpio.GPIO_Pin   = GPIO_Pin_9;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio);

    /* PA10 USART1_RX  上拉输入 */
    gpio.GPIO_Pin   = GPIO_Pin_10;
    gpio.GPIO_Mode  = GPIO_Mode_IPU;
    GPIO_Init(GPIOA, &gpio);

    usart.USART_BaudRate            = UART_BAUDRATE;
    usart.USART_WordLength          = USART_WordLength_8b;
    usart.USART_StopBits            = USART_StopBits_1;
    usart.USART_Parity              = USART_Parity_No;
    usart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart.USART_Mode                = USART_Mode_Rx | USART_Mode_Tx;
    USART_Init(USART1, &usart);

    USART_ITConfig(USART1, USART_IT_RXNE, ENABLE);

    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);

    nvic.NVIC_IRQChannel                   = USART1_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = 1;
    nvic.NVIC_IRQChannelSubPriority        = 1;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic);

    USART_Cmd(USART1, ENABLE);
}

/*=============================== SysTick 500ms =============================*/
/**
 * @brief  SysTick 精准 500ms 中断
 * @note   时钟源选 HCLK/8 = 9MHz（不用 HCLK 是因为 72MHz × 0.5s = 3600 万，
 *         超过 24 位重装寄存器的上限 1677 万；9MHz × 0.5s = 450 万，一次装完，
 *         每 500ms 恰好中断一次，没有分频累积误差）
 */
static void SysTick_500ms_Init(void)
{
    uint32_t reload = (SystemCoreClock / 8u / 1000u) * SYSTICK_PERIOD_MS;  /* 9000 × 500 */

    SysTick->LOAD = reload - 1u;              /* 4,500,000 - 1                    */
    SysTick->VAL  = 0u;
    SysTick->CTRL = SysTick_CTRL_TICKINT_Msk  /* 计数到 0 产生中断（CLKSOURCE = 0，HCLK/8） */
                  | SysTick_CTRL_ENABLE_Msk;  /* 启动计数                          */
}

/*=============================== 中断服务函数 ===============================*/
void SysTick_Handler(void)
{
    g_tick_cnt++;
    g_tick_500 = 1;
}

void USART1_IRQHandler(void)
{
    if (USART_GetITStatus(USART1, USART_IT_RXNE) != RESET)
    {
        g_in_char  = (char)USART_ReceiveData(USART1);   /* 只保留最后一字符 */
        g_in_ready = 1;
    }
    else
    {
        /* 溢出等异常：读一次 SR 和 DR 清标志 */
        (void)USART1->SR;
        (void)USART1->DR;
    }
}

/*=============================== 命令处理 ==================================*/
static void Command_Run(char cmd)
{
    UART1_SendString("[t=");
    UART1_SendU32(g_tick_cnt / (1000u / SYSTICK_PERIOD_MS));   /* 已运行秒数 */
    UART1_SendString("s] cmd='");
    if ((cmd >= 0x20) && (cmd <= 0x7E))
    {
        UART1_SendByte((uint8_t)cmd);
    }
    else
    {
        UART1_SendByte('.');
    }
    UART1_SendString("' -> ");

    switch (cmd)
    {
        case '1':
            RGB_On();
            UART1_SendString("RGB ON\r\n");
            break;

        case '2':
            RGB_Off();
            UART1_SendString("RGB OFF\r\n");
            break;

        case '3':
            Beep_On();
            UART1_SendString("BEEP ON\r\n");
            break;

        case '4':
            Beep_Off();
            UART1_SendString("BEEP OFF\r\n");
            break;

        case '\r':
        case '\n':
            UART1_SendString("ignored (CR/LF)\r\n");
            break;

        default:
            UART1_SendString("invalid, nothing changed\r\n");
            break;
    }
}

/*=============================== 主函数 ====================================*/
int main(void)
{
    char cmd;

    RGB_Init();             /* RGB 灯：PB5/PB0/PB1，低电平点亮 */
    Beep_Init();            /* 蜂鸣器：PA8                     */
    USART1_Init();          /* 串口1：115200 8-N-1            */
    SysTick_500ms_Init();   /* 精准 500ms 节拍                 */

    UART1_SendString("\r\n[Ready] SysTick 500ms, UART1 115200 8-N-1\r\n");
    UART1_SendString("[CMD  ] 1=RGB ON  2=RGB OFF  3=BEEP ON  4=BEEP OFF\r\n");
    UART1_SendString("[NOTE ] other keys do nothing\r\n");

    while (1)
    {
        if (g_tick_500 != 0u)               /* 每个 500ms 节拍处理一次输入 */
        {
            g_tick_500 = 0u;

            if (g_in_ready != 0u)
            {
                g_in_ready = 0u;
                cmd = g_in_char;            /* char 型输入                  */
                Command_Run(cmd);
            }
        }
    }
}
