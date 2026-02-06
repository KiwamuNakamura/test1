
/*
 * SPDX-License-Identifier: BSD-3-Clause
 * hal_warmstart.c : EK-RA4M1 WarmStart 完全版（Active-High対応）
 * - WarmStart はこのファイルのみで定義（他ファイルに定義があると duplicate symbol でリンク失敗）
 * - POST_C で IOPORT を Open 後、ユーザーLED(P106) を明示的に LOW 初期化（Active-Highなので消灯）
 * - LED極性：Active-High（HIGH=点灯／LOW=消灯）
 */

#include "hal_data.h"

/* ユーザーLED（LED1）：既定は P106。必要ならプロジェクト全体で LED_USB を上書き #define 可能 */
#ifndef LED_USB
#define LED_USB BSP_IO_PORT_01_PIN_06
#endif

FSP_CPP_HEADER
void R_BSP_WarmStart (bsp_warm_start_event_t event);
FSP_CPP_FOOTER

void R_BSP_WarmStart (bsp_warm_start_event_t event)
{
    /* RESET直後：Data Flash 読み出し有効化（必要なMCUのみ） */
    if (BSP_WARM_START_RESET == event)
    {
#if BSP_FEATURE_FLASH_LP_VERSION != 0
        R_FACI_LP->DFLCTL = 1U;
#endif
    }

    /* POST_CLOCK：OSPI-B 初期化（プロジェクト設定が有効なら） */
#if BSP_CFG_OSPI_B_STARTUP_ENABLED && defined(BSP_CFG_OSPI_B_STARTUP_FN)
    if (BSP_WARM_START_POST_CLOCK == event)
    {
        R_BSP_OspiBInit(BSP_CFG_OSPI_B_STARTUP_FN, true);
    }
#endif

    /* POST_C：Cランタイム＆クロック完了後、Pins適用＆LEDをLOW初期化 */
    if (BSP_WARM_START_POST_C == event)
    {
        /* I/Oポートをプロジェクトのピン設定（IOPORT_CFG_*）に従ってオープン */
        R_IOPORT_Open(&IOPORT_CFG_CTRL, &IOPORT_CFG_NAME);

        /* LEDピンを出力LOWで初期化（Active-HighのためLOW=消灯） */
        R_IOPORT_PinCfg(&g_ioport_ctrl,
                        LED_USB,
                        IOPORT_CFG_PORT_DIRECTION_OUTPUT |
                        IOPORT_CFG_PORT_OUTPUT_LOW);

        /* 任意の微小待ち：IO設定の立ち上がり安定化用（必要に応じて変更） */
        R_BSP_SoftwareDelay(1U, BSP_DELAY_UNITS_MILLISECONDS);
    }
}
