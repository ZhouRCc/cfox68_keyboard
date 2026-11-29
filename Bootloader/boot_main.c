#include "main.h"
#include "bsp/usb_dfu.h"
#include "dfu_flash.h"
#include "usb_dfu_device.h"
#include <stdbool.h>

extern PCD_HandleTypeDef hpcd_USB_OTG_FS;

void SysTick_Handler(void)
{
    HAL_IncTick();
}

void OTG_FS_IRQHandler(void)
{
    HAL_PCD_IRQHandler(&hpcd_USB_OTG_FS);
}

/**
 * \brief 硬件刚复位时进入键盘固件，应用使用自己的中断向量表和栈。
 */
static void __attribute__((naked, noreturn)) Boot_Jump(uint32_t stack __attribute__((unused)),
                                                       uint32_t reset __attribute__((unused)))
{
    __asm volatile ("msr msp, r0\n"
                    "bx r1\n");
}

static void Boot_StartApp(void)
{
    const uint32_t *vector = (const uint32_t *)DFU_APP_START;
    SCB->VTOR = DFU_APP_START;
    __DSB();
    __ISB();
    Boot_Jump(vector[0], vector[1]);
}

void SystemClock_Config(void)
{
    // 8 MHz 外部晶振，CPU 96 MHz，USB 48 MHz。
    RCC_OscInitTypeDef osc = {
        .OscillatorType = RCC_OSCILLATORTYPE_HSE,
        .HSEState = RCC_HSE_ON,
        .PLL = {
            .PLLState = RCC_PLL_ON,
            .PLLSource = RCC_PLLSOURCE_HSE,
            .PLLM = 4,
            .PLLN = 192,
            .PLLP = RCC_PLLP_DIV4,
            .PLLQ = 8,
            .PLLR = 2,
        },
    };
    RCC_ClkInitTypeDef clock = {
        .ClockType = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK |
                     RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2,
        .SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK,
        .AHBCLKDivider = RCC_SYSCLK_DIV1,
        .APB1CLKDivider = RCC_HCLK_DIV4,
        .APB2CLKDivider = RCC_HCLK_DIV2,
    };
    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);
    if (HAL_RCC_OscConfig(&osc) != HAL_OK ||
        HAL_RCC_ClockConfig(&clock, FLASH_LATENCY_3) != HAL_OK)
        Error_Handler();
}

static void Boot_EscInit(void)
{
    // Esc 位于矩阵的 ROW0 / COL0。升级模式只扫描这个交点。
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    GPIO_InitTypeDef gpio = {
        .Pin = ROW0_Pin,
        .Mode = GPIO_MODE_INPUT,
        .Pull = GPIO_PULLDOWN,
    };
    HAL_GPIO_Init(ROW0_GPIO_Port, &gpio);
    gpio.Pin = COL0_Pin;
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    HAL_GPIO_Init(COL0_GPIO_Port, &gpio);
    HAL_GPIO_WritePin(COL0_GPIO_Port, COL0_Pin, GPIO_PIN_SET);
}

int main(void)
{
    if (!USB_DFU_TakeRequest() && DFU_FlashAppValid())
        Boot_StartApp();

    HAL_Init();
    SystemClock_Config();
    Boot_EscInit();
    HAL_Delay(40);  // 留给电脑时间移除原来的 HID 设备
    DFU_USB_Start();

    uint32_t last_change = HAL_GetTick();
    GPIO_PinState last_esc = GPIO_PIN_SET;
    bool esc_ready = false;
    while (1)
    {
        bool update_finished = DFU_USB_Poll();
        GPIO_PinState esc = HAL_GPIO_ReadPin(ROW0_GPIO_Port, ROW0_Pin);
        uint32_t now = HAL_GetTick();
        if (esc != last_esc)
        {
            last_esc = esc;
            last_change = now;
        }
        if (now - last_change >= 25U && esc == GPIO_PIN_RESET)
            esc_ready = true;  // 进 DFU 时已经按住的 Esc 不算一次退出

        // 开始擦除后若升级还未完成，留在 DFU 供用户重刷。
        if (update_finished || (esc_ready && esc == GPIO_PIN_SET &&
                                now - last_change >= 25U && DFU_FlashAppValid()))
        {
            if (update_finished)
                HAL_Delay(10);  // 让主机结束最后一次 GETSTATUS 控制传输
            DFU_USB_Stop();
            HAL_Delay(40);
            NVIC_SystemReset();
        }
    }
}

void Error_Handler(void)
{
    // 初始化失败时，若原固件仍然完整，复位后直接回键盘模式。
    if (DFU_FlashAppValid())
        NVIC_SystemReset();
    while (1)
    {
    }
}
