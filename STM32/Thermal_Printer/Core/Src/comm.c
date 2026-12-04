/**
  * comm.c - serial protocol handler (see protocol.h)
  *
  * RX: USART1 with DMA1 channel 5 in circular mode into a ring buffer that is
  *     drained from the main loop. TX: short blocking transmits.
  */
#include <string.h>
#include "comm.h"
#include "protocol.h"
#include "printer.h"
#include "hw.h"

extern UART_HandleTypeDef huart1;
extern DMA_HandleTypeDef  hdma_usart1_rx;

#define RX_RING_SIZE        2048U
#define FRAME_TIMEOUT_MS    100U        /* gap inside a frame -> resynchronise */
#define TX_MAX              64U

enum { ST_SYNC1 = 0, ST_SYNC2, ST_HEADER, ST_PAYLOAD, ST_CRC };

static uint8_t  s_rx_ring[RX_RING_SIZE];
static uint16_t s_rx_rd;

static uint8_t  s_state;
static uint8_t  s_hdr[4];               /* cmd, seq, len_l, len_h */
static uint16_t s_len;
static uint16_t s_pos;
static uint16_t s_crc;
static uint8_t  s_crc_rx[2];
static uint8_t  s_payload[PROTO_MAX_PAYLOAD];
static uint32_t s_last_byte_ms;

static uint8_t  s_tx[TX_MAX + 8U];

/* CRC16-CCITT-FALSE, nibble table */
static uint16_t crc16_update(uint16_t crc, uint8_t b)
{
  static const uint16_t tbl[16] =
  {
    0x0000, 0x1021, 0x2042, 0x3063, 0x4084, 0x50A5, 0x60C6, 0x70E7,
    0x8108, 0x9129, 0xA14A, 0xB16B, 0xC18C, 0xD1AD, 0xE1CE, 0xF1EF
  };
  crc = (uint16_t)((crc << 4) ^ tbl[((crc >> 12) ^ (b >> 4)) & 0x0FU]);
  crc = (uint16_t)((crc << 4) ^ tbl[((crc >> 12) ^ b) & 0x0FU]);
  return crc;
}

static void put16(uint8_t *p, uint16_t v)
{
  p[0] = (uint8_t)(v & 0xFFU);
  p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)(v & 0xFFU);
  p[1] = (uint8_t)((v >> 8) & 0xFFU);
  p[2] = (uint8_t)((v >> 16) & 0xFFU);
  p[3] = (uint8_t)(v >> 24);
}

static uint16_t get16(const uint8_t *p)
{
  return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

/* Send a response frame. 'data' (len bytes) starts with the result code. */
static void send_response(uint8_t cmd, uint8_t seq, const uint8_t *data, uint16_t len)
{
  uint16_t crc = 0xFFFFU;
  uint16_t i;
  uint16_t n = 0;

  if (len > TX_MAX)
  {
    len = TX_MAX;
  }
  s_tx[n++] = PROTO_SYNC1;
  s_tx[n++] = PROTO_SYNC2;
  s_tx[n++] = (uint8_t)(cmd | CMD_RESPONSE_FLAG);
  s_tx[n++] = seq;
  s_tx[n++] = (uint8_t)(len & 0xFFU);
  s_tx[n++] = (uint8_t)(len >> 8);
  for (i = 0; i < len; i++)
  {
    s_tx[n++] = data[i];
  }
  for (i = 2; i < n; i++)
  {
    crc = crc16_update(crc, s_tx[i]);
  }
  s_tx[n++] = (uint8_t)(crc & 0xFFU);
  s_tx[n++] = (uint8_t)(crc >> 8);
  (void)HAL_UART_Transmit(&huart1, s_tx, n, 20);
}

static void config_to_bytes(const PrinterConfig *c, uint8_t *p)
{
  put16(p + 0,  c->e_black_uJ);
  put16(p + 2,  c->e_color_uJ);
  put16(p + 4,  c->tc_black_nJ);
  put16(p + 6,  c->tc_color_nJ);
  put16(p + 8,  c->max_pps);
  put16(p + 10, c->motor_mA);
  put16(p + 12, c->max_pulse_us);
  p[14] = c->flags;
  p[15] = 0;
}

static void handle_frame(uint8_t cmd, uint8_t seq, const uint8_t *pl, uint16_t len)
{
  uint8_t r[1U + PROTO_STATUS_LEN + 2U];
  uint16_t rlen = 1;
  PrinterConfig cfg;

  r[0] = PR_OK;

  switch (cmd)
  {
    case CMD_GET_STATUS:
      r[1] = Printer_State();
      r[2] = Printer_Error();
      r[3] = Printer_Flags();
      r[4] = PROTO_FW_VERSION;
      put16(&r[5], HW_VpMillivolt());
      put16(&r[7], (uint16_t)HW_HeadTempC10());
      put16(&r[9], Printer_QueueFree());
      put16(&r[11], Printer_QueueUsed());
      put32(&r[13], Printer_LinesPrinted());
      put16(&r[17], Printer_Underruns());
      put16(&r[19], Printer_LastPulseBlack());
      put16(&r[21], Printer_LastPulseColor());
      put16(&r[23], Printer_VpLoadMin());
      rlen = 1U + PROTO_STATUS_LEN;
      break;

    case CMD_SET_CONFIG:
      if (len != PROTO_CONFIG_LEN)
      {
        r[0] = PR_BAD_LENGTH;
        break;
      }
      cfg.e_black_uJ   = get16(pl + 0);
      cfg.e_color_uJ   = get16(pl + 2);
      cfg.tc_black_nJ  = get16(pl + 4);
      cfg.tc_color_nJ  = get16(pl + 6);
      cfg.max_pps      = get16(pl + 8);
      cfg.motor_mA     = get16(pl + 10);
      cfg.max_pulse_us = get16(pl + 12);
      cfg.flags        = pl[14];
      Printer_SetConfig(&cfg);
      /* fall through: answer with the values actually in use */
    case CMD_GET_CONFIG:
      Printer_GetConfig(&cfg);
      config_to_bytes(&cfg, &r[1]);
      rlen = 1U + PROTO_CONFIG_LEN;
      break;

    case CMD_FEED:
      if (len != 2U)
      {
        r[0] = PR_BAD_LENGTH;
        break;
      }
      r[0] = Printer_Feed(get16(pl));
      break;

    case CMD_PRINT_START:
      r[0] = Printer_JobStart();
      break;

    case CMD_PRINT_DATA:
      if ((len < 1U) || (pl[0] == 0U) || (pl[0] > PROTO_MAX_LINES_PER_FRAME) ||
          (len != (uint16_t)(1U + (uint16_t)pl[0] * LINE_BYTES)))
      {
        r[0] = PR_BAD_LENGTH;
      }
      else
      {
        r[0] = Printer_JobData(pl + 1, pl[0]);
      }
      put16(&r[1], Printer_QueueFree());
      rlen = 3;
      break;

    case CMD_PRINT_END:
      if (len != 2U)
      {
        r[0] = PR_BAD_LENGTH;
        break;
      }
      r[0] = Printer_JobEnd(get16(pl));
      break;

    case CMD_CANCEL:
      Printer_Cancel();
      break;

    case CMD_CLEAR_ERROR:
      Printer_ClearError();
      break;

    default:
      r[0] = PR_BAD_COMMAND;
      break;
  }

  send_response(cmd, seq, r, rlen);
}

static void parse_byte(uint8_t b)
{
  switch (s_state)
  {
    case ST_SYNC1:
      if (b == PROTO_SYNC1)
      {
        s_state = ST_SYNC2;
      }
      break;

    case ST_SYNC2:
      if (b == PROTO_SYNC2)
      {
        s_state = ST_HEADER;
        s_pos = 0;
        s_crc = 0xFFFFU;
      }
      else if (b != PROTO_SYNC1)
      {
        s_state = ST_SYNC1;
      }
      break;

    case ST_HEADER:
      s_hdr[s_pos++] = b;
      s_crc = crc16_update(s_crc, b);
      if (s_pos == 4U)
      {
        s_len = get16(&s_hdr[2]);
        s_pos = 0;
        if (s_len > PROTO_MAX_PAYLOAD)
        {
          s_state = ST_SYNC1;
        }
        else
        {
          s_state = (s_len == 0U) ? ST_CRC : ST_PAYLOAD;
        }
      }
      break;

    case ST_PAYLOAD:
      s_payload[s_pos++] = b;
      s_crc = crc16_update(s_crc, b);
      if (s_pos == s_len)
      {
        s_pos = 0;
        s_state = ST_CRC;
      }
      break;

    case ST_CRC:
      s_crc_rx[s_pos++] = b;
      if (s_pos == 2U)
      {
        s_state = ST_SYNC1;
        if (get16(s_crc_rx) == s_crc)
        {
          handle_frame(s_hdr[0], s_hdr[1], s_payload, s_len);
        }
      }
      break;

    default:
      s_state = ST_SYNC1;
      break;
  }
}

void Comm_Init(void)
{
  s_rx_rd = 0;
  s_state = ST_SYNC1;
  s_last_byte_ms = HAL_GetTick();
  (void)HAL_UART_Receive_DMA(&huart1, s_rx_ring, RX_RING_SIZE);
}

void Comm_Poll(void)
{
  uint16_t wr = (uint16_t)((RX_RING_SIZE - __HAL_DMA_GET_COUNTER(&hdma_usart1_rx)) % RX_RING_SIZE);
  uint32_t now = HAL_GetTick();

  if (s_rx_rd == wr)
  {
    if ((s_state != ST_SYNC1) && ((now - s_last_byte_ms) > FRAME_TIMEOUT_MS))
    {
      s_state = ST_SYNC1;                /* half a frame and then silence: drop it */
    }
    return;
  }

  s_last_byte_ms = now;
  while (s_rx_rd != wr)
  {
    uint8_t b = s_rx_ring[s_rx_rd];
    s_rx_rd = (uint16_t)((s_rx_rd + 1U) % RX_RING_SIZE);
    parse_byte(b);
  }
}
