/**
  * pulse_test.h - split (chopped) strobe pulse test for two-colour paper
  *
  * Prints PT_ROWS rows of six small squares, one square per DST block. Every square is
  * heated with its own pulse pattern: 'count' pulses of 'on_us', separated by 'off_us'.
  * Compare the squares to find the pattern that gives a clean first colour (orange).
  *
  * Set PULSE_TEST_ENABLE to 1, build, flash: the test runs once after reset.
  * Set it back to 0 for normal operation.
  */
#ifndef PULSE_TEST_H
#define PULSE_TEST_H

#include <stdint.h>

#define PULSE_TEST_ENABLE   0

/* 0 = pulse table (rows of squares, see g_pt_table)
 * 1 = step ruler: one thin mark after every single motor step, in 8 columns (step k goes
 *     to column k mod 8). Even steps give lines that drop by the same small amount from
 *     column to column; uneven steps give columns at the same height and then a big drop.
 * 2 = firings per dot line: rows of squares printed with 1, 2, 4 and 4 firings per dot
 *     line, each block with its own energy per firing (see g_pt_fire_uJ).
 * 3 = pulse table (g_pt_table) fired on every step, 4 times per dot line. The table holds
 *     fast chopped patterns for VP = 9 V.
 * 4 = round robin chopping for VP = 9 V: the six blocks take turns in 10 .. 30 us slots on
 *     every step, so each runs at 1/6 power and all six are heated at the same time. */
#define PULSE_TEST_MODE     4

#define PT_ROWS             4U

typedef struct
{
  uint16_t on_us;     /* strobe on time of one pulse            */
  uint16_t off_us;    /* pause after every pulse                */
  uint16_t count;     /* number of pulses (1 = one plain pulse) */
} PulseSet;

/* [row][block]: block 0 = DST1 = dots 1..64. Editable (source or debugger). */
extern PulseSet g_pt_table[PT_ROWS][6];

/* Mode 2: energy of one firing in uJ, [row][block]. Editable (source or debugger). */
extern uint16_t g_pt_fire_uJ[PT_ROWS][6];

/* 0 = finished, 1 = no paper, 2 = thermistor, 3 = head too hot, 4 = VP out of range, 5 = head SPI */
extern volatile uint8_t g_pt_fault;

void PulseTest_Run(void);

#endif /* PULSE_TEST_H */
