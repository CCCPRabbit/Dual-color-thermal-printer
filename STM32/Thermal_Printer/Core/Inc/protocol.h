/**
  * protocol.h - PC <-> printer serial protocol (USART1, 921600 8N1)
  *
  * Frame (both directions, little endian):
  *   0xA5 0x5A | CMD | SEQ | LEN_L | LEN_H | PAYLOAD[LEN] | CRC_L | CRC_H
  *   CRC = CRC16-CCITT-FALSE (poly 0x1021, init 0xFFFF) over CMD..PAYLOAD
  *
  * Every command is answered with CMD|0x80, the same SEQ, and a payload whose
  * first byte is a result code (PR_*).
  *
  * The PC GUI (PC/ThermalPrinterGui/Protocol.cs) mirrors these definitions.
  */
#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdint.h>

#define PROTO_SYNC1            0xA5U
#define PROTO_SYNC2            0x5AU
#define PROTO_MAX_PAYLOAD      800U
#define PROTO_FW_VERSION       1U

/* Print geometry */
#define HEAD_DOTS              384U
#define HEAD_BYTES             48U              /* 384 / 8 */
#define LINE_BYTES             96U              /* black plane (48) + color plane (48) */
#define PROTO_MAX_LINES_PER_FRAME 8U

/* Commands */
#define CMD_GET_STATUS         0x01U  /* -> result, status[24] */
#define CMD_SET_CONFIG         0x02U  /* config[16] -> result, config[16] (clamped values) */
#define CMD_GET_CONFIG         0x03U  /* -> result, config[16] */
#define CMD_FEED               0x04U  /* u16 dot lines -> result */
#define CMD_PRINT_START        0x10U  /* -> result */
#define CMD_PRINT_DATA         0x11U  /* u8 n, n * 96 bytes -> result, u16 queue_free */
#define CMD_PRINT_END          0x12U  /* u16 feed-after dot lines -> result */
#define CMD_CANCEL             0x13U  /* -> result */
#define CMD_CLEAR_ERROR        0x14U  /* -> result */
#define CMD_RESPONSE_FLAG      0x80U

/* Result codes (first payload byte of every response) */
#define PR_OK                  0x00U
#define PR_BAD_COMMAND         0x01U
#define PR_BAD_LENGTH          0x02U
#define PR_BUSY                0x03U
#define PR_QUEUE_FULL          0x04U  /* nothing accepted, retry later */
#define PR_NO_JOB              0x05U
#define PR_PRINTER_ERROR       0x06U  /* see status.error */

/* Printer state (status byte 0) */
#define PSTATE_IDLE            0U
#define PSTATE_PRINTING        1U
#define PSTATE_FEEDING         2U
#define PSTATE_COOLING         3U     /* head >= 70 C, waiting for <= 60 C */

/* Printer error (status byte 1), latched until CLEAR_ERROR / next PRINT_START */
#define PERR_NONE              0U
#define PERR_NO_PAPER          1U
#define PERR_PLATEN_OPEN       2U
#define PERR_OVERHEAT          3U
#define PERR_THERMISTOR        4U     /* thermistor open / short */
#define PERR_VP_RANGE          5U     /* VP outside 4.5 .. 10.0 V */
#define PERR_DATA_TIMEOUT      6U     /* job open but no data from PC */
#define PERR_HEAD_SPI          7U

/* Status flags (status byte 2) */
#define PFLAG_PAPER            0x01U  /* paper present */
#define PFLAG_PLATEN_OPEN      0x02U  /* HS input high (always high on LTP01-245-11/18) */
#define PFLAG_HEAD_POWER       0x04U
#define PFLAG_MOTOR_ON         0x08U
#define PFLAG_JOB_ACTIVE       0x10U

/* Config flags (config byte 14) */
#define CFLAG_USE_PLATEN       0x01U  /* honor platen sensor (LTP01-245-12 only) */
#define CFLAG_MOTOR_REVERSE    0x02U  /* invert CW/CCW level */
#define PROTO_STATUS_LEN       24U    /* bytes 22..23: lowest VP during a head pulse in this job [mV] */
#define PROTO_CONFIG_LEN       16U

/*
 * Status layout (after the result byte):
 *   0  u8  state            1  u8  error        2  u8  flags      3  u8 fw version
 *   4  u16 vp_mV            6  i16 head temp x10 (deg C)
 *   8  u16 queue_free      10  u16 queue_used
 *  12  u32 lines printed in current / last job
 *  16  u16 underruns       18  u16 last black pulse (us)   20 u16 last color pulse (us)
 *
 * Config layout:
 *   0  u16 black energy per motor step (uJ)       2  u16 color energy per motor step (uJ)
 *   4  u16 black temp coefficient (nJ/C)    6  u16 color temp coefficient (nJ/C)
 *   8  u16 max motor rate (pps)            10  u16 motor current (mA)
 *  12  u16 max strobe pulse (us)           14  u8  flags      15 u8 reserved
 */

#endif /* PROTOCOL_H */
