
/***********************************************************************************************************************
 * File Name : r_usb_pcdc_descriptor.c
 * Description : USB PCDC (CDC-ACM) Descriptor definition for RA4M1 (FSP 6.x)
 *
 * このファイルは、USBデスクリプタ（Device／Configuration／Interface／Endpoint／String）を
 * バイナリ列で定義します。PCが Enumeration（列挙）時にこれらを読み取って、CDC-ACMとして認識します。
 ***********************************************************************************************************************/

#include <r_usb_basic.h>
#include <r_usb_basic_api.h>
#include "r_usb_basic_cfg.h"

/* ▼ User設定のVID/PID（Windowsキャッシュ回避や既存ドライバとの衝突回避で変更する場合あり） */
#ifndef USB_VENDORID
#define USB_VENDORID (0x045BU) /* Renesas */
#endif
#ifndef USB_PRODUCTID
#define USB_PRODUCTID (0x5310U) /* 任意：サンプル既定。Windowsキャッシュ回避時は一時変更可 */
#endif

/* ▼ USB関連の定数（FSP準拠） */
#define USB_BCDNUM   (0x0200U) /* USB 2.00 */
#define USB_RELEASE  (0x0200U) /* Device release number */
#define USB_DCPMAXP  (64U)     /* EP0(Control EP) MaxPacketSize（FS=64B） */
#define USB_CONFIGNUM (1U)     /* Number of configurations */

#define USB_PCDC_CS_INTERFACE                     (0x24U)
#define USB_PCDC_DT_SUBTYPE_HEADER_FUNC           (0x00U)
#define USB_PCDC_DT_SUBTYPE_CALL_MANAGE_FUNC      (0x01U)
#define USB_PCDC_DT_SUBTYPE_ABSTRACT_CTR_MANAGE_FUNC (0x02U)
#define USB_PCDC_DT_SUBTYPE_UNION_FUNC            (0x06U)

#define USB_PCDC_CLASS_SUBCLASS_CODE_ABS_CTR_MDL  (0x02U) /* Abstract Control Model */
#define USB_PCDC_BCD_CDC                          (0x0110U) /* CDC Spec */

#define USB_PCDC_QD_LEN   (10U) /* Device Qualifier length */
#define USB_PCDC_CD1_LEN  (67U) /* Configuration tree total length（FS/HS共通） */

/* ▼ String Descriptor の長さ（UNICODE、1文字=2バイト） */
#define STRING_DESCRIPTOR0_LEN (4U)   /* LANGID (0x0409) */
#define STRING_DESCRIPTOR1_LEN (16U)  /* Manufacturer "RENESAS" */
#define STRING_DESCRIPTOR2_LEN (44U)  /* Product "CDC USB Demonstration" */
#define STRING_DESCRIPTOR3_LEN (46U)  /* iInterface "Communications Devices" */
#define STRING_DESCRIPTOR4_LEN (22U)  /* FS "Full-Speed" */
#define STRING_DESCRIPTOR5_LEN (18U)  /* HS "Hi-Speed" */
#define STRING_DESCRIPTOR6_LEN (28U)  /* Serial "000000000001" */
#define NUM_STRING_DESCRIPTOR  (7U)

/* ▼ ヘルパ（2バイト分割のためのマスク、FSのBulk wMaxPacketSize=64B） */
#define USB_UCHAR_MAX                 (0xFFU)
#define USB_W_TOTAL_LENGTH_MASK       (256U)
#define USB_W_MAX_PACKET_SIZE_MASK    (64U)

/* ===================== Standard Device Descriptor ===========================
 * USBデバイスの最上位属性。CDC-ACMとしてのクラス／サブクラス／プロトコル、VID/PID、EP0のサイズなど。
 * PCはまずここを読み、次に Configuration Descriptor を辿ってIF/EP構成を理解します。
 * ========================================================================== */
uint8_t g_apl_device[USB_DD_BLENGTH + (USB_DD_BLENGTH % 2)] =
{
    USB_DD_BLENGTH,                    /* 0: bLength */
    USB_DT_DEVICE,                     /* 1: bDescriptorType (Device) */
    (USB_BCDNUM & (uint8_t) USB_UCHAR_MAX),                         /* 2: bcdUSB (L) */
    (((uint8_t)(USB_BCDNUM >> 8)) & (uint8_t) USB_UCHAR_MAX),       /* 3: bcdUSB (H) */
    USB_IFCLS_CDCC,                    /* 4: bDeviceClass = 0x02 (CDC) */
    0x02,                              /* 5: bDeviceSubClass = 0x02 (ACM) */
    0x01,                              /* 6: bDeviceProtocol = 0x01 (AT cmds) */
    (uint8_t) USB_DCPMAXP,             /* 7: bMaxPacketSize0 (EP0=64) */
    (USB_VENDORID & (uint8_t) USB_UCHAR_MAX),                       /* 8: idVendor (L) */
    (((uint8_t)(USB_VENDORID >> 8)) & (uint8_t) USB_UCHAR_MAX),     /* 9: idVendor (H) */
    (USB_PRODUCTID & (uint8_t) USB_UCHAR_MAX),                      /*10: idProduct (L) */
    (((uint8_t)(USB_PRODUCTID >> 8)) & (uint8_t) USB_UCHAR_MAX),    /*11: idProduct (H) */
    (USB_RELEASE & (uint8_t) USB_UCHAR_MAX),                        /*12: bcdDevice (L) */
    (((uint8_t)(USB_RELEASE >> 8)) & (uint8_t) USB_UCHAR_MAX),      /*13: bcdDevice (H) */
    1,                                 /*14: iManufacturer (String#1) */
    2,                                 /*15: iProduct      (String#2) */
    6,                                 /*16: iSerialNumber (String#6) */
    USB_CONFIGNUM                      /*17: bNumConfigurations (1) */
};

/* ===================== Device Qualifier Descriptor ==========================
 * HSとFSの互換情報。RA4M1はFSのみだが、FSP上はHS側の木も用意されることがある。
 * ========================================================================== */
uint8_t g_apl_qualifier_descriptor[USB_PCDC_QD_LEN + (USB_PCDC_QD_LEN % 2)] =
{
    USB_PCDC_QD_LEN,                   /* 0: bLength */
    USB_DT_DEVICE_QUALIFIER,           /* 1: bDescriptorType */
    (USB_BCDNUM & (uint8_t) USB_UCHAR_MAX),                         /* 2: bcdUSB (L) */
    (((uint8_t)(USB_BCDNUM >> 8)) & (uint8_t) USB_UCHAR_MAX),       /* 3: bcdUSB (H) */
    0x02,                              /* 4: bDeviceClass (CDC) */
    0x02,                              /* 5: bDeviceSubClass (ACM) */
    0x01,                              /* 6: bDeviceProtocol (AT) */
    (uint8_t) USB_DCPMAXP,             /* 7: bMaxPacketSize0 */
    USB_CONFIGNUM,                     /* 8: bNumConfigurations */
    0                                  /* 9: bReserved */
};

/* ===================== Configuration (Full-Speed) ===========================
 * Comm IF(#0, INT IN EP3) + Data IF(#1, BULK IN EP1 / BULK OUT EP2)
 * CDC ACMの機能ディスクリプタは Comm IF 内に配置（Header/ACM/Union/Call Management）。
 * ========================================================================== */
uint8_t g_apl_configuration[USB_PCDC_CD1_LEN + (USB_PCDC_CD1_LEN % 2)] =
{
    /* ---- Configuration Descriptor (tree root) ---- */
    USB_CD_BLENGTH,                    /* 0: bLength */
    USB_SOFT_CHANGE,                   /* 1: bDescriptorType (FSP macro) */
    (USB_PCDC_CD1_LEN % USB_W_TOTAL_LENGTH_MASK),  /* 2: wTotalLength (L) */
    (USB_PCDC_CD1_LEN / USB_W_TOTAL_LENGTH_MASK),  /* 3: wTotalLength (H) */
    2,                                 /* 4: bNumInterfaces (Comm, Data) */
    1,                                 /* 5: bConfigurationValue */
    0,                                 /* 6: iConfiguration */
    USB_CF_RESERVED | USB_CF_SELFP,    /* 7: bmAttributes (Self Powered) */
    (10 / 2),                          /* 8: bMaxPower (=10mA in 2mA units) */

    /* ---- Interface 0: Communications Class (CDC ACM), 1EP INT IN ---- */
    USB_ID_BLENGTH,                    /* 0: bLength */
    USB_DT_INTERFACE,                  /* 1: bDescriptorType */
    0,                                 /* 2: bInterfaceNumber (#0) */
    0,                                 /* 3: bAlternateSetting */
    1,                                 /* 4: bNumEndpoints (INT IN only) */
    USB_IFCLS_CDCC,                    /* 5: bInterfaceClass (CDC) */
    USB_PCDC_CLASS_SUBCLASS_CODE_ABS_CTR_MDL, /* 6: bInterfaceSubClass (ACM) */
    1,                                 /* 7: bInterfaceProtocol (AT cmds) */
    0,                                 /* 8: iInterface */

    /* CDC Header Functional Descriptor */
    5,                                 /* 0: bLength */
    USB_PCDC_CS_INTERFACE,             /* 1: bDescriptorType (CS_INTERFACE) */
    USB_PCDC_DT_SUBTYPE_HEADER_FUNC,   /* 2: bDescriptorSubtype (Header) */
    (USB_PCDC_BCD_CDC % USB_W_TOTAL_LENGTH_MASK), /* 3: bcdCDC (L) */
    (USB_PCDC_BCD_CDC / USB_W_TOTAL_LENGTH_MASK), /* 4: bcdCDC (H) */

    /* Abstract Control Management Functional Descriptor */
    4,                                 /* 0: bLength */
    USB_PCDC_CS_INTERFACE,             /* 1: bDescriptorType (CS_INTERFACE) */
    USB_PCDC_DT_SUBTYPE_ABSTRACT_CTR_MANAGE_FUNC, /* 2: Subtype */
    0x02,                              /* 3: bmCapabilities */

    /* Union Functional Descriptor (Master IF=0, Slave IF=1) */
    5,                                 /* 0: bLength */
    USB_PCDC_CS_INTERFACE,             /* 1: bDescriptorType (CS_INTERFACE) */
    USB_PCDC_DT_SUBTYPE_UNION_FUNC,    /* 2: Subtype */
    0,                                 /* 3: bMasterInterface (IF#0) */
    1,                                 /* 4: bSlaveInterface0 (IF#1) */

    /* Call Management Functional Descriptor (uses Data IF#1) */
    5,                                 /* 0: bLength */
    USB_PCDC_CS_INTERFACE,             /* 1: bDescriptorType (CS_INTERFACE) */
    USB_PCDC_DT_SUBTYPE_CALL_MANAGE_FUNC, /* 2: Subtype */
    0x03,                              /* 3: bmCapabilities (D1/D0 set) */
    1,                                 /* 4: bDataInterface (IF#1) */

    /* Endpoint Descriptor: Interrupt IN (EP3)  */
    7,                                 /* 0: bLength */
    USB_DT_ENDPOINT,                   /* 1: bDescriptorType */
    (USB_EP_IN | USB_EP3),             /* 2: bEndpointAddress (EP3 IN) */
    USB_EP_INT,                        /* 3: bmAttributes (Interrupt) */
    16,                                /* 4: wMaxPacketSize (L) = 16B */
    0,                                 /* 5: wMaxPacketSize (H) */
    0x10,                              /* 6: bInterval */

    /* ---- Interface 1: Data Class, 2EP (Bulk IN EP1, Bulk OUT EP2) ---- */
    USB_ID_BLENGTH,                    /* 0: bLength */
    USB_DT_INTERFACE,                  /* 1: bDescriptorType */
    1,                                 /* 2: bInterfaceNumber (#1) */
    0,                                 /* 3: bAlternateSetting */
    2,                                 /* 4: bNumEndpoints (Bulk IN/OUT) */
    USB_IFCLS_CDCD,                    /* 5: bInterfaceClass (Data) */
    0,                                 /* 6: bInterfaceSubClass */
    0,                                 /* 7: bInterfaceProtocol */
    0,                                 /* 8: iInterface */

    /* Endpoint: Bulk IN (EP1) */
    USB_ED_BLENGTH,                    /* 0: bLength */
    USB_DT_ENDPOINT,                   /* 1: bDescriptorType */
    (USB_EP_IN | USB_EP1),             /* 2: bEndpointAddress (EP1 IN) */
    USB_EP_BULK,                       /* 3: bmAttributes (Bulk) */
    USB_W_MAX_PACKET_SIZE_MASK,        /* 4: wMaxPacketSize (L) = 64B */
    0,                                 /* 5: wMaxPacketSize (H) */
    0,                                 /* 6: bInterval */

    /* Endpoint: Bulk OUT (EP2) */
    USB_ED_BLENGTH,                    /* 0: bLength */
    USB_DT_ENDPOINT,                   /* 1: bDescriptorType */
    (USB_EP_OUT | USB_EP2),            /* 2: bEndpointAddress (EP2 OUT) */
    USB_EP_BULK,                       /* 3: bmAttributes (Bulk) */
    USB_W_MAX_PACKET_SIZE_MASK,        /* 4: wMaxPacketSize (L) = 64B */
    0,                                 /* 5: wMaxPacketSize (H) */
    0                                  /* 6: bInterval */
};

/* ===================== Configuration (High-Speed) ===========================
 * 互換用（RA4M1はFSのみだが、FSPのテンプレートではHS木も定義される）。
 * HSではBulkのwMaxPacketSizeが512B（0x0200）になる点に注意。
 * ========================================================================== */
uint8_t g_apl_hs_configuration[USB_PCDC_CD1_LEN + (USB_PCDC_CD1_LEN % 2)] =
{
    /* Configuration Descriptor (HS) …以下、FSに準じて省略説明（各要素名は同様） */
    9, USB_SOFT_CHANGE,
    (USB_PCDC_CD1_LEN % USB_W_TOTAL_LENGTH_MASK),
    (USB_PCDC_CD1_LEN / USB_W_TOTAL_LENGTH_MASK),
    2, 1, 0,
    USB_CF_RESERVED | USB_CF_SELFP,
    (10 / 2),

    /* IF0: CDC ACM + Functional Descriptors */
    9, USB_DT_INTERFACE, 0, 0, 1,
    USB_IFCLS_CDCC, USB_PCDC_CLASS_SUBCLASS_CODE_ABS_CTR_MDL, 1, 0,
    5, USB_PCDC_CS_INTERFACE, USB_PCDC_DT_SUBTYPE_HEADER_FUNC,
    (USB_PCDC_BCD_CDC % USB_W_TOTAL_LENGTH_MASK),
    (USB_PCDC_BCD_CDC / USB_W_TOTAL_LENGTH_MASK),
    4, USB_PCDC_CS_INTERFACE, USB_PCDC_DT_SUBTYPE_ABSTRACT_CTR_MANAGE_FUNC, 0x02,
    5, USB_PCDC_CS_INTERFACE, USB_PCDC_DT_SUBTYPE_UNION_FUNC, 0, 1,
    5, USB_PCDC_CS_INTERFACE, USB_PCDC_DT_SUBTYPE_CALL_MANAGE_FUNC, 0x03, 1,
    7, USB_DT_ENDPOINT, (USB_EP_IN | USB_EP3), USB_EP_INT, 16, 0, 0x10,

    /* IF1: Data Class（Bulk IN/OUT, HSではwMaxPacket=512） */
    9, USB_DT_INTERFACE, 1, 0, 2, USB_IFCLS_CDCD, 0, 0, 0,
    /* Bulk IN EP1: wMaxPacketSize=512 (0x0200) → L=0, H=2 */
    7, USB_DT_ENDPOINT, (USB_EP_IN | USB_EP1), USB_EP_BULK, 0, 2, 0,
    /* Bulk OUT EP2: wMaxPacketSize=512 (0x0200) → L=0, H=2 */
    7, USB_DT_ENDPOINT, (USB_EP_OUT | USB_EP2), USB_EP_BULK, 0, 2, 0
};

/* ===================== String Descriptors ===================================
 * PCが表示する「メーカー名／製品名／インターフェース名／シリアル」など。
 * UNICODE（UTF-16LE）で1文字2バイト。テーブルを介して参照される。
 * ========================================================================== */

/* LANGID = English (United States, 0x0409) */
uint8_t g_cdc_string_descriptor0[STRING_DESCRIPTOR0_LEN + (STRING_DESCRIPTOR0_LEN % 2)] =
{
    STRING_DESCRIPTOR0_LEN, USB_DT_STRING,
    0x09, 0x04
};

/* iManufacturer = "RENESAS" */
uint8_t g_cdc_string_descriptor1[STRING_DESCRIPTOR1_LEN + (STRING_DESCRIPTOR1_LEN % 2)] =
{
    STRING_DESCRIPTOR1_LEN, USB_DT_STRING,
    'R',0x00,'E',0x00,'N',0x00,'E',0x00,'S',0x00,'A',0x00,'S',0x00
};

/* iProduct = "CDC USB Demonstration" */
uint8_t g_cdc_string_descriptor2[STRING_DESCRIPTOR2_LEN + (STRING_DESCRIPTOR2_LEN % 2)] =
{
    STRING_DESCRIPTOR2_LEN, USB_DT_STRING,
    'C',0x00,'D',0x00,'C',0x00,' ',0x00,'U',0x00,'S',0x00,'B',0x00,' ',0x00,
    'D',0x00,'e',0x00,'m',0x00,'o',0x00,'n',0x00,'s',0x00,'t',0x00,'r',0x00,
    'a',0x00,'t',0x00,'i',0x00,'o',0x00,'n',0x00
};

/* iInterface = "Communications Devices" */
uint8_t g_cdc_string_descriptor3[STRING_DESCRIPTOR3_LEN + (STRING_DESCRIPTOR3_LEN % 2)] =
{
    STRING_DESCRIPTOR3_LEN, USB_DT_STRING,
    'C',0x00,'o',0x00,'m',0x00,'m',0x00,'u',0x00,'n',0x00,'i',0x00,'c',0x00,
    'a',0x00,'t',0x00,'i',0x00,'o',0x00,'n',0x00,'s',0x00,' ',0x00,
    'D',0x00,'e',0x00,'v',0x00,'i',0x00,'c',0x00,'e',0x00,'s',0x00
};

/* "Full-Speed"（FSモード表記） */
uint8_t g_cdc_string_descriptor4[STRING_DESCRIPTOR4_LEN + (STRING_DESCRIPTOR4_LEN % 2)] =
{
    STRING_DESCRIPTOR4_LEN, USB_DT_STRING,
    'F',0x00,'u',0x00,'l',0x00,'l',0x00,'-',0x00,'S',0x00,'p',0x00,'e',0x00,'e',0x00,'d',0x00
};

/* "Hi-Speed"（HSモード表記） */
uint8_t g_cdc_string_descriptor5[STRING_DESCRIPTOR5_LEN + (STRING_DESCRIPTOR5_LEN % 2)] =
{
    STRING_DESCRIPTOR5_LEN, USB_DT_STRING,
    'H',0x00,'i',0x00,'-',0x00,'S',0x00,'p',0x00,'e',0x00,'e',0x00,'d',0x00
};

/* iSerialNumber = "000000000001"（製品識別用。量産時は一意にする） */
uint8_t g_cdc_string_descriptor6[STRING_DESCRIPTOR6_LEN + (STRING_DESCRIPTOR6_LEN % 2)] =
{
    STRING_DESCRIPTOR6_LEN, USB_DT_STRING,
    '0',0x00,'0',0x00,'0',0x00,'0',0x00,'0',0x00,'0',0x00,
    '0',0x00,'0',0x00,'0',0x00,'0',0x00,'0',0x00,'1',0x00
};

/* String descriptor table（usb_descriptor_export.c が参照） */
uint8_t * g_apl_string_table[] =
{
    g_cdc_string_descriptor0,
    g_cdc_string_descriptor1,
    g_cdc_string_descriptor2,
    g_cdc_string_descriptor3,
    g_cdc_string_descriptor4,
    g_cdc_string_descriptor5,
    g_cdc_string_descriptor6
};
