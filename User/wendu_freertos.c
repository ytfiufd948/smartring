/**
 * @file    wendu_freertos.c
 * @brief   STM32F103VET6 (Wildfire Guide) FreeRTOS V9.0.0 application:
 *          DHT11 temperature/humidity display, RGB LED blinking,
 *          buzzer chirp and USART1 output for Wildfire/FireTools.
 *
 * Hardware (unchanged from wendu.c):
 *   DHT11 socket U16: VCC=3V3, DATA=PE6 (10K pull-up), NC, GND
 *   RGB LED D3 (common anode, active low):
 *       R=PB5, G=PB0, B=PB1
 *   Buzzer BEEP1: PA8 -> R19 1K -> Q4 NPN; TIM1_CH1 PWM 2.7 kHz (passive type)
 *   USART1: PA9=TX, PA10=RX, 115200 8-N-1
 *
 * FreeRTOS tasks:
 *   vBuzzerTask (prio 4): waits for a DHT11-cycle notification, then beeps 120 ms.
 *   vDHT11Task  (prio 3): reads DHT11 every 2 s, prints result on USART1,
 *                         notifies vBuzzerTask at the start of each cycle.
 *   vRgbTask    (prio 2): advances RGB through R/G/B/Y/C/M/W/OFF every 250 ms.
 */

#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "task.h"

/*=============================== User configuration ========================*/
#define UART_BAUDRATE        115200u
#define READ_PERIOD_MS       2000u
#define RGB_PERIOD_MS        250u
#define BEEP_ON_MS           120u
#define BEEP_TONE_HZ         2700u
#define DHT11_START_LOW_MS   20u
#define CYCLES_PER_US        72u       /* SystemCoreClock = 72 MHz */

#define TASK_PRIO_BUZZER     4u
#define TASK_PRIO_DHT11      3u
#define TASK_PRIO_RGB        2u
#define STACK_BUZZER         128u
#define STACK_DHT11          256u
#define STACK_RGB            128u

/*=============================== Pin definitions ===========================*/
#define DHT11_PORT           GPIOE
#define DHT11_PIN            GPIO_Pin_6

#define RGB_PORT_GPIO        GPIOB
#define RGB_ALL_PINS         (GPIO_Pin_5 | GPIO_Pin_0 | GPIO_Pin_1)
/* Color bits: bit2=R(PB5), bit1=G(PB0), bit0=B(PB1) */
#define RGB_RED_BIT          0x04u
#define RGB_GREEN_BIT        0x02u
#define RGB_BLUE_BIT         0x01u

/*=============================== DWT cycle counter =========================*/
/* Old CMSIS header in this project does not define the DWT struct. */
#define DEMCR_REG            (*(volatile uint32_t *)0xE000EDFCu)
#define DWT_CTRL_REG         (*(volatile uint32_t *)0xE0001000u)
#define DWT_CYCCNT_REG       (*(volatile uint32_t *)0xE0001004u)
#define DEMCR_TRCENA         (1uL << 24)
#define DWT_CYCCNTENA        (1uL << 0)

/*=============================== Global variables ==========================*/
static TaskHandle_t xBuzzerTaskHandle = NULL;

/* R, G, B, yellow, cyan, magenta, white, off */
static const uint8_t g_rgb_sequence[8] =
{
    0x04u, 0x02u, 0x01u, 0x06u,
    0x03u, 0x05u, 0x07u, 0x00u
};

/*=============================== Microsecond delay =========================*/
static void Delay_us(uint32_t us)
{
    uint32_t start;
    uint32_t ticks;

    start = DWT_CYCCNT_REG;
    ticks = us * CYCLES_PER_US;
    while ((uint32_t)(DWT_CYCCNT_REG - start) < ticks)
    {
        /* Busy wait on DWT cycle counter */
    }
}

static void Delay_ms(uint32_t ms)
{
    while (ms != 0u)
    {
        Delay_us(1000u);
        ms--;
    }
}

static void DWT_Init(void)
{
    DEMCR_REG |= DEMCR_TRCENA;
    DWT_CYCCNT_REG = 0u;
    DWT_CTRL_REG |= DWT_CYCCNTENA;
}

/*=============================== USART1 ====================================*/
static void UART1_SendByte(uint8_t data)
{
    while (USART_GetFlagStatus(USART1, USART_FLAG_TXE) == RESET)
    {
        /* Wait for transmit data register empty */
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

static void UART1_SendUInt(uint32_t value)
{
    char    buf[10];
    uint8_t i = 0u;

    if (value == 0u)
    {
        UART1_SendByte((uint8_t)'0');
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

static void UART1_SendInt(int16_t value)
{
    if (value < 0)
    {
        UART1_SendByte((uint8_t)'-');
        UART1_SendUInt((uint32_t)(-(int32_t)value));
    }
    else
    {
        UART1_SendUInt((uint32_t)value);
    }
}

static void UART1_Init(void)
{
    GPIO_InitTypeDef  gpio;
    USART_InitTypeDef usart;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_USART1, ENABLE);

    /* PA9: USART1_TX, alternate-function push-pull */
    gpio.GPIO_Pin   = GPIO_Pin_9;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio);

    /* PA10: USART1_RX, input pull-up */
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
    USART_Cmd(USART1, ENABLE);
}

/*=============================== RGB LED ===================================*/
static void RGB_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);

    /* Common anode: high level = all off */
    GPIO_SetBits(RGB_PORT_GPIO, RGB_ALL_PINS);

    gpio.GPIO_Pin   = RGB_ALL_PINS;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(RGB_PORT_GPIO, &gpio);
}

static void RGB_SetColor(uint8_t color_bits)
{
    uint16_t on_mask  = 0u;
    uint16_t off_mask = 0u;

    if ((color_bits & RGB_RED_BIT) != 0u)
    {
        on_mask |= GPIO_Pin_5;
    }
    if ((color_bits & RGB_GREEN_BIT) != 0u)
    {
        on_mask |= GPIO_Pin_0;
    }
    if ((color_bits & RGB_BLUE_BIT) != 0u)
    {
        on_mask |= GPIO_Pin_1;
    }

    off_mask = (uint16_t)(RGB_ALL_PINS & (uint16_t)(~on_mask));

    /* Low 16 bits set pins high (off); high 16 bits reset pins low (on). */
    RGB_PORT_GPIO->BSRR = (uint32_t)off_mask | ((uint32_t)on_mask << 16);
}

/*=============================== Buzzer (TIM1_CH1 PWM) =====================*/
#define BEEP_PRESCALER       (72u - 1u)
#define BEEP_PERIOD          ((1000000u / BEEP_TONE_HZ) - 1u)
#define BEEP_PULSE           (((1000000u / BEEP_TONE_HZ) * 50u) / 100u)

static void Buzzer_Init(void)
{
    GPIO_InitTypeDef        gpio;
    TIM_TimeBaseInitTypeDef tim_base;
    TIM_OCInitTypeDef       tim_oc;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_TIM1, ENABLE);

    /* PA8: TIM1_CH1 alternate-function push-pull */
    gpio.GPIO_Pin   = GPIO_Pin_8;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio);

    /* 72 MHz / 72 = 1 MHz timer clock; 1 MHz / 2700 = 370 counts */
    TIM_TimeBaseStructInit(&tim_base);
    tim_base.TIM_Prescaler         = (uint16_t)BEEP_PRESCALER;
    tim_base.TIM_Period            = (uint16_t)BEEP_PERIOD;
    tim_base.TIM_ClockDivision     = TIM_CKD_DIV1;
    tim_base.TIM_CounterMode       = TIM_CounterMode_Up;
    tim_base.TIM_RepetitionCounter = 0u;
    TIM_TimeBaseInit(TIM1, &tim_base);

    TIM_OCStructInit(&tim_oc);
    tim_oc.TIM_OCMode      = TIM_OCMode_PWM1;
    tim_oc.TIM_OutputState = TIM_OutputState_Enable;
    tim_oc.TIM_Pulse       = (uint16_t)BEEP_PULSE;
    tim_oc.TIM_OCPolarity  = TIM_OCPolarity_High;
    TIM_OC1Init(TIM1, &tim_oc);
    TIM_OC1PreloadConfig(TIM1, TIM_OCPreload_Enable);
    TIM_ARRPreloadConfig(TIM1, ENABLE);
    TIM_Cmd(TIM1, ENABLE);

    /* Advanced timer main output stays disabled until a beep is requested. */
    TIM_CtrlPWMOutputs(TIM1, DISABLE);
}

static void Buzzer_On(void)
{
    TIM_CtrlPWMOutputs(TIM1, ENABLE);
}

static void Buzzer_Off(void)
{
    TIM_CtrlPWMOutputs(TIM1, DISABLE);
}

/*=============================== DHT11 =====================================*/
static uint8_t DHT11_ReadPin(void)
{
    return ((DHT11_PORT->IDR & DHT11_PIN) != 0u) ? 1u : 0u;
}

static void DHT11_SetOutput(void)
{
    GPIO_InitTypeDef gpio;

    gpio.GPIO_Pin   = DHT11_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(DHT11_PORT, &gpio);
}

static void DHT11_SetInput(void)
{
    GPIO_InitTypeDef gpio;

    gpio.GPIO_Pin  = DHT11_PIN;
    gpio.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(DHT11_PORT, &gpio);
}

static void DHT11_Init(void)
{
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOE, ENABLE);

    GPIO_SetBits(DHT11_PORT, DHT11_PIN);
    DHT11_SetInput();
}

/**
 * @brief Wait until DHT11 data line reaches the requested level.
 * @retval 1 = reached, 0 = timeout
 */
static uint8_t DHT11_WaitLevel(uint8_t level, uint16_t timeout_us)
{
    uint32_t start;
    uint32_t limit;

    start = DWT_CYCCNT_REG;
    limit = (uint32_t)timeout_us * CYCLES_PER_US;

    while (DHT11_ReadPin() != level)
    {
        if ((uint32_t)(DWT_CYCCNT_REG - start) >= limit)
        {
            return 0u;
        }
    }
    return 1u;
}

/**
 * @brief Read DHT11 once.
 * @param humi  humidity in %RH (integer)
 * @param temp  temperature in degrees C (integer, signed)
 * @retval 1 = success and checksum valid, 0 = timeout/checksum error
 */
static uint8_t DHT11_Read(uint8_t *humi, int16_t *temp)
{
    uint8_t  data[5] = {0u, 0u, 0u, 0u, 0u};
    uint8_t  i;
    uint8_t  j;
    uint8_t  value;
    uint8_t  checksum;
    uint32_t high_start;
    uint32_t high_cycles;
    uint32_t high_threshold;

    /* Start signal: hold bus low for 20 ms (datasheet 18~30 ms). */
    DHT11_SetOutput();
    GPIO_ResetBits(DHT11_PORT, DHT11_PIN);
    Delay_ms(DHT11_START_LOW_MS);

    /* Release bus to input pull-up; sensor answers low 83 us, high 87 us. */
    DHT11_SetInput();

    if (DHT11_WaitLevel(0u, 120u) == 0u)
    {
        return 0u;                                  /* no sensor response */
    }
    if (DHT11_WaitLevel(1u, 120u) == 0u)
    {
        return 0u;
    }
    if (DHT11_WaitLevel(0u, 120u) == 0u)
    {
        return 0u;
    }

    /* Read 40 bits, MSB first: each bit has ~54 us low then high pulse.
     * High 23~27 us = 0, high 68~74 us = 1.  Threshold is 50 us. */
    high_threshold = 50u * CYCLES_PER_US;

    for (i = 0u; i < 5u; i++)
    {
        value = 0u;
        for (j = 0u; j < 8u; j++)
        {
            if (DHT11_WaitLevel(1u, 100u) == 0u)
            {
                return 0u;
            }

            high_start = DWT_CYCCNT_REG;
            if (DHT11_WaitLevel(0u, 100u) == 0u)
            {
                return 0u;
            }
            high_cycles = (uint32_t)(DWT_CYCCNT_REG - high_start);

            value <<= 1;
            if (high_cycles >= high_threshold)
            {
                value |= 0x01u;
            }
        }
        data[i] = value;
    }

    checksum = (uint8_t)(data[0] + data[1] + data[2] + data[3]);
    if (checksum != data[4])
    {
        return 0u;
    }

    /* DHT11 integer part; bit7 of data[3] is the negative-temperature sign. */
    *humi = data[0];
    if ((data[3] & 0x80u) != 0u)
    {
        *temp = (int16_t)(-(int16_t)data[2]);
    }
    else
    {
        *temp = (int16_t)data[2];
    }

    /* Basic range sanity check (datasheet 5~95 %RH, -20~60 C). */
    if ((*humi > 100u) || (*temp < -40) || (*temp > 80))
    {
        return 0u;
    }

    return 1u;
}

/*=============================== FreeRTOS tasks ============================*/
static void vBuzzerTask(void *pvParameters)
{
    (void)pvParameters;

    for (;;)
    {
        /* Wait until the DHT11 task starts a new measurement cycle. */
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        Buzzer_On();
        vTaskDelay(pdMS_TO_TICKS(BEEP_ON_MS));
        Buzzer_Off();
    }
}

static void vDHT11Task(void *pvParameters)
{
    uint8_t humi;
    int16_t temp;
    uint8_t ok;

    (void)pvParameters;

    /* DHT11 needs at least 2 s after power-up before the first read. */
    vTaskDelay(pdMS_TO_TICKS(READ_PERIOD_MS));

    for (;;)
    {
        /* Ask the higher-priority buzzer task to chirp now. */
        (void)xTaskNotifyGive(xBuzzerTaskHandle);

        ok = DHT11_Read(&humi, &temp);

        if (ok != 0u)
        {
            UART1_SendString("Temp: ");
            UART1_SendInt(temp);
            UART1_SendString(" C, Humi: ");
            UART1_SendUInt((uint32_t)humi);
            UART1_SendString(" %RH\r\n");
        }
        else
        {
            UART1_SendString("[DHT11] read failed, check sensor on U16 / PE6\r\n");
        }

        /* 2 s after the end of this communication (datasheet minimum 2 s). */
        vTaskDelay(pdMS_TO_TICKS(READ_PERIOD_MS));
    }
}

static void vRgbTask(void *pvParameters)
{
    uint8_t    rgb_index = 0u;
    TickType_t last_wake;

    (void)pvParameters;

    last_wake = xTaskGetTickCount();

    for (;;)
    {
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(RGB_PERIOD_MS));

        rgb_index++;
        if (rgb_index >= 8u)
        {
            rgb_index = 0u;
        }
        RGB_SetColor(g_rgb_sequence[rgb_index]);
    }
}

/*=============================== Main ======================================*/
int main(void)
{
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);

    DWT_Init();
    RGB_Init();
    Buzzer_Init();
    DHT11_Init();
    UART1_Init();

    UART1_SendString("\r\n[wendu] STM32F103 DHT11 monitor ready\r\n");
    UART1_SendString("[Pins ] DHT11=PE6 RGB=PB5/PB0/PB1 BEEP=PA8 UART1=115200 8-N-1\r\n");

    RGB_SetColor(g_rgb_sequence[0]);

    /* Create the buzzer task first so its handle is valid for DHT11 notify. */
    if (xTaskCreate(vBuzzerTask, "BEEP", STACK_BUZZER, NULL,
                    TASK_PRIO_BUZZER, &xBuzzerTaskHandle) != pdPASS)
    {
        UART1_SendString("[RTOS ] create BEEP task failed\r\n");
        for (;;) { }
    }

    if (xTaskCreate(vDHT11Task, "DHT11", STACK_DHT11, NULL,
                    TASK_PRIO_DHT11, NULL) != pdPASS)
    {
        UART1_SendString("[RTOS ] create DHT11 task failed\r\n");
        for (;;) { }
    }

    if (xTaskCreate(vRgbTask, "RGB", STACK_RGB, NULL,
                    TASK_PRIO_RGB, NULL) != pdPASS)
    {
        UART1_SendString("[RTOS ] create RGB task failed\r\n");
        for (;;) { }
    }

    vTaskStartScheduler();

    /* Only reached if scheduler start failed (normally heap exhausted). */
    for (;;) { }
}
