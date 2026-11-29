#include "main.h"

#define USE_HAL_LEGACY
#include "stm32_hal_legacy.h"

//#define Timebase_Source_is_SysTick 1	//当Timebase Source为SysTick时改为1
#define Timebase_Source_is_SysTick 0	//当使用FreeRTOS，Timebase Source为其他定时器时改为0

#if	(!Timebase_Source_is_SysTick)
	extern TIM_HandleTypeDef htim7;		//当使用FreeRTOS，Timebase Source为其他定时器时，修改为对应的定时器
	#define Timebase_htim htim7

	#define Delay_GetCounter()		__HAL_TIM_GetCounter(&Timebase_htim)
	#define Delay_GetAutoreload()	__HAL_TIM_GetAutoreload(&Timebase_htim)
#else
	#define Delay_GetCounter()		(SysTick->VAL)
	#define Delay_GetAutoreload()	(SysTick->LOAD)
#endif

/* TIM7 以 1 MHz 向上计数，每个计数就是 1 us。SysTick 则向下计数。 */
static uint32_t ticks_per_us = 1U;

void delay_init(void)
{
#if Timebase_Source_is_SysTick
    ticks_per_us = SystemCoreClock / 1000000U;
#endif
}

void delay_us(uint32_t nus)
{
    const uint32_t period = Delay_GetAutoreload() + 1U;
    uint32_t last = Delay_GetCounter();
    uint32_t left = nus * ticks_per_us;
    while (left != 0U) {
        uint32_t now = Delay_GetCounter();
#if Timebase_Source_is_SysTick
        uint32_t elapsed = last >= now ? last - now : last + period - now;
#else
        uint32_t elapsed = now >= last ? now - last : period - last + now;
#endif
        if (elapsed >= left)
            break;
        left -= elapsed;
        last = now;
    }
}

void delay_ms(uint32_t nms)
{
    while (nms-- != 0U)
        delay_us(1000U);
}

/*重写HAL_Delay*/
void HAL_Delay(uint32_t Delay)
{
  uint32_t tickstart = HAL_GetTick();
  uint32_t wait = Delay;

  /*不太明白官方源码为啥这么写，会多延时1ms，注释掉后更准*/
//  /* Add a freq to guarantee minimum wait */
//  if (wait < HAL_MAX_DELAY)
//  {
//    wait += (uint32_t)(uwTickFreq);
//  }

  while ((HAL_GetTick() - tickstart) < wait)
  {
  }
}
