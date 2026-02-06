
#include <r_usb_basic.h>
#include <r_usb_basic_api.h>

/* Extern arrays provided in r_usb_pcdc_descriptor.c（各種デスクリプタ配列の宣言） */
extern uint8_t g_apl_device[];
extern uint8_t g_apl_configuration[];
extern uint8_t g_apl_hs_configuration[];
extern uint8_t g_apl_qualifier_descriptor[];
extern uint8_t * g_apl_string_table[];

/* Stringの総数：FSPに知らせるためにテーブル長と併せて定義 */
#define NUM_STRING_DESCRIPTOR (7U)

/* FSPのUSBスタックが参照する「デスクリプタ束」。
 * デバイス／コンフィグ／HSコンフィグ／クオリファイア／文字列テーブル／件数を集約。
 * これを 'g_usb_descriptor' として公開しておけば、USB初期化時に
 * スタック側が適切なデスクリプタ集合をPCへ提示します。
 */
const usb_descriptor_t usb_descriptor =
{
    g_apl_device,
    g_apl_configuration,
    g_apl_hs_configuration,
    g_apl_qualifier_descriptor,
    g_apl_string_table,
    NUM_STRING_DESCRIPTOR
};
