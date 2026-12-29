#include "ameba_soc.h"
#include "os_wrapper.h"
#include <stdio.h>

#define LCD_BLEN_SRGB				_PB_3
#define LCD_RESET_SRGB				_PB_22

/* Uncomment this macro for the display scenario. */
// #define ALLOC_BUFFER_FOR_DISPLAY

#ifdef ALLOC_BUFFER_FOR_DISPLAY
#define WIDTH						320
#define HEIGHT						240
#define MEM_SIZE					(WIDTH * HEIGHT * 3)		//rgb888
#define LCDC_LINE_NUM_INTR_DEF		(HEIGHT / 2)

static u8 *PIX_DATA0 = (u8 *)0x60000000;
static u8 *PIX_DATA1 = (u8 *)(0x60000000 + MEM_SIZE);
static u8 *PIX_DATA2 = (u8 *)(0x60000000 + MEM_SIZE * 2);

#else /* alloc small buffer for compile issue */

#define WIDTH						50
#define HEIGHT						50
#define MEM_SIZE					(WIDTH * HEIGHT * 3)		//rgb888
#define LCDC_LINE_NUM_INTR_DEF		(HEIGHT / 2)

static u8 PIX_DATA0[MEM_SIZE] __attribute__((aligned(64)));
static u8 PIX_DATA1[MEM_SIZE] __attribute__((aligned(64)));
static u8 PIX_DATA2[MEM_SIZE] __attribute__((aligned(64)));
#endif

static struct LCDC_IRQInfoDef {
	u32 IrqNum;
	u32 IrqData;
	u32 IrqPriority;
} gLcdcIrqInfo;

/* LCD data pins use the lowest drive strength, the control signals keep the default */
static void lcdc_data_pin_config(u8 pin, u32 func)
{
	Pinmux_Config(pin, func);
	PAD_DrvStrength(pin, PAD_DRV_ABILITITY_LOW);
}

/* config pinmux and control blen pad */
static void lcdc_pinmux_config(void)
{
	RTK_LOGS(NOTAG, RTK_LOG_ALWAYS, "%s \r\n", __func__);

	/* LCD RESET */
	GPIO_InitTypeDef GPIO_InitStruct_RESET;
	GPIO_InitStruct_RESET.GPIO_Pin = LCD_RESET_SRGB;
	GPIO_InitStruct_RESET.GPIO_Mode = GPIO_Mode_OUT;
	GPIO_Init(&GPIO_InitStruct_RESET);

	GPIO_WriteBit(LCD_RESET_SRGB, 1);

	DelayMs(100);

	/* LCD BLEN */
	GPIO_InitTypeDef GPIO_InitStruct_BLEN;
	GPIO_InitStruct_BLEN.GPIO_Pin = LCD_BLEN_SRGB;
	GPIO_InitStruct_BLEN.GPIO_Mode = GPIO_Mode_OUT;
	GPIO_Init(&GPIO_InitStruct_BLEN);

	GPIO_WriteBit(LCD_BLEN_SRGB, 1);

	lcdc_data_pin_config(_PA_6, PINMUX_FUNCTION_LCD_D0);   /*D0 - B0*/
	lcdc_data_pin_config(_PA_8, PINMUX_FUNCTION_LCD_D1);   /*D1*/
	lcdc_data_pin_config(_PA_7, PINMUX_FUNCTION_LCD_D2);   /*D2*/
	lcdc_data_pin_config(_PA_10, PINMUX_FUNCTION_LCD_D3);  /*D3*/
	lcdc_data_pin_config(_PA_11, PINMUX_FUNCTION_LCD_D4);  /*D4*/
	lcdc_data_pin_config(_PA_9, PINMUX_FUNCTION_LCD_D5);   /*D5*/
	lcdc_data_pin_config(_PA_17, PINMUX_FUNCTION_LCD_D6);  /*D6*/
	lcdc_data_pin_config(_PA_16, PINMUX_FUNCTION_LCD_D7);  /*D7 - B7 */

	Pinmux_Config(_PB_21, PINMUX_FUNCTION_LCD_RGB_HSYNC);   /* HSYNC*/
	Pinmux_Config(_PB_17, PINMUX_FUNCTION_LCD_RGB_VSYNC);   /* VSYNC*/
	Pinmux_Config(_PB_14, PINMUX_FUNCTION_LCD_RGB_DCLK);    /* DCLK*/

	Pinmux_Config(_PA_14, PINMUX_FUNCTION_LCD_RGB_DE); /* DE */
}

static void lcdc_fill_framebuf(void)
{
	u32 i;
	RTK_LOGS(NOTAG, RTK_LOG_ALWAYS, "%s \r\n", __func__);

	for (i = 0; i < MEM_SIZE; i = i + 3) {
		/* buffer0: red */
		PIX_DATA0[i] = 0x00;
		PIX_DATA0[i + 1] = 0x00;
		PIX_DATA0[i + 2] = 0xFF;

		/* buffer1: green */
		PIX_DATA1[i] = 0x00;
		PIX_DATA1[i + 1] = 0xFF;
		PIX_DATA1[i + 2] = 0x00;

		/* buffer2: blue */
		PIX_DATA2[i] = 0xFF;
		PIX_DATA2[i + 1] = 0x00;
		PIX_DATA2[i + 2] = 0x00;
	}

	DCache_Clean((u32)&PIX_DATA0[0], MEM_SIZE);
	DCache_Clean((u32)&PIX_DATA1[0], MEM_SIZE);
	DCache_Clean((u32)&PIX_DATA2[0], MEM_SIZE);
}

static void lcdc_irq_handler(void)
{
	volatile u32 IntId;
	static u32 index = 0;
	static u32 counter = 0;

	IntId = LCDC_GetINTStatus(LCDC);
	LCDC_ClearINT(LCDC, IntId);

	RTK_LOGS(NOTAG, RTK_LOG_DEBUG, "irq 0x%x \r\n", IntId);

	if (IntId & LCDC_BIT_LCD_FRD_INTS) {
		RTK_LOGS(NOTAG, RTK_LOG_DEBUG, "intr: frame done \r\n");
	}

	if (IntId & LCDC_BIT_LCD_LIN_INTS) {
		RTK_LOGS(NOTAG, RTK_LOG_DEBUG, "intr: line hit \r\n");

		if (counter++ == 50) {
			counter = 0;

			/* display red green blue cyclically */
			if (index % 3 == 0) {
				LCDC_DMAImgCfg(LCDC, (u32)&PIX_DATA0[0]);
			} else if (index % 3 == 1) {
				LCDC_DMAImgCfg(LCDC, (u32)&PIX_DATA1[0]);
			} else if (index % 3 == 2) {
				LCDC_DMAImgCfg(LCDC, (u32)&PIX_DATA2[0]);
			}

			LCDC_ShadowReloadConfig(LCDC);
			index++;
		}
	}

	if (IntId & LCDC_BIT_DMA_UN_INTS) {
		RTK_LOGS(NOTAG, RTK_LOG_ALWAYS, "intr: dma udf !!! \r\n");
	}
}

static void lcdc_driver_init(void)
{
	LCDC_RGBInitTypeDef LCDC_RGBInitStruct;

	LCDC_Cmd(LCDC, DISABLE);
	LCDC_RGBStructInit(&LCDC_RGBInitStruct);

	/* set HV para according to lcd spec */
	LCDC_RGBInitStruct.Panel_RgbTiming.RgbVsw = 4;
	LCDC_RGBInitStruct.Panel_RgbTiming.RgbVbp = 8;
	LCDC_RGBInitStruct.Panel_RgbTiming.RgbVfp = 8;

	LCDC_RGBInitStruct.Panel_RgbTiming.RgbHsw = 4;
	LCDC_RGBInitStruct.Panel_RgbTiming.RgbHbp = 39;
	LCDC_RGBInitStruct.Panel_RgbTiming.RgbHfp = 8;

	LCDC_RGBInitStruct.Panel_Init.IfWidth = LCDC_RGB_IF_8_BIT;
	LCDC_RGBInitStruct.Panel_Init.ImgWidth = WIDTH;
	LCDC_RGBInitStruct.Panel_Init.ImgHeight = HEIGHT;

	LCDC_RGBInitStruct.Panel_RgbTiming.Flags.RgbEnPolar = LCDC_RGB_EN_PUL_HIGH_LEV_ACTIVE;
	LCDC_RGBInitStruct.Panel_RgbTiming.Flags.RgbDclkActvEdge = LCDC_RGB_DCLK_FALLING_EDGE_FETCH;
	LCDC_RGBInitStruct.Panel_RgbTiming.Flags.RgbHsPolar = LCDC_RGB_HS_PUL_LOW_LEV_SYNC;
	LCDC_RGBInitStruct.Panel_RgbTiming.Flags.RgbVsPolar = LCDC_RGB_VS_PUL_LOW_LEV_SYNC;

	LCDC_RGBInitStruct.Panel_Init.InputFormat = LCDC_INPUT_FORMAT_RGB888;
	LCDC_RGBInitStruct.Panel_Init.OutputFormat = LCDC_OUTPUT_FORMAT_BGR888;
	LCDC_RGBInitStruct.Panel_Init.RGBRefreshFreq = 35;

	LCDC_RGBInit(LCDC, &LCDC_RGBInitStruct);

	/* configure DMA burst size */
	LCDC_DMABurstSizeConfig(LCDC, 2);
}

static void lcdc_display_st7272a(void)
{
	/* init lcdc irq info */
	gLcdcIrqInfo.IrqNum = LCDC_IRQ;//49
	gLcdcIrqInfo.IrqPriority = INT_PRI_MIDDLE;
	gLcdcIrqInfo.IrqData = (u32)LCDC;

	/* config pin info */
	lcdc_pinmux_config();

	/* prepare pix data */
	lcdc_fill_framebuf();

	/* enable function and clock */
	LCDC_RccEnable();

	/* register irq handler */
	InterruptRegister((IRQ_FUN)lcdc_irq_handler, gLcdcIrqInfo.IrqNum, (u32)NULL, gLcdcIrqInfo.IrqPriority);
	InterruptEn(gLcdcIrqInfo.IrqNum, gLcdcIrqInfo.IrqPriority);

	/* init lcdc driver */
	lcdc_driver_init();

	/* config irq event */
	LCDC_LineINTPosConfig(LCDC, LCDC_LINE_NUM_INTR_DEF);
	LCDC_INTConfig(LCDC, LCDC_BIT_LCD_FRD_INTEN | LCDC_BIT_DMA_UN_INTEN | LCDC_BIT_LCD_LIN_INTEN, ENABLE);

	/* enable lcdc */
	LCDC_Cmd(LCDC, ENABLE);

	while (1);
}

int example_raw_lcdc_srgb_st7272a(void)
{
	if (rtos_task_create(NULL, "lcdc_display_st7272a", (rtos_task_t)lcdc_display_st7272a, NULL, (3072), (2)) != RTK_SUCCESS) {
		RTK_LOGS(NOTAG, RTK_LOG_INFO, "Cannot create lcdc_display_st7272a demo task\n\r");
	}

	return 0;
}
