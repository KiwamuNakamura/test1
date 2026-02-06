
// index_stubs.c
// 目的：CDTインデクサに「Cの翻訳単位」として VL53L0X ヘッダ群を読ませる足場。
// 実体コードは生成しない。ビルド対象に含めるだけでOK。
#if 0
#include "vl53l0x_types.h"                  // 型（FixPoint1616_t 等）
#include "vl53l0x_def.h"
#include "vl53l0x_device.h"
#include "vl53l0x_interrupt_threshold_settings.h"
#include "vl53l0x_tuning.h"

#include "vl53l0x_api.h"                    // ★VL53L0X_Error など公開型
#include "vl53l0x_api_core.h"
#include "vl53l0x_api_calibration.h"
#include "vl53l0x_api_ranging.h"
#include "vl53l0x_api_strings.h"

#include "vl53l0x_platform.h"               // RA4M1 用プラットフォーム宣言（完成版）

// ダミー参照（最小）：コンパイラとインデクサに型定義の存在を確実に知らせる。
// 実行コードではないので最適化で消える。
void __vl53_index_probe(void)
{
    volatile VL53L0X_Error e = VL53L0X_ERROR_NONE;

    VL53L0X_Dev_t dev = { .I2cDevAddr = 0x29 }; // 7bit アドレス既定値
    (void)e;
    (void)dev;
}
#endif
