/*******************************************************************************
 * @file    uart_file_rx.c
 * @brief   野火指南者 STM32F103VET6：用 USART1 接收"野火多功能调试助手"发来的文件，
 *          只保存最后收到的一位（char 型变量 last_char），其余字节全部丢弃
 * @note    硬件：板载 CH340G USB 转串口接 USART1，PA9 = TX，PA10 = RX
 *          串口：115200，8 位数据，无校验，1 位停止位，无硬件流控
 *
 * 使用流程
 *   1. 野火多功能调试助手 → 串口选择 CH340 对应的 COM 口 → 115200 / 8 / 无校验 / 1
 *      → 打开串口；
 *   2. 点"发送文件"，选择任意文件（txt、图片、hex 都行）发送；
 *   3. 每收完一包（总线空闲），板子把"本包字节数 + 总字节数 + 最后一位"回显到
 *      接收窗口，同时 RGB 灯闪一下，肉眼就能确认收到没有。
 *
 * 实现要点
 *   - RXNE 中断里每来一个字节就覆盖一次 last_char：不管文件多大，RAM 里永远
 *     只留最后一位，完全符合"只接收最后一位"的要求；
 *   - IDLE 总线空闲中断用来判断"这一包发完了"，主循环据此回显，不打断接收；
 *   - 不用 DMA、不用大缓冲区，代码量小，适合作为串口接收文件的入门模板。
 ******************************************************************************/

#include "stm32f10x.h"

/*=============================== 用户配置 ==================================*/
#define UART_BAUDRATE       115200u                     /* 必须和调试助手一致 */

/* 板载 RGB 全彩灯 D3，低电平点亮：R -> PB5，G -> PB0，B -> PB1 */
#define LED_PORT            GPIOB
#define LED_ALL_PIN         (GPIO_Pin_5 | GPIO_Pin_0 | GPIO_Pin_1)

/*=============================== 全局变量 ==================================*/
volatile char     last_char  = 0;       /* 只保存最后收到的一位（char 型） */
volatile uint32_t rx_frame   = 0;       /* 本包收到的字节数               */
volatile uint32_t rx_total   = 0;       /* 上电以来收到的总字节数         */
volatile uint8_t  rx_done    = 0;       /* 1：一包接收完成，等主循环处理  */

/*=============================== 串口发送 ==================================*/
/* 发送一个字节：等发送寄存器空再写 DR */
static void UART1_SendByte(uint8_t data)
{
    while (USART_GetFlagStatus(USART1, USART_FLAG_TXE) == RESET)
    {
        /* 等待 TXE 置位 */
    }
    USART_SendData(USART1, data);
}

/* 发送字符串（只发 ASCII，避免中文乱码） */
static void UART1_SendString(const char *str)
{
    while (*str != '\0')
    {
        UART1_SendByte((uint8_t)(*str));
        str++;
    }
}

/* 发送无符号十进制数 */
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

/* 发送一个字节的十六进制（两位大写） */
static void UART1_SendHex8(uint8_t value)
{
    const char hex[] = "0123456789ABCDEF";

    UART1_SendByte((uint8_t)hex[(value >> 4) & 0x0Fu]);
    UART1_SendByte((uint8_t)hex[value & 0x0Fu]);
}

/*=============================== 延时 ======================================*/
/* SysTick 轮询延时，72MHz 下 1ms = 72000 个时钟 */
static void Delay_ms(uint32_t ms)
{
    SysTick->LOAD = 72000u - 1u;
    SysTick->VAL  = 0u;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;

    while (ms != 0u)
    {
        while ((SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) == 0u)
        {
            /* 等 1ms 计数到 0 */
        }
        ms--;
    }

    SysTick->CTRL = 0u;
    SysTick->VAL  = 0u;
}

/*=============================== LED =======================================*/
static void LED_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);

    GPIO_SetBits(LED_PORT, LED_ALL_PIN);            /* 先输出高电平 = 全灭 */

    gpio.GPIO_Pin   = LED_ALL_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(LED_PORT, &gpio);
}

static void LED_On(void)
{
    GPIO_ResetBits(LED_PORT, LED_ALL_PIN);          /* 低电平点亮 */
}

static void LED_Off(void)
{
    GPIO_SetBits(LED_PORT, LED_ALL_PIN);            /* 高电平熄灭 */
}

/*=============================== 串口初始化 ================================*/
static void USART1_Config(void)
{
    GPIO_InitTypeDef  gpio;
    USART_InitTypeDef usart;
    NVIC_InitTypeDef  nvic;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_USART1 |
                           RCC_APB2Periph_AFIO, ENABLE);

    /* PA9  USART1_TX  复用推挽输出 */
    gpio.GPIO_Pin   = GPIO_Pin_9;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio);

    /* PA10 USART1_RX  上拉输入（接 CH340 的 TXD） */
    gpio.GPIO_Pin   = GPIO_Pin_10;
    gpio.GPIO_Mode  = GPIO_Mode_IPU;
    GPIO_Init(GPIOA, &gpio);

    /* 115200 8-N-1，收发都开 */
    usart.USART_BaudRate            = UART_BAUDRATE;
    usart.USART_WordLength          = USART_WordLength_8b;
    usart.USART_StopBits            = USART_StopBits_1;
    usart.USART_Parity              = USART_Parity_No;
    usart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart.USART_Mode                = USART_Mode_Rx | USART_Mode_Tx;
    USART_Init(USART1, &usart);

    /* 接收非空中断 + 总线空闲中断 */
    USART_ITConfig(USART1, USART_IT_RXNE, ENABLE);
    USART_ITConfig(USART1, USART_IT_IDLE, ENABLE);

    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);

    nvic.NVIC_IRQChannel                   = USART1_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = 1;
    nvic.NVIC_IRQChannelSubPriority        = 1;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic);

    USART_Cmd(USART1, ENABLE);
}

/*=============================== 接收中断 ==================================*/
/* 每收到一个字节就覆盖 last_char，所以中断服务函数里只有"最后一位" */
void USART1_IRQHandler(void)
{
    /* 1. 收到一个字节 */
    if (USART_GetITStatus(USART1, USART_IT_RXNE) != RESET)
    {
        last_char = (char)USART_ReceiveData(USART1);   /* 读 DR 同时清 RXNE */
        rx_frame++;
        rx_total++;
    }

    /* 2. 一包发完（线路空闲）：先读 SR 再读 DR 才能清 IDLE 标志 */
    if (USART_GetITStatus(USART1, USART_IT_IDLE) != RESET)
    {
        (void)USART1->SR;
        (void)USART1->DR;
        rx_done = 1;                                   /* 通知主循环 */
    }
}

/*=============================== 主函数 ====================================*/
int main(void)
{
    LED_Init();
    USART1_Config();

    UART1_SendString("\r\n[Ready] STM32F103 USART1 file receiver, 115200 8-N-1\r\n");
    UART1_SendString("[Mode ] Keep only the LAST byte of each file (char).\r\n");
    UART1_SendString("[Use  ] FireTools: Send File -> watch this window.\r\n");

    while (1)
    {
        if (rx_done != 0u)
        {
            uint32_t bytes;
            uint32_t total;
            uint8_t  last;
            char     ch;

            rx_done  = 0u;
            bytes    = rx_frame;        /* 本包字节数 */
            total    = rx_total;        /* 累计字节数 */
            rx_frame = 0u;
            ch       = last_char;       /* 最后一位 */
            last     = (uint8_t)ch;

            UART1_SendString("\r\n[RX OK] frame=");
            UART1_SendU32(bytes);
            UART1_SendString(" bytes, total=");
            UART1_SendU32(total);
            UART1_SendString(", last=0x");
            UART1_SendHex8(last);
            UART1_SendString(" '");
            if ((last >= 0x20u) && (last <= 0x7Eu))
            {
                UART1_SendByte(last);   /* 可打印字符原样显示 */
            }
            else
            {
                UART1_SendByte('.');    /* 换行、回车等不可打印字符用 . 代替 */
            }
            UART1_SendString("'\r\n");

            LED_On();                   /* 收到一包，灯闪一下 */
            Delay_ms(60u);
            LED_Off();
        }
    }
}

/*=============================================================================
 * 使用步骤
 *   1. Keil 打开 Project\RVMDK（uv4）\野火.uvprojx，Rebuild 生成 野火.hex；
 *   2. USB 线插板子的"USB转串口"口，装好 CH340 驱动，记住串口号（如 COM3）；
 *   3. 野火多功能调试助手：端口选 COM3，波特率 115200，校验 None，数据 8，停止 1，
 *      点"打开串口"；
 *   4. 点"发送文件"，选文件后发送；
 *   5. 接收窗口打印 [RX OK] frame=N bytes, total=N, last=0x41 'A'，
 *      其中 0x41 就是文件的最后一个字节，存在 last_char 里。
 *
 * 常见问题
 *   - 一个字都收不到：先查 PA9/PA10 是否接反（PA9 接 CH340 的 RXD，PA10 接 TXD），
 *     再确认调试助手和代码的波特率都是 115200；
 *   - 收到一包但灯不亮：检查 D3 附近的 RGB（PB5/PB0/PB1）是否被其他例程占用；
 *   - 想要整份文件：把 last_char 换成一个足够大的数组按 rx_frame 下标存即可，
 *     注意 RAM 只有 64KB（STM32F103VE）。
 *===========================================================================*/
