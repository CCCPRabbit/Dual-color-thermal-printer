/**
  * printer.h - print job engine: line queue, motor/head sequencing, safety checks
  */
#ifndef PRINTER_H
#define PRINTER_H

#include "main.h"
#include "protocol.h"

#define PRINTER_QUEUE_LINES    48U

typedef struct
{
  uint16_t e_black_uJ;      /* black print energy at 25 C (high energy colour)   */
  uint16_t e_color_uJ;      /* second colour (e.g. red) energy at 25 C (low energy) */
  uint16_t tc_black_nJ;     /* temperature coefficient, nJ per deg C             */
  uint16_t tc_color_nJ;
  uint16_t max_pps;         /* motor speed limit                                 */
  uint16_t motor_mA;
  uint16_t max_pulse_us;    /* hard limit for one strobe                         */
  uint8_t  flags;           /* CFLAG_*                                           */
} PrinterConfig;

void     Printer_Init(void);
void     Printer_Task(void);                         /* call continuously from the main loop */

void     Printer_GetConfig(PrinterConfig *cfg);
void     Printer_SetConfig(const PrinterConfig *cfg);/* values are clamped */

uint8_t  Printer_JobStart(void);                     /* returns PR_* */
uint8_t  Printer_JobData(const uint8_t *lines, uint8_t count);
uint8_t  Printer_JobEnd(uint16_t feed_after_lines);
uint8_t  Printer_Feed(uint16_t lines);
void     Printer_Cancel(void);
void     Printer_ClearError(void);

uint8_t  Printer_State(void);                        /* PSTATE_* */
uint8_t  Printer_Error(void);                        /* PERR_*   */
uint8_t  Printer_Flags(void);                        /* PFLAG_*  */
uint16_t Printer_QueueFree(void);
uint16_t Printer_QueueUsed(void);
uint32_t Printer_LinesPrinted(void);
uint16_t Printer_Underruns(void);
uint16_t Printer_VpLoadMin(void);      /* lowest VP measured during a head pulse in the current / last job [mV], 0 = none */
uint16_t Printer_LastPulseBlack(void);
uint16_t Printer_LastPulseColor(void);

#endif /* PRINTER_H */
