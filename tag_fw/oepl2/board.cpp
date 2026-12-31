// Board bring-up shared by the OEPL2 firmware and its tests: exception handlers, clocks, UART, GPIO (taken from ../main.cpp).
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
extern "C" {
#include "../mz100/core_cm3.h"
#include "../mz100/gpio.h"
#include "../mz100/mz100.h"
#include "../mz100/mz100_clock.h"
#include "../mz100/mz100_flash.h"
#include "../mz100/mz100_gpio.h"
#include "../mz100/mz100_pinmux.h"
#include "../mz100/mz100_pmu.h"
#include "../mz100/mz100_uart.h"
#include "../mz100/mz100_wdt.h"
#include "../mz100/printf.h"
#include "../mz100/timer.h"
#include "../mz100/util.h"
#include "../zigbee.h"
#include "../mz100/mz100_rtc.h"
#include "../main.h"
}
#include "board.h"

__attribute__((section(".aon"))) volatile struct zigbeeCalibDataStruct zigbeeCalibData;

void __attribute__((interrupt)) NMIException(void) {
    printf("-----------> NMIException\r\n");
    delay(1000);
    PMU->CLK_SRC.BF.MAIN_CLK_SOURCE = 1;
    PMU->PWR_MODE.BF.PWR_MODE = 0;
    NVIC_SystemReset();
}

void __attribute__((interrupt)) HardFaultException(void) {
    printf("-----------> HardFaultException\r\n");
    PMU->CLK_SRC.BF.MAIN_CLK_SOURCE = 1;
    PMU->PWR_MODE.BF.PWR_MODE = 0;
    NVIC_SystemReset();
}

void __attribute__((interrupt)) MemManageException(void) {
    printf("-----------> MemManageException\r\n");
    PMU->CLK_SRC.BF.MAIN_CLK_SOURCE = 1;
    PMU->PWR_MODE.BF.PWR_MODE = 0;
    NVIC_SystemReset();
}

void __attribute__((interrupt)) BusFaultException(void) {
    printf("-----------> BusFaultException\r\n");
    PMU->CLK_SRC.BF.MAIN_CLK_SOURCE = 1;
    PMU->PWR_MODE.BF.PWR_MODE = 0;
    NVIC_SystemReset();
}

void __attribute__((interrupt)) UsageFaultException(void) {
    printf("-----------> UsageFaultException\r\n");
    PMU->CLK_SRC.BF.MAIN_CLK_SOURCE = 1;
    PMU->PWR_MODE.BF.PWR_MODE = 0;
    NVIC_SystemReset();
}

void __attribute__((interrupt)) SVCHandler(void) {
    printf("-----------> SVCHandler\r\n");
    PMU->CLK_SRC.BF.MAIN_CLK_SOURCE = 1;
    PMU->PWR_MODE.BF.PWR_MODE = 0;
    NVIC_SystemReset();
}

void __attribute__((interrupt)) DebugMonitor(void) {
    printf("-----------> DebugMonitor\r\n");
    PMU->CLK_SRC.BF.MAIN_CLK_SOURCE = 1;
    PMU->PWR_MODE.BF.PWR_MODE = 0;
    NVIC_SystemReset();
}

void __attribute__((interrupt)) PendSVC(void) {
    printf("-----------> PendSVC\r\n");
    PMU->CLK_SRC.BF.MAIN_CLK_SOURCE = 1;
    PMU->PWR_MODE.BF.PWR_MODE = 0;
    NVIC_SystemReset();
}

int32_t setupRTC(uint32_t calibrate) {
    // CLK_Xtal32MEnable(CLK_OSC_INTERN);
    // while (!CLK_GetClkStatus(CLK_OUT_XTAL64M))
    //     ;
    RC32K_CalClk_Div(63, 31);
    CLK_ModuleClkEnable(CLK_RC32K_CAL);
    CLK_RC32KEnable();
    while (!CLK_GetClkStatus(CLK_OUT_RC32K))
        ;
    PMU->RC32K_CAL_CNTL.BF.RC32K_CAL_DIV = 0;
    int32_t calres;
    if (!calibrate) {
        calres = CLK_RC32KCalibration(CLK_RC32KCAL_XTAL64M, CLK_AUTO_CAL, 0);
    } else {
        calres = CLK_RC32KCalibration(CLK_RC32KCAL_XTAL64M, CLK_MANUAL_CAL, calibrate);
    }
    CLK_ModuleClkEnable(CLK_RTC);
    CLK_RTCClkSrc(CLK_RTC_RC32K);
    RTC_Stop();
    RTC_Config_Type rtc_conf;
    rtc_conf.CntValUpdateMode = RTC_CNT_VAL_UPDATE_AUTO;
    rtc_conf.clockDivider = 0;
    rtc_conf.uppVal = 0xffffffff;
    RTC_Init(&rtc_conf);
    RTC_IntClr(RTC_INT_CNT_UPP);
    NVIC_ClearPendingIRQ(RTC_IRQn);
    RTC_IntMask(RTC_INT_CNT_UPP, UNMASK);
    NVIC_EnableIRQ(RTC_IRQn);
    return calres;
}

void setupUART() {
#ifdef QUIET
    return;  // release build: no log, the UART stays off
#endif
    // UART 1 DEBUG OUT
    GPIO_PinModeConfig(UART_TX, PINMODE_DEFAULT);
    GPIO_PinModeConfig(UART_RX, PINMODE_DEFAULT);
    GPIO_PinMuxFun(UART_TX, GPIO4_UART2_TXD);  // UART
    GPIO_PinMuxFun(UART_RX, GPIO6_UART2_RXD);  // UART
    UART_CFG_Type uartcfg;
    uartcfg.baudRate = 115200;
    uartcfg.dataBits = UART_DATABITS_8;
    uartcfg.stopBits = (UART_StopBits_Type)1;
    uartcfg.parity = UART_PARITY_NONE;
    uartcfg.autoFlowControl = DISABLE;
    UART_Init((UART_ID_Type)1, &uartcfg);

    UART_FIFO_Type uartFifo;
    uartFifo.FIFO_ResetRx = (FunctionalState)1;
    uartFifo.FIFO_ResetTx = (FunctionalState)1;
    uartFifo.FIFO_Function = (FunctionalState)1;
    uartFifo.FIFO_RcvrTrigger = (UART_RxFIFOLevel_Type)2;
    uartFifo.FIFO_TxEmptyTrigger = (UART_TxFIFOLevel_Type)3;
    UART_FIFOConfig((UART_ID_Type)1, &uartFifo);
    // UART 1 DEBUG OUT
}

void setupGPIO() {
    //** GPIOS
    init_GPIO_boot();
    // NFC POWER Should be on if NFC is wanted to be used
    GPIO_PinOutputModeConfig(NFC_POWER, PIN_OUTPUT_MODE_NORMAL_FUNCTION);
    GPIO_PinModeConfig(NFC_POWER, PINMODE_DEFAULT);
    GPIO_PinMuxFun(NFC_POWER, (GPIO_PinMuxFunc_Type)0);
    GPIO_SetPinDir(NFC_POWER, GPIO_OUTPUT);
    GPIO_WritePinOutput(NFC_POWER, (GPIO_IO_Type)1);  // Better power NFC up so IRQ will work unpowered later
    //** GPIOS
    if (!(~(*(volatile unsigned int *)0x4A080000) << 30)) {
        NVIC_EnableIRQ(ExtPin5_IRQn);
        NVIC_EnableIRQ(RTC_IRQn);
    }
}

int32_t setupCLKCalib() {
    (*(volatile unsigned int *)0x4A070004) = ((*(volatile unsigned int *)0x4A070004) & 0xFFFFFFE0) + 2;
    // PMU->PWR_MODE.BF.PWR_MODE = 2; // hmmm
    uint32_t v0 = FLASH_WordRead(FLASH_NORMAL_READ, 4u);
    char v1;
    if (!(~v0 << 25)) {
        CLK_RC32MEnable();
        while (CLK_GetClkStatus(CLK_OUT_RC32M) != 1)
            ;
        v1 = CLK_RC32MCalibration(CLK_AUTO_CAL, 0);
        FLASH_WordWrite(FLASH_PROGRAM_NORMAL, 4u, (v0 & 0xFFFFFF00) | (v1 & 0x7F));
        return v1;
    }
    return -1;
}


void boardInit(void) {
    (*(volatile unsigned int *)0x20124000) = 0x100004;    // where the ROM jumps on a warm (PM2) wake
    (*(volatile unsigned int *)0xE000ED08) = 0x20100000;  // vector table in RAM
    CLK_SystemClkInit(CLK_SYS_XTAL64M, CLK_SYS_64M);
    CLK_Xtal32MEnable(CLK_OSC_INTERN);
    while (CLK_GetClkStatus(CLK_OUT_XTAL64M) != 1);
    setupUART();
}

extern "C" int _write(int file, char *ptr, int len) {
    (void)file;
    UART_SendBytes((UART_ID_Type)1, ptr, len);
    return len;
}
extern "C" void _putchar(char c) { _write(1, &c, 1); }
