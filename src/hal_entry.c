/*
 * hal_entry.c (Extended Version, with conditional I2C tests)
 * USB CDC-ACM terminal + LED blink + I2C quick check
 * - GPT LED blink (pre-attach 200ms / post-attach 1000ms)
 * - AGT 1ms tick: debounce & startup blink
 * - USB single-char commands kept ('1','2','\r','3','4','5')
 * - I2C helpers with callback + completion wait (timeout) to avoid freeze
 * - Variable register commands via USB:
 *   rNN     : read 8-bit reg NN (hex)
 *   wNNVV   : write 8-bit reg NN with value VV, then read-back
 *   RNNNN   : read 16-bit reg NNNN (hex)
 *   WNNNNVV : write 16-bit reg NNNN with value VV, then read-back
 */

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "hal_data.h"

/* Top-of-file cleanup: removed duplicated/corrupted I2C block that caused
   compile errors. The rest of the file follows after the next sections. */

/* Ensure LED/SW pin macros exist (some generated files define these elsewhere) */
#ifndef LED_USB
#define LED_USB (BSP_IO_PORT_01_PIN_06)
#endif
#ifndef SW1_PIN
#define SW1_PIN (BSP_IO_PORT_01_PIN_05)
#endif
#ifndef SW2_PIN
#define SW2_PIN (BSP_IO_PORT_01_PIN_07)
#endif

/* Small helpers and global state expected by the code below */
static volatile bool g_gpt_irq_fired = false;
static volatile uint32_t g_gpt_irq_count = 0;
static volatile uint32_t g_ms_tick = 0;
static volatile bool g_overlay_active = false;
static bool g_led_is_on = false;
static bsp_io_level_t g_last_sw1 = BSP_IO_LEVEL_HIGH;
static bsp_io_level_t g_last_sw2 = BSP_IO_LEVEL_HIGH;
static uint32_t g_period_idx = 0;
#define NUM_PERIODS 6
static uint32_t sw1_debounce_until_ms = 0;
static uint32_t sw2_debounce_until_ms = 0;

static inline void led_on(void)  { R_IOPORT_PinWrite(&g_ioport_ctrl, LED_USB, BSP_IO_LEVEL_HIGH); }
static inline void led_off(void) { R_IOPORT_PinWrite(&g_ioport_ctrl, LED_USB, BSP_IO_LEVEL_LOW); }

/* Common constants used by USB/console helpers */
#ifndef READ_BUF_SIZE
#define READ_BUF_SIZE 64
#endif

#ifndef LINE_CODING_LENGTH
#define LINE_CODING_LENGTH 7
#endif

/* Blink periods */
static const uint32_t k_periods_ms[] = { 25U, 50U, 100U, 200U, 500U, 1000U };

/* USB/console state */
static volatile bool g_led_status_sent = false;

/* Forward declarations for console helpers defined later in this file */
static fsp_err_t print_to_console(const char *p_msg);
static fsp_err_t print_line_enqueue(const char *p_msg);
static volatile bool g_usb_attached = false;
static volatile bool g_usb_write_complete = false;

/* Simple blocking print helper (best-effort; non-reentrant) */
static void print_line_blocking(const char *msg)
{
    /* If USB not attached, enqueue and return quickly to avoid blocking */
    if (!g_usb_attached)
    {
        (void) print_line_enqueue(msg);
        return;
    }

    /* try immediate write */
    if (FSP_SUCCESS == print_to_console(msg)) return;

    /* enqueue and wait for a short period for the write to complete */
    (void) print_line_enqueue(msg);
    uint32_t t0 = g_ms_tick;
    while ((int32_t)(g_ms_tick - t0) < 200)
    {
        if (g_usb_write_complete) break;
        R_BSP_SoftwareDelay(1, BSP_DELAY_UNITS_MILLISECONDS);
    }
}

/* Minimal stub for GPIO-based I2C line check to avoid missing symbol. */
static void i2c_line_check_gpio(void)
{
    /* Optional: implement SCL/SDA read if board pins are available. */
}

typedef enum { BLINK_IDLE, BLINK_ON, BLINK_OFF } blink_state_t;
static blink_state_t s_blink_state = BLINK_IDLE;
static uint32_t      s_deadline_ms = 0;


static inline void led_toggle(void)
{
    if (g_led_is_on) { led_off(); g_led_is_on = false; }
    else             { led_on();  g_led_is_on = true;  }
}

void gpt_blink_callback(timer_callback_args_t * p_args)
{
    FSP_PARAMETER_NOT_USED(p_args);
    g_gpt_irq_fired = true;
    g_gpt_irq_count++;
}

void agt_ms_callback(timer_callback_args_t * p_args)
{
    FSP_PARAMETER_NOT_USED(p_args);
    g_ms_tick++;
}

static void led_flash_fast_once(void)
{
    g_overlay_active = true;
    bool base = g_led_is_on;
    led_on();
    R_BSP_SoftwareDelay(10, BSP_DELAY_UNITS_MILLISECONDS);
    if (base) { led_on();  g_led_is_on = true; }
    else      { led_off(); g_led_is_on = false; }
    g_overlay_active = false;
}

/* ===== I2C completion flags and callback ===== */
static volatile bool s_i2c_tx_done = false;
static volatile bool s_i2c_rx_done = false;
static volatile bool s_i2c_aborted = false;   // ★追加：ABORT検出フラグ
////
static volatile uint32_t s_i2c_tx_count = 0;  // ★診断用カウンタ
static volatile uint32_t s_i2c_rx_count = 0;  // ★診断用カウンタ
static volatile uint32_t s_i2c_abort_count = 0; // ★診断用カウンタ

// ★ VL53L0X Model ID確認結果保存用
static bool     g_vl53l0x_checked = false;
static bool     g_vl53l0x_read_ok = false;
static uint8_t  g_vl53l0x_model_id = 0;

void i2c_master_callback(i2c_master_callback_args_t *p_args)
{
    if (!p_args) return;
    switch (p_args->event)
    {
        case I2C_MASTER_EVENT_TX_COMPLETE:
            s_i2c_tx_done = true;
            s_i2c_tx_count++;
            break;
        case I2C_MASTER_EVENT_RX_COMPLETE:
            s_i2c_rx_done = true;
            s_i2c_rx_count++;
            break;
        case I2C_MASTER_EVENT_ABORTED:
            s_i2c_aborted = true;
            s_i2c_abort_count++;
            break;
        default: break;
    }
}

static bool i2c_wait_tx(uint32_t timeout_ms)
{
    __DMB();
    if (s_i2c_tx_done) return true;
    if (s_i2c_aborted) return false;

    uint32_t t0 = g_ms_tick;

    while ((int32_t)(g_ms_tick - t0) < (int32_t)timeout_ms)
        {
            __DMB();  // ★メモリバリア追加：割り込みとの同期を保証
            if (s_i2c_aborted) return false;   // ★ABORT時も即座にfalse
            if (s_i2c_tx_done) return true;
        }
        return false;                          // ★タイムアウト

}
static bool i2c_wait_rx(uint32_t timeout_ms)
{
    // ★ループ前に即座チェック
    __DMB();
    if (s_i2c_rx_done) return true;
    if (s_i2c_aborted) return false;

    uint32_t t0 = g_ms_tick;

    while ((int32_t)(g_ms_tick - t0) < (int32_t)timeout_ms)
        {
            __DMB();  // ★メモリバリア：割り込みとの同期を保証
            if (s_i2c_aborted) return false;   // ★ABORT時も即座にfalse
            if (s_i2c_rx_done) return true;
            //__NOP();
        }
        return false;
}

/* ===== I2C job state machine (non-blocking incremental processing) ===== */
/* (moved earlier duplicate removed) */

/* ==== I2C リカバリー関数（新規追加）==== */
static void i2c_reset_flags(void)
{
    s_i2c_tx_done = false;
    s_i2c_rx_done = false;
    s_i2c_aborted = false;
}

/* forward declarations for functions defined later */
static void i2c_recover_reopen(void);


/* ===== I2C job state machine (non-blocking incremental processing) ===== */
/* (removed earlier duplicate) */



/* ===== blink period management ===== */
static fsp_err_t apply_blink_period_ms(uint32_t period_ms)
{
    timer_info_t info = (timer_info_t){0};
    fsp_err_t err = g_timer0.p_api->infoGet(g_timer0.p_ctrl, &info);
    if ((FSP_SUCCESS != err) || (0 == info.clock_frequency)) { return FSP_ERR_ASSERTION; }

    const timer_cfg_t * cfg = (const timer_cfg_t *) g_timer0.p_cfg;
    uint32_t div = 1U;
    switch (cfg->source_div)
    {
        case TIMER_SOURCE_DIV_1:   div = 1U;   break;
        case TIMER_SOURCE_DIV_2:   div = 2U;   break;
        case TIMER_SOURCE_DIV_4:   div = 4U;   break;
        case TIMER_SOURCE_DIV_8:   div = 8U;   break;
        case TIMER_SOURCE_DIV_16:  div = 16U;  break;
        case TIMER_SOURCE_DIV_32:  div = 32U;  break;
        case TIMER_SOURCE_DIV_64:  div = 64U;  break;
        case TIMER_SOURCE_DIV_128: div = 128U; break;
        case TIMER_SOURCE_DIV_256: div = 256U; break;
        case TIMER_SOURCE_DIV_512: div = 512U; break;
        case TIMER_SOURCE_DIV_1024:div = 1024U;break;
        default:                   div = 1U;   break;
    }
    uint64_t ticks_per_sec = (uint64_t) info.clock_frequency / div;
    uint64_t counts64      = (ticks_per_sec * period_ms) / 1000ULL;
    uint32_t counts        = (counts64 > 0xFFFFFFFFULL) ? 0xFFFFFFFFu : (uint32_t) counts64;

    err = g_timer0.p_api->stop     (g_timer0.p_ctrl); if (FSP_SUCCESS != err) return err;
    err = g_timer0.p_api->periodSet(g_timer0.p_ctrl, counts); if (FSP_SUCCESS != err) return err;
    err = g_timer0.p_api->start    (g_timer0.p_ctrl);
    return err;
}
static inline void apply_current_period(void) { (void) apply_blink_period_ms(k_periods_ms[g_period_idx]); }
static inline void speed_up(void)  { if (g_period_idx > 0)               { g_period_idx--; apply_current_period(); } }
static inline void slow_down(void) { if (g_period_idx < (NUM_PERIODS-1)) { g_period_idx++; apply_current_period(); } }

/* ===== USB helpers ===== */
static uint8_t  g_buf[READ_BUF_SIZE] = {0};
static usb_pcdc_linecoding_t g_line_coding = {0};
static const char hellow1[] = "HELLOW WORLD!\r\n";
static const char hellow2[] = "Hello, world in Japanese!\r\n"; /* ASCII message */
static const char hellow3[] = "USB CDC OK!!\r\n";
static const char msg_sw1_bracket[] = "[sw1 ON]\r\n";
static const char msg_sw2_bracket[] = "[sw2 ON]\r\n";
static const char msg_led_bracket[] = "[led ON]\r\n";

static fsp_err_t print_to_console(const char *p_msg)
{
    if (!g_usb_write_complete) { return FSP_ERR_USB_BUSY; }

    g_usb_write_complete = false;
    uint32_t len = (uint32_t) strlen(p_msg);
    return R_USB_Write(&g_basic0_ctrl, (uint8_t *) p_msg, len, USB_CLASS_PCDC);
}

/* Simple single-slot outgoing message buffer to avoid blocking prints */
static char pending_msg[256];
static uint32_t pending_len = 0;
static volatile bool pending_valid = false;

static fsp_err_t print_line_enqueue(const char *p_msg)
{
    uint32_t len = (uint32_t) strlen(p_msg);
    if (len == 0) return FSP_SUCCESS;
    if (len >= sizeof(pending_msg)) return FSP_ERR_INVALID_ARGUMENT;

    if (g_usb_write_complete)
    {
        return print_to_console(p_msg);
    }
    else
    {
        /* store into pending slot and return quickly */
        memcpy(pending_msg, p_msg, len+1);
        pending_len = len;
        pending_valid = true;
        return FSP_ERR_USB_BUSY;
    }
}

/* ===== Simple USB command queue to avoid long blocking in READ_COMPLETE handler ===== */
#define CMD_QUEUE_DEPTH 8
static volatile uint8_t cmd_queue_buf[CMD_QUEUE_DEPTH][READ_BUF_SIZE];
static volatile uint32_t cmd_queue_len[CMD_QUEUE_DEPTH];
static volatile int cmd_q_head = 0;
static volatile int cmd_q_tail = 0;
static volatile int cmd_q_count = 0;

static bool enqueue_usb_command(const uint8_t *buf, uint32_t len)
{
    if (len == 0 || len > READ_BUF_SIZE) return false;
    if (cmd_q_count >= CMD_QUEUE_DEPTH) return false;
    int idx = cmd_q_tail;
    memcpy((void*)cmd_queue_buf[idx], buf, len);
    cmd_queue_len[idx] = len;
    cmd_q_tail = (cmd_q_tail + 1) % CMD_QUEUE_DEPTH;
    __DMB();
    cmd_q_count++;
    return true;
}

static bool dequeue_usb_command(uint8_t *out_buf, uint32_t *out_len)
{
    if (cmd_q_count <= 0) return false;
    int idx = cmd_q_head;
    uint32_t len = cmd_queue_len[idx];
    memcpy(out_buf, (const void*)cmd_queue_buf[idx], len);
    *out_len = len;
    cmd_q_head = (cmd_q_head + 1) % CMD_QUEUE_DEPTH;
    __DMB();
    cmd_q_count--;
    return true;
}


/* ===================== I2C helpers ===================== */
#ifndef I2C_TEST_REG8
#define I2C_TEST_REG8    (0x00U)
#endif
#ifndef I2C_TEST_REG16
#define I2C_TEST_REG16   (0x0000U)
#endif
#ifndef I2C_TEST_WRITE_VAL
#define I2C_TEST_WRITE_VAL (0xA5U)
#endif

#define I2C (g_i2c0_master)

static const char * err_to_str(fsp_err_t e)
{
    switch (e) {
    case FSP_SUCCESS:          return "OK";
    case FSP_ERR_ASSERTION:    return "ASSERT";
    case FSP_ERR_INVALID_ARGUMENT:return "ARG";
    case FSP_ERR_IN_USE:       return "IN_USE";
    case FSP_ERR_NOT_OPEN:     return "NOT_OPEN";
    case FSP_ERR_ALREADY_OPEN: return "ALREADY_OPEN";
    case FSP_ERR_ABORTED:      return "ABORTED";
    case FSP_ERR_TIMEOUT:      return "TIMEOUT";
    default:                   return "ERR";
    }
}

/* ==== Repeated-Start helper (mode switchable) ==== */
#define I2C_MODE_A 1

static fsp_err_t i2c_write_then_read(uint8_t const * wbuf, uint32_t wlen,
                                     uint8_t * rbuf, uint32_t rlen)
{
    fsp_err_t e;

    // ★ 関数開始時に全フラグクリア
    s_i2c_tx_done = false;
    s_i2c_rx_done = false;
    s_i2c_aborted = false;

    e = I2C.p_api->write(I2C.p_ctrl, (uint8_t *) wbuf, wlen, true);
    if (FSP_SUCCESS != e)
    {
        i2c_reset_flags();
        return e;
    }

    if (!i2c_wait_tx(500))
    {
        //bool tx_before = s_i2c_tx_done;  // ★診断用
        //bool ab_before = s_i2c_aborted;  // ★診断用

        fsp_err_t err = s_i2c_aborted ? FSP_ERR_ABORTED : FSP_ERR_TIMEOUT;
        i2c_reset_flags();

        // ★ バスリカバリー
        i2c_master_cfg_t cfg = *(const i2c_master_cfg_t *) I2C.p_cfg;
        cfg.slave = 0x29;  // ★ 明示的に VL53L0X アドレスを設定
        (void) I2C.p_api->close(I2C.p_ctrl);
        R_BSP_SoftwareDelay(100, BSP_DELAY_UNITS_MILLISECONDS);  // ★ 10ms → 50ms
        (void) I2C.p_api->open(I2C.p_ctrl, &cfg);
        R_BSP_SoftwareDelay(50, BSP_DELAY_UNITS_MILLISECONDS);  // ★ 追加：再初期化後の安定待ち

        return err;
    }

    R_BSP_SoftwareDelay(10U, BSP_DELAY_UNITS_MILLISECONDS);

    // ★ read前は何もクリアしない（関数開始時に既にクリア済み）

    e = I2C.p_api->read(I2C.p_ctrl, rbuf, rlen, true);
    if (FSP_SUCCESS != e)
    {
        i2c_reset_flags();
        return e;
    }

    if (!i2c_wait_rx(500))
    {
        fsp_err_t err = s_i2c_aborted ? FSP_ERR_ABORTED : FSP_ERR_TIMEOUT;
        i2c_reset_flags();

        // ★ バスリカバリー
        i2c_master_cfg_t cfg = *(const i2c_master_cfg_t *) I2C.p_cfg;

        (void) I2C.p_api->close(I2C.p_ctrl);
        R_BSP_SoftwareDelay(100, BSP_DELAY_UNITS_MILLISECONDS);  // ★ 10ms → 50ms
        (void) I2C.p_api->open(I2C.p_ctrl, &cfg);
        R_BSP_SoftwareDelay(50, BSP_DELAY_UNITS_MILLISECONDS);  // ★ 追加：再初期化後の安定待ち

        return err;
    }
    //i2c_reset_flags();  //
    return FSP_SUCCESS;
}

static fsp_err_t i2c_read_u8(uint8_t reg, uint8_t *p_val)
{
    uint8_t wbuf[1] = { reg };
    //s_i2c_aborted = false;  //
    return i2c_write_then_read(wbuf, 1, p_val, 1);
}
static fsp_err_t i2c_write_u8(uint8_t reg, uint8_t val)
{
    //s_i2c_tx_done = false;
    //s_i2c_aborted = false;     // ★
    i2c_reset_flags();

    uint8_t wbuf[2] = { reg, val };
    fsp_err_t e = I2C.p_api->write(I2C.p_ctrl, wbuf, sizeof(wbuf), true);
    if (FSP_SUCCESS != e) return e;
    if (!i2c_wait_tx(200))  return s_i2c_aborted ? FSP_ERR_ABORTED : FSP_ERR_TIMEOUT;  // ★
    i2c_reset_flags();
    return FSP_SUCCESS;
}
static fsp_err_t i2c_read16_u8(uint16_t reg16, uint8_t *p_val)
{
    uint8_t wbuf[2] = { (uint8_t)(reg16 >> 8), (uint8_t)(reg16 & 0xFFU) };
    return i2c_write_then_read(wbuf, 2, p_val, 1);
}
static fsp_err_t i2c_write16_u8(uint16_t reg16, uint8_t val)
{
    //s_i2c_tx_done = false;
    //s_i2c_aborted = false;      // ★
    i2c_reset_flags();

    uint8_t wbuf[3] = { (uint8_t)(reg16 >> 8), (uint8_t)(reg16 & 0xFFU), val };
    fsp_err_t e = I2C.p_api->write(I2C.p_ctrl, wbuf, sizeof(wbuf), true);
    if (FSP_SUCCESS != e) return e;
    if (!i2c_wait_tx(200))  return s_i2c_aborted ? FSP_ERR_ABORTED : FSP_ERR_TIMEOUT;  // ★
    i2c_reset_flags();
    return FSP_SUCCESS;
}

static void i2c_scan_narrow(void)
{
    char line[64];

    // すでに 0x29 で open されているので、レジスタ 0x00 を読むだけ
    uint8_t val = 0;
    fsp_err_t e = i2c_read_u8(0x00, &val);

    snprintf(line, sizeof(line), "I2C 0x29 reg0x00: %s val=0x%02X\r\n",
             err_to_str(e), val);
    (void) print_line_enqueue(line);
}
static void i2c_recover_reopen(void)
{
    i2c_master_cfg_t cfg = *(const i2c_master_cfg_t *) I2C.p_cfg;
    cfg.slave = 0x29;  // VL53L0X アドレス (7-bit)

    (void) I2C.p_api->close(I2C.p_ctrl);
    fsp_err_t e = I2C.p_api->open(I2C.p_ctrl, &cfg);

    char msg[64];
    snprintf(msg, sizeof(msg), "I2C reopen 0x29: %s\r\n", err_to_str(e));
    (void) print_line_enqueue(msg);
}

/* ===== I2C job state machine (non-blocking incremental processing) ===== */
typedef enum { JOB_NONE = 0, JOB_DUMP16, JOB_DUMP8, JOB_SCAN_NARROW, JOB_RECOVER_REOPEN } job_type_t;

static volatile job_type_t g_i2c_job = JOB_NONE;
static volatile uint16_t g_job_start16 = 0;
static volatile uint8_t  g_job_count = 0;
static volatile uint8_t  g_job_progress = 0;
static volatile int      g_i2c_job_op_state = 0; /* 0 idle,1 waiting tx,2 waiting rx */
static uint8_t           g_i2c_job_rbuf = 0;
static uint8_t           g_i2c_job_wbuf[3];

static void i2c_job_start_dump16(uint16_t start, uint8_t count)
{
    if (g_i2c_job != JOB_NONE) return; /* busy */
    if (count == 0 || count > 64) count = 16;
    g_job_start16 = start;
    g_job_count = count;
    g_job_progress = 0;
    g_i2c_job_op_state = 0;
    g_i2c_job = JOB_DUMP16;
}

static void i2c_job_start_dump8(uint8_t start, uint8_t count)
{
    if (g_i2c_job != JOB_NONE) return;
    if (count == 0 || count > 64) count = 16;
    g_job_start16 = (uint16_t)start; /* reuse fields */
    g_job_count = count;
    g_job_progress = 0;
    g_i2c_job_op_state = 0;
    g_i2c_job = JOB_DUMP8;
}

static void i2c_job_start_scan_narrow(void)
{
    if (g_i2c_job != JOB_NONE) return;
    g_i2c_job = JOB_SCAN_NARROW;
    g_i2c_job_op_state = 0;
}

static void i2c_job_start_reopen(void)
{
    if (g_i2c_job != JOB_NONE) return;
    g_i2c_job = JOB_RECOVER_REOPEN;
    g_i2c_job_op_state = 0;
}

static void i2c_job_step(void)
{
    if (g_i2c_job == JOB_NONE) return;

    /* Safety check: ensure I2C is initialized */
    if (!I2C.p_api || !I2C.p_ctrl || !I2C.p_cfg)
    {
        g_i2c_job = JOB_NONE;
        (void) print_line_enqueue("I2C ERR: not initialized\r\n");
        return;
    }

    fsp_err_t e;
    switch (g_i2c_job)
    {
    case JOB_DUMP16:
        {
            if (g_job_progress >= g_job_count)
            {
                g_i2c_job = JOB_NONE; return;
            }
            uint16_t reg = (uint16_t)(g_job_start16 + g_job_progress);

            if (g_i2c_job_op_state == 0)
            {
                /* prepare write of 2-byte reg address */
                g_i2c_job_wbuf[0] = (uint8_t)(reg >> 8);
                g_i2c_job_wbuf[1] = (uint8_t)(reg & 0xFFU);
                s_i2c_tx_done = false; s_i2c_rx_done = false; s_i2c_aborted = false;
                e = I2C.p_api->write(I2C.p_ctrl, g_i2c_job_wbuf, 2, true);
                if (FSP_SUCCESS != e)
                {
                    char msg[64]; snprintf(msg, sizeof(msg), "D %04X : write ERR %s\r\n", reg, err_to_str(e));
                    (void) print_line_enqueue(msg);
                    g_i2c_job = JOB_NONE; return;
                }
                g_i2c_job_op_state = 1; /* waiting tx */
                return;
            }
            else if (g_i2c_job_op_state == 1)
            {
                if (s_i2c_aborted)
                {
                    char msg[64]; snprintf(msg, sizeof(msg), "D %04X : ABORT\r\n", reg);
                    (void) print_line_enqueue(msg);
                    g_i2c_job = JOB_NONE; g_i2c_job_op_state = 0; return;
                }
                if (!s_i2c_tx_done) return; /* still waiting */

                /* start read of 1 byte */
                s_i2c_rx_done = false; s_i2c_aborted = false;
                e = I2C.p_api->read(I2C.p_ctrl, &g_i2c_job_rbuf, 1, true);
                if (FSP_SUCCESS != e)
                {
                    char msg[64]; snprintf(msg, sizeof(msg), "D %04X : read ERR %s\r\n", reg, err_to_str(e));
                    (void) print_line_enqueue(msg);
                    g_i2c_job = JOB_NONE; g_i2c_job_op_state = 0; return;
                }
                g_i2c_job_op_state = 2; return;
            }
            else if (g_i2c_job_op_state == 2)
            {
                if (s_i2c_aborted)
                {
                    char msg[64]; snprintf(msg, sizeof(msg), "D %04X : ABORT\r\n", reg);
                    (void) print_line_enqueue(msg);
                    g_i2c_job = JOB_NONE; g_i2c_job_op_state = 0; return;
                }
                if (!s_i2c_rx_done) return; /* still waiting */

                /* got value */
                char line[96]; snprintf(line, sizeof(line), "D %04X : OK val=%02X\r\n", reg, (unsigned)g_i2c_job_rbuf);
                (void) print_line_enqueue(line);
                g_job_progress++;
                g_i2c_job_op_state = 0; /* next reg */
                return;
            }
        }
        break;

    case JOB_DUMP8:
        {
            if (g_job_progress >= g_job_count)
            {
                g_i2c_job = JOB_NONE; return;
            }
            uint8_t reg = (uint8_t)(g_job_start16 + g_job_progress);

            if (g_i2c_job_op_state == 0)
            {
                /* write 1-byte reg */
                g_i2c_job_wbuf[0] = reg;
                s_i2c_tx_done = false; s_i2c_rx_done = false; s_i2c_aborted = false;
                e = I2C.p_api->write(I2C.p_ctrl, g_i2c_job_wbuf, 1, true);
                if (FSP_SUCCESS != e) { char msg[64]; snprintf(msg,sizeof(msg),"d %02X : write ERR %s\r\n", reg, err_to_str(e)); (void) print_line_enqueue(msg); g_i2c_job = JOB_NONE; return; }
                g_i2c_job_op_state = 1; return;
            }
            else if (g_i2c_job_op_state == 1)
            {
                if (s_i2c_aborted) { char msg[64]; snprintf(msg,sizeof(msg),"d %02X : ABORT\r\n", reg); (void) print_line_enqueue(msg); g_i2c_job = JOB_NONE; g_i2c_job_op_state = 0; return; }
                if (!s_i2c_tx_done) return;
                s_i2c_rx_done = false; s_i2c_aborted = false;
                e = I2C.p_api->read(I2C.p_ctrl, &g_i2c_job_rbuf, 1, true);
                if (FSP_SUCCESS != e) { char msg[64]; snprintf(msg,sizeof(msg),"d %02X : read ERR %s\r\n", reg, err_to_str(e)); (void) print_line_enqueue(msg); g_i2c_job = JOB_NONE; return; }
                g_i2c_job_op_state = 2; return;
            }
            else if (g_i2c_job_op_state == 2)
            {
                if (s_i2c_aborted) { char msg[64]; snprintf(msg,sizeof(msg),"d %02X : ABORT\r\n", reg); (void) print_line_enqueue(msg); g_i2c_job = JOB_NONE; g_i2c_job_op_state = 0; return; }
                if (!s_i2c_rx_done) return;
                char line[96]; snprintf(line,sizeof(line),"d %02X : OK val=%02X\r\n", reg, (unsigned)g_i2c_job_rbuf);
                (void) print_line_enqueue(line);
                g_job_progress++; g_i2c_job_op_state = 0; return;
            }
        }
        break;

    case JOB_SCAN_NARROW:
        {
            /* Single read of reg 0x00 at slave 0x29 - perform non-blocking write/read */
            if (g_i2c_job_op_state == 0)
            {
                uint8_t w = 0x00;
                s_i2c_tx_done = s_i2c_rx_done = s_i2c_aborted = false;
                e = I2C.p_api->write(I2C.p_ctrl, &w, 1, true);
                if (FSP_SUCCESS != e) { (void) print_line_enqueue("I2C scan write ERR\r\n"); g_i2c_job = JOB_NONE; return; }
                g_i2c_job_op_state = 1; return;
            }
            else if (g_i2c_job_op_state == 1)
            {
                if (s_i2c_aborted) { (void) print_line_enqueue("I2C scan ABORT\r\n"); g_i2c_job = JOB_NONE; g_i2c_job_op_state = 0; return; }
                if (!s_i2c_tx_done) return;
                s_i2c_rx_done = false; s_i2c_aborted = false;
                e = I2C.p_api->read(I2C.p_ctrl, &g_i2c_job_rbuf, 1, true);
                if (FSP_SUCCESS != e) { (void) print_line_enqueue("I2C scan read ERR\r\n"); g_i2c_job = JOB_NONE; return; }
                g_i2c_job_op_state = 2; return;
            }
            else if (g_i2c_job_op_state == 2)
            {
                if (s_i2c_aborted) { (void) print_line_enqueue("I2C scan ABORT\r\n"); g_i2c_job = JOB_NONE; g_i2c_job_op_state = 0; return; }
                if (!s_i2c_rx_done) return;
                char line[64]; snprintf(line, sizeof(line), "I2C 0x29 reg0x00: OK val=0x%02X\r\n", (unsigned)g_i2c_job_rbuf);
                (void) print_line_enqueue(line);
                g_i2c_job = JOB_NONE; g_i2c_job_op_state = 0; return;
            }
        }
        break;

    case JOB_RECOVER_REOPEN:
        {
            /* perform reopen synchronously but keep it quick */
            i2c_recover_reopen();
            g_i2c_job = JOB_NONE; g_i2c_job_op_state = 0; return;
        }
        break;

    default:
        g_i2c_job = JOB_NONE; g_i2c_job_op_state = 0; break;
    }
}

/* ===== hex helpers ===== */
static int hex_nib(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}
static int collect_hex(const uint8_t *buf, uint32_t len, uint8_t *out, uint32_t max)
{
    uint32_t n = 0;
    for (uint32_t i = 1; i < len && n < max; ++i) /* start after command char */
    {
        int h = hex_nib((char)buf[i]);
        if (h >= 0) out[n++] = (uint8_t)buf[i];
    }
    return (int)n;
}
static bool hex_to_u8(const uint8_t *hex2, uint8_t *val)
{
    int h1 = hex_nib((char)hex2[0]);
    int h2 = hex_nib((char)hex2[1]);
    if (h1 < 0 || h2 < 0) return false;
    *val = (uint8_t)((h1 << 4) | h2);
    return true;
}
static bool hex_to_u16(const uint8_t *hex4, uint16_t *val)
{
    uint8_t b0, b1;
    if (!hex_to_u8(hex4,     &b0)) return false;
    if (!hex_to_u8(hex4 + 2, &b1)) return false;
    *val = (uint16_t)((b0 << 8) | b1);
    return true;
}

/* ===== variable register operations ===== */
static void cmd_read8 (const uint8_t *buf, uint32_t len)
{
    // ★一時的に無効化：I2C API呼び出しでハードフォルト発生
    (void)buf; (void)len;
    (void) print_line_enqueue("r: DISABLED (I2C causes fault)\r\n");
    return;
    
    /* 元のコード（無効化中）
    uint8_t hex[2];
    int n = collect_hex(buf, len, hex, sizeof(hex));
    char msg[64];
        if (n < 2)
         {
             (void) print_line_enqueue("ERR: r needs 2 hex\r\n");
             return;
         }
    uint8_t reg;
        if (!hex_to_u8(hex, &reg))
         {
             (void) print_line_enqueue("ERR: r hex\r\n");
             return;
         }
    //s_i2c_tx_done = s_i2c_rx_done = false;
    uint8_t val = 0;
    fsp_err_t e = i2c_read_u8(reg, &val);
    snprintf(msg, sizeof(msg), "r%02X => %s val=%02X\r\n", reg, err_to_str(e), val);
    (void) print_line_enqueue(msg);
    */
}
static void cmd_write8(const uint8_t *buf, uint32_t len)
{
    uint8_t hex[4];
    int n = collect_hex(buf, len, hex, sizeof(hex));
    char msg[80];
        if (n < 4)
         {
             (void) print_line_enqueue("ERR: w needs 4 hex\r\n");
             return;
         }
    uint8_t reg, val;
     if (!hex_to_u8(hex, &reg) || !hex_to_u8(hex + 2, &val))
      {
          (void) print_line_enqueue("ERR: w hex\r\n");
          return;
      }
    //s_i2c_tx_done = s_i2c_rx_done = false;
    fsp_err_t ew = i2c_write_u8(reg, val);
    uint8_t vr = 0;
    fsp_err_t er = i2c_read_u8(reg, &vr);
    snprintf(msg, sizeof(msg), "w%02X=%02X => W:%s, R:%s val=%02X\r\n", reg, val, err_to_str(ew), err_to_str(er), vr);
    (void) print_line_enqueue(msg);
}
static void cmd_read16(const uint8_t *buf, uint32_t len)
{
    // ★一時的に無効化：I2C API呼び出しでハードフォルト発生
    (void)buf; (void)len;
    (void) print_line_enqueue("R: DISABLED (I2C causes fault)\r\n");
    return;
    
    /* 元のコード（無効化中）
    uint8_t hex[4];
    int n = collect_hex(buf, len, hex, sizeof(hex));
    char msg[64];
     if (n < 4)
      {
          (void) print_line_enqueue("ERR: R needs 4 hex\r\n");
          return;
      }
    uint16_t reg;
     if (!hex_to_u16(hex, &reg))
      {
          (void) print_line_enqueue("ERR: R hex\r\n");
          return;
      }
    //s_i2c_tx_done = s_i2c_rx_done = false;
    uint8_t val = 0;
    fsp_err_t e = i2c_read16_u8(reg, &val);
    snprintf(msg, sizeof(msg), "R%04X => %s val=%02X\r\n", reg, err_to_str(e), val);
    (void) print_line_enqueue(msg);
    */
}
static void cmd_write16(const uint8_t *buf, uint32_t len)
{
    uint8_t hex[6];
    int n = collect_hex(buf, len, hex, sizeof(hex));
    char msg[80];
    if (n < 6)
    {
        (void) print_line_enqueue("ERR: W needs 6 hex\r\n");
        return;
    }
    uint16_t reg; uint8_t val;
    if (!hex_to_u16(hex, &reg) || !hex_to_u8(hex + 4, &val))
    {
        (void) print_line_enqueue("ERR: W hex\r\n");
        return;
    }
    //s_i2c_tx_done = s_i2c_rx_done = false;
    fsp_err_t ew = i2c_write16_u8(reg, val);
    uint8_t vr = 0;
    fsp_err_t er = i2c_read16_u8(reg, &vr);
    snprintf(msg, sizeof(msg), "W%04X=%02X => W:%s, R:%s val=%02X\r\n",
            reg, val, err_to_str(ew), err_to_str(er), vr);
    (void) print_line_enqueue(msg);
}
static void cmd_dump8(const uint8_t *buf, uint32_t len)
{
    uint8_t hex[4]; int n = collect_hex(buf, len, hex, sizeof(hex));
    uint8_t start = 0x00, count = 16;
    char line[96];
    if (n >= 2)
    {
        (void) hex_to_u8(hex, &start);
    }
    if (n >= 4)
    {
        (void) hex_to_u8(hex + 2, &count);
    }
    if (count == 0 || count > 64) count = 16;
    uint8_t val;
    for (uint8_t i = 0; i < count; ++i)
    {
        uint8_t reg = (uint8_t)(start + i);
        //s_i2c_tx_done = s_i2c_rx_done = false;
        fsp_err_t e = i2c_read_u8(reg, &val);
        snprintf(line, sizeof(line), "d %02X : %s val=%02X\r\n",
                reg, err_to_str(e), val);
        (void) print_line_enqueue(line);
    }
}
static void cmd_dump16(const uint8_t *buf, uint32_t len)
{
    uint8_t hex[6];
    int n = collect_hex(buf, len, hex, sizeof(hex));
    uint16_t start = 0x0000; uint8_t count = 16;
    char line[96];
    if (n >= 4)
    {
        (void) hex_to_u16(hex, &start);
    }
    if (n >= 6)
    {
        (void) hex_to_u8(hex + 4, &count);
    }
    if (count == 0 || count > 64) count = 16;
    uint8_t val;
    for (uint8_t i = 0; i < count; ++i)
    {
        uint16_t reg = (uint16_t)(start + i);
        //s_i2c_tx_done = s_i2c_rx_done = false;
        fsp_err_t e = i2c_read16_u8(reg, &val);
        snprintf(line, sizeof(line), "D %04X : %s val=%02X\r\n",
                reg, err_to_str(e), val);
        (void) print_line_enqueue(line);
    }
}


/* ===================== USB command handling ===================== */
static void handle_usb_command_buffer(const uint8_t *buf, uint32_t len)
{
    if (len == 0U) return;
    uint8_t ch = buf[0];

    switch (ch)
    {
    /* fixed legacy commands */
    case '1': (void) print_line_enqueue(hellow1); break;
    case '2': (void) print_line_enqueue(hellow2); break;
    case '\r': (void) print_line_enqueue(hellow3); break;
        case '3': (void) print_line_enqueue(msg_sw1_bracket); speed_up();   break;
        case '4': (void) print_line_enqueue(msg_sw2_bracket); slow_down();  break;
        case '5': (void) print_line_enqueue(msg_led_bracket);  led_on(); g_led_is_on = true; break;

    /* variable register commands */
    case 'r': cmd_read8 (buf, len); break;
    case 'w': cmd_write8(buf, len); break;
    case 'R': cmd_read16(buf, len); break;
    case 'W': cmd_write16(buf, len); break;
    case 'd':
    {
        uint8_t hex[4]; int n = collect_hex(buf, len, hex, sizeof(hex));
        uint8_t start = 0x00, count = 16;
        if (n >= 2) { (void) hex_to_u8(hex, &start); }
        if (n >= 4) { (void) hex_to_u8(hex + 2, &count); }
        if (g_i2c_job == JOB_NONE)
        {
            i2c_job_start_dump8(start, count);
            (void) print_line_enqueue("I2C JOB STARTED\r\n");
        }
        else
        {
            (void) print_line_enqueue("I2C BUSY\r\n");
        }
        break;
    }
    case 'D':
    {
        uint8_t hex[6]; int n = collect_hex(buf, len, hex, sizeof(hex));
        uint16_t start = 0x0000; uint8_t count = 16;
        if (n >= 4) { (void) hex_to_u16(hex, &start); }
        if (n >= 6) { (void) hex_to_u8(hex + 4, &count); }
        if (g_i2c_job == JOB_NONE) { i2c_job_start_dump16(start, count); }
        else { (void) print_line_blocking("I2C BUSY\r\n"); }
        break;
    }

    /* scan / reopen (now non-blocking jobs) */
    case 'S':
        if (g_i2c_job == JOB_NONE) i2c_job_start_scan_narrow(); else (void) print_line_blocking("I2C BUSY\r\n");
        break;
    case 'x':
        if (g_i2c_job == JOB_NONE) i2c_job_start_reopen(); else (void) print_line_blocking("I2C BUSY\r\n");
        break;

    case 'g':   /* GPIO I2C line check */
        i2c_line_check_gpio();
        break;
    case 'c':  // ★新規コマンド：カウンタ表示
    {
        char msg[96];
        snprintf(msg, sizeof(msg),
                 "I2C: TX=%lu RX=%lu ABORT=%lu\r\n",
                 (unsigned long)s_i2c_tx_count,
                 (unsigned long)s_i2c_rx_count,
                 (unsigned long)s_i2c_abort_count);
        print_line_blocking(msg);
        break;
    }


    default:
    {
        char msg[32]; int n = snprintf(msg, sizeof(msg), "INPUT= %c\r\n", (char) ch);
        if (n > 0) (void) print_line_blocking(msg);
        break;
    }
    }
}

static void handle_usb_input(uint8_t *buf, uint32_t len)
{
    if (len == 0U) return;
    /* support multi-char commands */
    handle_usb_command_buffer(buf, len);
}

/* ===== startup blink ===== */
static void led_blink_200ms_once_nb(void)
{
    switch (s_blink_state)
    {
    case BLINK_IDLE:
        led_on(); s_deadline_ms = g_ms_tick + 200;
        s_blink_state = BLINK_ON;
        break;
    case BLINK_ON:
        if ((int32_t)(g_ms_tick - s_deadline_ms) >= 0)
        {
            led_off(); s_deadline_ms = g_ms_tick + 200;
             s_blink_state = BLINK_OFF;
        }
        break;
    case BLINK_OFF:
        if ((int32_t)(g_ms_tick - s_deadline_ms) >= 0)
        {
            s_blink_state = BLINK_IDLE;
        }
        break;
    default:
        s_blink_state = BLINK_IDLE; break;
    }
}
static void startup_alive_3s(void)
{
    uint32_t start = g_ms_tick;
    s_blink_state = BLINK_IDLE;
    while ((int32_t)(g_ms_tick - start) < 3000)
    {
        led_blink_200ms_once_nb();
        __NOP();
    }
    led_off();
}

void hal_entry(void)
{
    fsp_err_t err = FSP_SUCCESS;
    usb_event_info_t event_info = (usb_event_info_t){0};
    usb_status_t      usb_event  = (usb_status_t) 0;

    R_IOPORT_PinCfg(&g_ioport_ctrl, LED_USB,
            (uint32_t)(IOPORT_CFG_PORT_DIRECTION_OUTPUT |
                       IOPORT_CFG_PORT_OUTPUT_LOW));
    led_off();
    R_IOPORT_PinCfg(&g_ioport_ctrl, SW1_PIN,
            (uint32_t)(IOPORT_CFG_PORT_DIRECTION_INPUT |
                       IOPORT_CFG_PULLUP_ENABLE));
    R_IOPORT_PinCfg(&g_ioport_ctrl, SW2_PIN,
            (uint32_t)(IOPORT_CFG_PORT_DIRECTION_INPUT |
                       IOPORT_CFG_PULLUP_ENABLE));

    g_period_idx = 3;
    err = g_timer0.p_api->open (g_timer0.p_ctrl, g_timer0.p_cfg);
    if (FSP_SUCCESS != err)
    {
        while (1) { led_on();
                     R_BSP_SoftwareDelay(200,BSP_DELAY_UNITS_MILLISECONDS);
                     led_off();
                     R_BSP_SoftwareDelay(200, BSP_DELAY_UNITS_MILLISECONDS);
                   }
    }
    apply_current_period();
    err = g_timer0.p_api->start(g_timer0.p_ctrl);
    if (FSP_SUCCESS != err)
    {
        while (1) { led_on();
                     R_BSP_SoftwareDelay(200, BSP_DELAY_UNITS_MILLISECONDS);
                     led_off();
                     R_BSP_SoftwareDelay(200, BSP_DELAY_UNITS_MILLISECONDS);
                   }
     }

    extern const timer_instance_t g_agt_ms;
    err = g_agt_ms.p_api->open (g_agt_ms.p_ctrl, g_agt_ms.p_cfg);
    if (FSP_SUCCESS != err)
    {
        while (1) { led_on();
                     R_BSP_SoftwareDelay(200, BSP_DELAY_UNITS_MILLISECONDS);
                     led_off();
                     R_BSP_SoftwareDelay(200, BSP_DELAY_UNITS_MILLISECONDS);
                   }
     }
    err = g_agt_ms.p_api->start(g_agt_ms.p_ctrl);
    if (FSP_SUCCESS != err)
    {
        while (1) { led_on();
                     R_BSP_SoftwareDelay(200, BSP_DELAY_UNITS_MILLISECONDS);
                     led_off();
                     R_BSP_SoftwareDelay(200, BSP_DELAY_UNITS_MILLISECONDS);
                   }
    }

    sw1_debounce_until_ms = 0; sw2_debounce_until_ms = 0;
    startup_alive_3s();

    err = R_USB_Open(&g_basic0_ctrl, &g_basic0_cfg);
    if (FSP_SUCCESS != err)
    {
        while (1) { led_on();
                      R_BSP_SoftwareDelay(200, BSP_DELAY_UNITS_MILLISECONDS);
                      led_off();
                      R_BSP_SoftwareDelay(200, BSP_DELAY_UNITS_MILLISECONDS);
                  }
    }

       extern const i2c_master_instance_t g_i2c0_master;
        err = g_i2c0_master.p_api->open(g_i2c0_master.p_ctrl, g_i2c0_master.p_cfg);
        if (FSP_SUCCESS != err)
        {
            // I2C open 失敗時のエラー処理
            while (1)
            {
                R_IOPORT_PinWrite(&g_ioport_ctrl, LED_USB, BSP_IO_LEVEL_HIGH);
                R_BSP_SoftwareDelay(100, BSP_DELAY_UNITS_MILLISECONDS);
                R_IOPORT_PinWrite(&g_ioport_ctrl, LED_USB, BSP_IO_LEVEL_LOW);
                R_BSP_SoftwareDelay(100, BSP_DELAY_UNITS_MILLISECONDS);
            }
        }

        // ★ VL53L0X (0x29) 用に再設定
        {
            const i2c_master_cfg_t * orig = (const i2c_master_cfg_t *) g_i2c0_master.p_cfg;
            i2c_master_cfg_t cfg = *orig;
            cfg.slave = 0x29;  // VL53L0X のデフォルトアドレス (7-bit)

            (void) g_i2c0_master.p_api->close(g_i2c0_master.p_ctrl);
            err = g_i2c0_master.p_api->open(g_i2c0_master.p_ctrl, &cfg);

            if (FSP_SUCCESS != err)
            {
                // error: LED blink
                while (1)
                {
                    R_IOPORT_PinWrite(&g_ioport_ctrl, LED_USB, BSP_IO_LEVEL_HIGH);
                    R_BSP_SoftwareDelay(200, BSP_DELAY_UNITS_MILLISECONDS);
                    R_IOPORT_PinWrite(&g_ioport_ctrl, LED_USB, BSP_IO_LEVEL_LOW);
                    R_BSP_SoftwareDelay(200, BSP_DELAY_UNITS_MILLISECONDS);
                }
            }
        }

        // ★ VL53L0X Model ID 確認（USB接続前に実行、結果は保存）
        {
            // デバイス起動待ち (データシート推奨)
            R_BSP_SoftwareDelay(10, BSP_DELAY_UNITS_MILLISECONDS);
            
            fsp_err_t e = i2c_read16_u8(0x00C0, &g_vl53l0x_model_id);
            g_vl53l0x_read_ok = (e == FSP_SUCCESS);  // ★ 成功時にtrue
            g_vl53l0x_checked = true;
        }


    while (true)
    {
        bsp_io_level_t sw1, sw2;
        g_ioport.p_api->pinRead(&g_ioport_ctrl, SW1_PIN, &sw1);
        g_ioport.p_api->pinRead(&g_ioport_ctrl, SW2_PIN, &sw2);

        if ((sw1 == BSP_IO_LEVEL_LOW) && (g_last_sw1 == BSP_IO_LEVEL_HIGH))
        {
            if (g_ms_tick >= sw1_debounce_until_ms)
            {
                speed_up();
                sw1_debounce_until_ms = g_ms_tick + 20;
            }
        }
        if ((sw2 == BSP_IO_LEVEL_LOW) && (g_last_sw2 == BSP_IO_LEVEL_HIGH))
        {
            if (g_ms_tick >= sw2_debounce_until_ms)
            {
                slow_down();
                sw2_debounce_until_ms = g_ms_tick + 20;
            }
        }
        g_last_sw1 = sw1; g_last_sw2 = sw2;

        err = R_USB_EventGet(&event_info, &usb_event);
        if (FSP_SUCCESS != err) { /* continue */ }

        switch (usb_event)
        {
        case USB_STATUS_CONFIGURED:
            err = R_USB_Read(&g_basic0_ctrl, g_buf, READ_BUF_SIZE, USB_CLASS_PCDC);
            g_usb_attached = true;
            g_usb_write_complete = true;
            g_led_status_sent = false;
            g_period_idx = 5; apply_current_period();
            
            // ★ USB接続確立後に起動時メッセージ送信
            {
                const i2c_master_cfg_t *cfg = (const i2c_master_cfg_t *) g_i2c0_master.p_cfg;
                char msg[80];
                snprintf(msg, sizeof(msg), "I2C cfg slave=0x%02X\r\n", (unsigned)cfg->slave);
                (void) print_line_enqueue(msg);
                
                // VL53L0X確認結果表示
                if (g_vl53l0x_checked)
                {
                    if (g_vl53l0x_read_ok)
                    {
                        if (g_vl53l0x_model_id == 0xEE)
                        {
                            snprintf(msg, sizeof(msg), "VL53L0X Model ID: OK (0x%02X)\r\n", g_vl53l0x_model_id);
                        }
                        else
                        {
                            snprintf(msg, sizeof(msg), "VL53L0X Model ID: NG (0x%02X, expect 0xEE)\r\n", g_vl53l0x_model_id);
                        }
                    }
                    else
                    {
                        snprintf(msg, sizeof(msg), "VL53L0X Model ID: Read FAILED\r\n");
                    }
                    (void) print_line_enqueue(msg);
                }
            }
            break;

        case USB_STATUS_READ_COMPLETE:
            if (g_usb_attached)
            {
                led_flash_fast_once();
                uint32_t rx_len = event_info.data_size;
                if (rx_len > READ_BUF_SIZE) rx_len = READ_BUF_SIZE;
                /* Enqueue received data and request next read quickly. Processing is
                 * done later in the main loop to avoid long blocking inside this
                 * USB event handling path. */
                (void) enqueue_usb_command(g_buf, rx_len);
                (void) R_USB_Read(&g_basic0_ctrl, g_buf, READ_BUF_SIZE, USB_CLASS_PCDC);
            }
            break;

        case USB_STATUS_REQUEST:
        {
            uint16_t req16 = (uint16_t)(event_info.setup.request_type & USB_BREQUEST);
            if (USB_PCDC_SET_LINE_CODING == req16)
            {
                (void) R_USB_PeriControlDataGet(&g_basic0_ctrl,
                                                (uint8_t *)&g_line_coding, LINE_CODING_LENGTH);
            }
            else if (USB_PCDC_GET_LINE_CODING == req16)
            {
                (void) R_USB_PeriControlDataSet(&g_basic0_ctrl,
                                                (uint8_t *)&g_line_coding, LINE_CODING_LENGTH);
            }
            else if (USB_PCDC_SET_CONTROL_LINE_STATE == req16)
            {
                (void) R_USB_PeriControlStatusSet(&g_basic0_ctrl, USB_SETUP_STATUS_ACK);
            }
            break;
        }

        case USB_STATUS_WRITE_COMPLETE:
            g_usb_write_complete = true; led_flash_fast_once();
            /* if we have a pending outgoing message, send it now */
            if (pending_valid && g_usb_write_complete)
            {
                /* start write */
                pending_valid = false;
                g_usb_write_complete = false;
                (void) R_USB_Write(&g_basic0_ctrl, (uint8_t *) pending_msg, pending_len, USB_CLASS_PCDC);
            }
            break;

        case USB_STATUS_DETACH:
        case USB_STATUS_SUSPEND:
            g_usb_attached = false;
            g_usb_write_complete = false;
            g_led_status_sent = false;
            memset(g_buf, 0, sizeof(g_buf));
            g_period_idx = 3;
            apply_current_period();
            break;

        case USB_STATUS_RESUME:
            g_usb_attached = true;
            break;

        default:
            break;
        }

        /* Process at most one queued USB command per main-loop iteration to
         * keep the event loop responsive while still handling commands. */
        if (!g_overlay_active)
        {
            uint8_t local_cmd_buf[READ_BUF_SIZE];
            uint32_t local_cmd_len = 0;
            if (dequeue_usb_command(local_cmd_buf, &local_cmd_len))
            {
                handle_usb_input(local_cmd_buf, local_cmd_len);
            }
        }

        /* step any pending non-blocking I2C job */
        // i2c_job_step();  // ★I2C API呼び出しでハードフォルト発生のため無効化

        if (!g_overlay_active && g_gpt_irq_fired)
        {
            static uint32_t last = 0U;
            if (g_gpt_irq_count != last)
            {
                last = g_gpt_irq_count; led_toggle();
            }
        }
        __NOP();
    }
}

/* WarmStart is defined in src/hal_warmstart.c */



