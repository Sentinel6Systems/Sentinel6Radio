/*
 * Sentinel6 1.3.5: restart into the TYT bootloader on a CPS command (USB 'C' 0x9D), so that
 * "Update Firmware" needs no PTT + top button, on a normal radio and on a locked one (Wipe
 * Radio, NO CODEPLUG). The routine is the DEV build's usbInjectJumpToBootloader (usb_com.c),
 * unchanged, made part of every build. It writes nothing to any flash.
 */
#include "main.h"
#include "functions/s6_wipe.h"

#define S6_BOOTLOADER_ADDR  0x08000000U   /* TYT DFU bootloader vector table */

void s6JumpToBootloader(void)
{
	uint32_t sp;
	uint32_t entry;
	uint32_t guard;

	/* Hard-reset the USB peripheral rather than MX_USB_DEVICE_DeInit(): a peripheral
	 * reset is what the bootloader expects to find, it drops the D+ pull-up (which IS
	 * internal on the STM32F405) so the host sees a real disconnect, and it avoids
	 * USBD_Stop()'s Error_Handler(), which is an infinite loop. Nothing else is
	 * reset -- in particular not the GPIO ports, because PWR_SW lives on one of them. */
	__HAL_RCC_USB_OTG_FS_FORCE_RESET();
	__HAL_RCC_USB_OTG_FS_RELEASE_RESET();
	__HAL_RCC_USB_OTG_FS_CLK_DISABLE();
	HAL_Delay(200);                    /* let the host see the disconnect */

	__disable_irq();
	SysTick->CTRL = 0;
	SysTick->LOAD = 0;
	SysTick->VAL = 0;
	for (int i = 0; i < 8; i++)
	{
		NVIC->ICER[i] = 0xFFFFFFFFU;
		NVIC->ICPR[i] = 0xFFFFFFFFU;
	}

	/* Clock tree back to its post-reset state, by hand. HAL_RCC_DeInit() must NOT be
	 * used here: its waits are driven by HAL_GetTick(), which cannot advance with
	 * interrupts masked, and this project routes HAL_InitTick onto a TIM timebase --
	 * that is the most likely reason the first version of this routine hung. Every
	 * poll below is bounded, so a stuck flag costs a bad jump, never a lockup. */
	RCC->CIR = 0x00000000U;
	RCC->CR |= RCC_CR_HSION;
	guard = 1000000U;
	while (((RCC->CR & RCC_CR_HSIRDY) == 0U) && (guard-- != 0U)) { }
	RCC->CFGR = 0x00000000U;                       /* SYSCLK = HSI */
	guard = 1000000U;
	while (((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_HSI) && (guard-- != 0U)) { }
	RCC->CR &= ~(RCC_CR_HSEON | RCC_CR_CSSON | RCC_CR_PLLON | RCC_CR_PLLI2SON);
	guard = 1000000U;
	while (((RCC->CR & RCC_CR_PLLRDY) != 0U) && (guard-- != 0U)) { }
	RCC->PLLCFGR = 0x24003010U;                    /* reset value */
	RCC->CR &= ~RCC_CR_HSEBYP;

	/* Spoof the combo LAST, so nothing above can undo it. Direct register writes: no
	 * HAL calls once the clocks have been torn down. PE11 = PTT, PE10 = the second
	 * combo line (shared with LCD_D7). Push-pull outputs driven low = "both held". */
	RCC->AHB1ENR |= RCC_AHB1ENR_GPIOEEN;
	GPIOE->BSRR = (1UL << (10 + 16)) | (1UL << (11 + 16));
	GPIOE->OTYPER &= ~((1UL << 10) | (1UL << 11));
	GPIOE->MODER = (GPIOE->MODER & ~((3UL << 20) | (3UL << 22))) | (1UL << 20) | (1UL << 22);

	SCB->VTOR = S6_BOOTLOADER_ADDR;
	__DSB();
	__ISB();
	/* The bootloader runs from reset with interrupts enabled and will never issue its
	 * own cpsie, so PRIMASK has to be cleared here or its USB IRQ can never fire.
	 * Safe because every NVIC source was just disabled and un-pended. */
	__enable_irq();

	sp = *(volatile uint32_t *)S6_BOOTLOADER_ADDR;
	entry = *(volatile uint32_t *)(S6_BOOTLOADER_ADDR + 4U);

	/* Done in one asm block: FreeRTOS runs this on the process stack, so CONTROL has
	 * to select MSP before MSP is loaded, and no compiler-inserted stack access may
	 * happen in between. */
	__asm volatile (
			"msr control, %2\n"
			"isb\n"
			"msr msp, %0\n"
			"bx  %1\n"
			: : "r" (sp), "r" (entry), "r" (0U) : );

	while (1) { }   /* unreachable */
}
