/**
  * pulse_test.c - split (chopped) strobe pulse test for two-colour paper
  *
  * Layout on the paper (printed top to bottom):
  *   marker  : small bar at dots 1..16 (shows where block 1 is and where the test starts)
  *   row 1   : six squares, plain single pulses (reference)
  *   row 2..4: six squares, split pulses
  * Squares are 32 dots wide (centre of each 64 dot block) and PT_ROW_LINES dot lines high.
  *
  * Motion: every dot line is 4 motor steps, the head is fired at step 1 and step 3
  * (half dot lines), the step is held until the firing has finished. All steps use the
  * slowest table entry, no acceleration.
  */
#include "pulse_test.h"
#include "main.h"
#include "hw.h"
#include "head.h"
#include "motor.h"

#define PT_STEP_US        4654U     /* slowest step of the acceleration table */
#define PT_ROW_LINES      24U       /* square height: 3 mm                    */
#define PT_GAP_LINES      16U       /* blank between rows: 2 mm               */
#define PT_LEAD_LINES     16U       /* blank feed before the marker           */
#define PT_MARK_LINES     8U
#define PT_TAIL_LINES     120U      /* feed the print out past the tear bar   */
#define PT_MARK_UJ        340U      /* marker energy, pulse width follows VP  */
#define PT_TEMP_MAX_C10   600       /* abort at 60 C                          */

/* step ruler (PULSE_TEST_MODE 1) */
#define PT_RULER_UJ       260U      /* low energy: thin, sharp marks          */
#define PT_RULER_COLS     8U        /* one column per step of the 8 step cycle */
#define PT_RULER_COL_BYTES 6U       /* 48 dots = 6 mm per column              */
#define PT_RULER_STEPS    96U       /* 12 cycles = 3 mm per band              */
#define PT_RULER_SETTLE_US 20000U   /* slow band: rotor at rest before firing */
#define PT_HOLD_MS        30000U    /* motor held after the test for measuring */

/* Reference: 170 uJ is about 420 us and 340 uJ about 850 us at VP = 9 V.
 * At VP = 5 V the same energies need roughly 1.6 ms and 3.3 ms. */
PulseSet g_pt_table[PT_ROWS][6] =
{
  /* Chopped heating at VP = 9 V, used with PULSE_TEST_MODE 3 (pattern fired on every step,
   * 4 times per dot line).
   * Known so far: black needs 9 V; a clean orange came out only at 5 .. 7 V. At 9 V the
   * colour followed the total energy per line however it was split into 70 .. 205 uJ
   * firings (about 1100 uJ per line was closest to orange, still brownish).
   * Here the strobe is chopped fast for the whole firing, which lowers the heater power
   * like a lower VP. Total on time per dot line, block 1 -> 6: 1.2, 1.6, 2.0, 2.4, 2.9,
   * 3.5 ms (300 .. 875 us on every step). */
  /* row 1: 20 us on / 40 us off (33 %, like about 5.2 V) */
  { { 20, 40, 15 }, { 20, 40, 20 }, { 20, 40, 25 }, { 20, 40, 30 }, { 20, 40, 36 }, { 20, 40, 44 } },
  /* row 2: 15 us on / 45 us off (25 %, like about 4.5 V) */
  { { 15, 45, 20 }, { 15, 45, 27 }, { 15, 45, 33 }, { 15, 45, 40 }, { 15, 45, 48 }, { 15, 45, 58 } },
  /* row 3: 10 us on / 40 us off (20 %, like about 4 V) */
  { { 10, 40, 30 }, { 10, 40, 40 }, { 10, 40, 50 }, { 10, 40, 60 }, { 10, 40, 72 }, { 10, 40, 88 } },
  /* row 4: 10 us on / 50 us off (17 %, like about 3.7 V) */
  { { 10, 50, 30 }, { 10, 50, 40 }, { 10, 50, 50 }, { 10, 50, 60 }, { 10, 50, 72 }, { 10, 50, 88 } },
};

/* Firings per dot line test (PULSE_TEST_MODE 2): energy of ONE firing in uJ, [row][block].
 * Works at any VP: the pulse width is calculated from the measured VP.
 *
 * Sheet 1 (VP = 9 V; 1, 2, 4, 4 firings per dot line): 4 firings per line closed the gaps
 * between the lines. 160 .. 180 uJ per firing was closest to orange but very pale.
 * Sheet 2: the head is fired on every step, 1 .. 4 times per step (4 .. 16 firings per dot
 * line) around that energy, to get a denser orange without a higher peak temperature.
 * The six blocks are fired one after another, so a dot cools for the time the other five
 * blocks take before it is fired again. */
/* Sheet 2 results (energies 130 .. 205 uJ, 1 .. 4 firings per step):
 *   9 V: best was 205 uJ x 4 and 130 uJ x 8 per line, still brownish; 205 uJ x 12 = black
 *   7 V: 130 uJ with 8, 12 and 16 firings per line was close to orange
 *   6 V: 145 uJ with 12 and 16 firings per line was good
 *   6 V and 7 V: no square was black, the darkest (205 uJ x 16) were a dark red-brown
 * Sheet 4 (7 V, 190 .. 340 uJ, 8 .. 20 firings per line): still no black, dark brown.
 *   -> black needs VP = 9 V; orange needs a low peak temperature.
 * Sheet 5 (run at 9 V): orange with short pulses fired many times. Less energy per firing
 * than anything tried at 9 V with this many firings (sheet 2 started at 130 uJ). */
uint16_t g_pt_fire_uJ[PT_ROWS][6] =
{
  { 70, 80, 90, 100, 110, 120 },      /* row 1: 12 firings per dot line (3 per step) */
  { 70, 80, 90, 100, 110, 120 },      /* row 2: 16 firings per dot line (4 per step) */
  { 70, 80, 90, 100, 110, 120 },      /* row 3: 20 firings per dot line (5 per step) */
  { 70, 80, 90, 100, 110, 120 },      /* row 4: 24 firings per dot line (6 per step) */
};
#if PULSE_TEST_MODE == 2
static const uint8_t s_fire_rep[PT_ROWS] = { 3U, 4U, 5U, 6U };   /* firings per step */
#endif

volatile uint8_t g_pt_fault;

static void pt_wait_ms(uint32_t ms)
{
  uint32_t t0 = HAL_GetTick();

  while ((HAL_GetTick() - t0) < ms)
  {
    HW_WatchdogFeed();
    HW_Poll();
  }
}

/* Fire the six blocks one after another, each with its own pulse pattern. */
static void pt_fire(const PulseSet *set)
{
  uint8_t  b;
  uint16_t n;

  for (b = 0U; b < HEAD_BLOCKS; b++)
  {
    uint16_t mask = Head_BlockMask(b);

    for (n = 0U; n < set[b].count; n++)
    {
      HW_WatchdogFeed();                          /* long patterns: a block can take > 50 ms */
      Head_StrobeOn(mask);
      HW_DelayUs(set[b].on_us);
      Head_StrobeOff();
      if (set[b].off_us != 0U)
      {
        HW_DelayUs(set[b].off_us);
      }
    }
  }
  Head_StrobeOff();
}

/* One motor step; set != NULL fires the head during it and holds the step until done. */
static void pt_step(const PulseSet *set)
{
  uint16_t t0 = HW_Micros();

  Motor_StepPulse();
  if (set != NULL)
  {
    pt_fire(set);
  }
  while ((uint16_t)(HW_Micros() - t0) < PT_STEP_US)
  {
  }
  HW_WatchdogFeed();
}

static void pt_feed_lines(uint16_t lines)
{
  uint16_t i;

  for (i = 0U; i < (uint16_t)(lines * 4U); i++)
  {
    pt_step(NULL);
  }
}

/* One dot line: 4 steps, head fired at step 1 and step 3. */
static void pt_print_line(const PulseSet *set)
{
  pt_step(set);
  pt_step(NULL);
  pt_step(set);
  pt_step(NULL);
}

static uint8_t pt_check(void)
{
  uint16_t vp;

  HW_Measure();
  if (HW_ThermistorFault())                 { return 2U; }
  if (HW_HeadTempC10() >= PT_TEMP_MAX_C10)  { return 3U; }
  vp = HW_VpMillivolt();
  if ((vp < 4500U) || (vp > 10000U))        { return 4U; }
  return 0U;
}

/* Pulse width for an energy at the VP and head temperature measured now. */
static uint16_t pt_energy_pulse(uint16_t e_uJ, uint16_t dots)
{
  HeadPulseCtx ctx;

  HW_Measure();
  Head_PulsePrepare(&ctx, HW_VpMillivolt(), HW_HeadTempC10(), 2UL * PT_STEP_US);
  return Head_PulseUs(&ctx, e_uJ, 0U, dots, 4000U);
}

#if PULSE_TEST_MODE == 1
/* One band of the step ruler: after every single step a 48 dot wide mark is fired in
 * column (k mod 8). settle_us = 0 fires right after the step pulse at normal step timing,
 * otherwise the rotor is given settle_us to come to rest first.
 * Returns 0, or 5 on a head SPI failure. */
static uint8_t pt_ruler_band(uint16_t settle_us)
{
  uint8_t  data[HEAD_BYTES];
  uint16_t all = 0U;
  uint16_t pulse_us = pt_energy_pulse(PT_RULER_UJ, PT_RULER_COL_BYTES * 8U);
  uint16_t k;
  uint8_t  i;

  for (i = 0U; i < HEAD_BLOCKS; i++)
  {
    all |= Head_BlockMask(i);
  }

  for (k = 0U; k < PT_RULER_STEPS; k++)
  {
    uint8_t  col = (uint8_t)(k % PT_RULER_COLS);
    uint16_t t0 = HW_Micros();

    Motor_StepPulse();

    for (i = 0U; i < HEAD_BYTES; i++) { data[i] = 0U; }
    for (i = 0U; i < PT_RULER_COL_BYTES; i++) { data[col * PT_RULER_COL_BYTES + i] = 0xFFU; }
    if (Head_Load(data) != 0U)
    {
      return 5U;
    }

    while ((uint16_t)(HW_Micros() - t0) < settle_us)
    {
    }
    Head_StrobeOn(all);                           /* only 48 dots are loaded */
    HW_DelayUs(pulse_us);
    Head_StrobeOff();

    while ((uint16_t)(HW_Micros() - t0) < PT_STEP_US)
    {
    }
    HW_WatchdogFeed();
  }
  return 0U;
}
#endif

#if PULSE_TEST_MODE == 4
/* Round robin chopping (VP = 9 V): the six DST blocks take turns, each one is on for
 * 'on_us' and then waits while the other five have their turn. Every block runs at 1/6 of
 * the full heater power (like VP of about 3.7 V), only one block draws current at a time,
 * and all six are heated in the time one of them would need alone.
 * [row][block]: on_us = slot time (the same for a whole row), count = number of turns per
 * step (sets the energy of that block); off_us is not used.
 * Total on time per step, block 1 -> 6: 500, 600, 700, 800, 900, 1000 us. */
static const PulseSet s_rr_table[PT_ROWS][6] =
{
  /* row 1: 10 us slots */
  { { 10, 0, 50 }, { 10, 0, 60 }, { 10, 0, 70 }, { 10, 0, 80 }, { 10, 0, 90 }, { 10, 0, 100 } },
  /* row 2: 15 us slots */
  { { 15, 0, 33 }, { 15, 0, 40 }, { 15, 0, 47 }, { 15, 0, 53 }, { 15, 0, 60 }, { 15, 0, 67 } },
  /* row 3: 20 us slots */
  { { 20, 0, 25 }, { 20, 0, 30 }, { 20, 0, 35 }, { 20, 0, 40 }, { 20, 0, 45 }, { 20, 0, 50 } },
  /* row 4: 30 us slots */
  { { 30, 0, 17 }, { 30, 0, 20 }, { 30, 0, 23 }, { 30, 0, 27 }, { 30, 0, 30 }, { 30, 0, 33 } },
};

static void pt_fire_rr(const PulseSet *set)
{
  uint16_t mask[HEAD_BLOCKS];
  uint16_t on_us = set[0].on_us;
  uint16_t turns = 0U;
  uint16_t c;
  uint8_t  b;

  for (b = 0U; b < HEAD_BLOCKS; b++)
  {
    mask[b] = Head_BlockMask(b);
    if (set[b].count > turns)
    {
      turns = set[b].count;
    }
  }

  for (c = 0U; c < turns; c++)
  {
    for (b = 0U; b < HEAD_BLOCKS; b++)
    {
      if (c < set[b].count)
      {
        Head_StrobeOn(mask[b]);
        HW_DelayUs(on_us);
        Head_StrobeOff();
      }
      else
      {
        HW_DelayUs(on_us);                        /* keep the slot: same duty for the others */
      }
    }
    HW_WatchdogFeed();
  }
  Head_StrobeOff();
}
#endif

void PulseTest_Run(void)
{
  PulseSet mark[6] = { { 0, 0, 0 } };
  uint8_t  data[HEAD_BYTES];
  uint8_t  fault = 0U;
  uint8_t  row;
  uint8_t  b;
  uint16_t i;

  g_pt_fault = 0U;
  pt_wait_ms(500U);                               /* let the sensor debounce settle */

  if (!HW_PaperPresent())
  {
    g_pt_fault = 1U;
    return;
  }

  Head_Power(1U);
  pt_wait_ms(20U);
  fault = pt_check();
  if (fault != 0U)
  {
    Head_Power(0U);
    g_pt_fault = fault;
    return;
  }

  Motor_SetReverse(0U);
  Motor_Enable();
  pt_feed_lines(PT_LEAD_LINES);

  /* marker: dots 1..16 */
  mark[0].on_us = pt_energy_pulse(PT_MARK_UJ, 16U);
  mark[0].count = 1U;
  for (i = 0U; i < HEAD_BYTES; i++) { data[i] = 0U; }
  data[0] = 0xFFU;
  data[1] = 0xFFU;
  if (Head_Load(data) != 0U)
  {
    fault = 5U;
  }
  else
  {
    for (i = 0U; i < PT_MARK_LINES; i++) { pt_print_line(mark); }
    pt_feed_lines(PT_GAP_LINES);
  }

#if PULSE_TEST_MODE == 1
  (void)row;
  (void)b;
  /* band 1: slow, the rotor is at rest when the mark is fired */
  if (fault == 0U) { fault = pt_check(); }
  if (fault == 0U) { fault = pt_ruler_band(PT_RULER_SETTLE_US); }
  pt_feed_lines(PT_GAP_LINES);
  /* band 2: normal step timing, mark fired right after the step pulse */
  if (fault == 0U) { fault = pt_check(); }
  if (fault == 0U) { fault = pt_ruler_band(0U); }
  pt_feed_lines(PT_GAP_LINES);
#else
  /* squares: 32 dots in the centre of every block */
  for (i = 0U; i < HEAD_BYTES; i++) { data[i] = 0U; }
  for (b = 0U; b < HEAD_BLOCKS; b++)
  {
    data[b * HEAD_BLOCK_BYTES + 2U] = 0xFFU;
    data[b * HEAD_BLOCK_BYTES + 3U] = 0xFFU;
    data[b * HEAD_BLOCK_BYTES + 4U] = 0xFFU;
    data[b * HEAD_BLOCK_BYTES + 5U] = 0xFFU;
  }

  for (row = 0U; (row < PT_ROWS) && (fault == 0U); row++)
  {
    fault = pt_check();
    if (fault != 0U)
    {
      break;
    }
    if (Head_Load(data) != 0U)
    {
      fault = 5U;
      break;
    }
#if PULSE_TEST_MODE == 2
    {
      /* Firings per dot line: the pulse width of every block comes from its energy per
       * firing and the VP and head temperature measured now. The activation cycle used
       * for the datasheet correction is one step for every row (same as rows 3 and 4 of
       * sheet 1), so equal energy values mean equal pulse widths in all rows. */
      HeadPulseCtx ctx;
      PulseSet     set[6];
      uint8_t      s;
      uint8_t      r;

      Head_PulsePrepare(&ctx, HW_VpMillivolt(), HW_HeadTempC10(), (uint32_t)PT_STEP_US);
      for (b = 0U; b < HEAD_BLOCKS; b++)
      {
        set[b].on_us  = Head_PulseUs(&ctx, g_pt_fire_uJ[row][b], 0U, 32U, 4000U);
        set[b].off_us = 0U;
        set[b].count  = (set[b].on_us != 0U) ? 1U : 0U;
      }
      for (i = 0U; i < PT_ROW_LINES; i++)
      {
        for (s = 0U; s < 4U; s++)
        {
          /* one step, the head fired s_fire_rep[row] times during it; the step is held
           * until all firings are done */
          uint16_t t0 = HW_Micros();

          Motor_StepPulse();
          for (r = 0U; r < s_fire_rep[row]; r++)
          {
            pt_fire(set);
          }
          while ((uint16_t)(HW_Micros() - t0) < PT_STEP_US)
          {
          }
          HW_WatchdogFeed();
        }
      }
    }
#elif PULSE_TEST_MODE == 4
    {
      /* Round robin pattern fired on every step (4 times per dot line). */
      uint8_t s;

      for (i = 0U; i < PT_ROW_LINES; i++)
      {
        for (s = 0U; s < 4U; s++)
        {
          uint16_t t0 = HW_Micros();

          Motor_StepPulse();
          pt_fire_rr(s_rr_table[row]);
          while ((uint16_t)(HW_Micros() - t0) < PT_STEP_US)
          {
          }
          HW_WatchdogFeed();
        }
      }
    }
#elif PULSE_TEST_MODE == 3
    {
      /* g_pt_table pattern fired on every step (4 times per dot line). */
      uint8_t s;

      for (i = 0U; i < PT_ROW_LINES; i++)
      {
        for (s = 0U; s < 4U; s++) { pt_step(g_pt_table[row]); }
      }
    }
#else
    for (i = 0U; i < PT_ROW_LINES; i++) { pt_print_line(g_pt_table[row]); }
#endif
    pt_feed_lines(PT_GAP_LINES);                  /* also the feed required after heating */
  }
#endif

  Head_StrobeOff();
  Head_Power(0U);
  pt_feed_lines(PT_TAIL_LINES);
  pt_wait_ms(65U);                                /* stop step: hold the last phase */
#if PULSE_TEST_MODE == 1
  /* Keep the motor energised so the phase current can be measured with a multimeter.
   * The step count of this test is a multiple of 8, so the driver is back in its initial
   * state: A phase 100 %, B phase 0 %. Expected at 325 mA: 0.33 V across the A phase sense
   * resistor (R19 or R20, 1 ohm), about 0 V across the other one. */
  pt_wait_ms(PT_HOLD_MS);
#endif
  Motor_Disable();
  g_pt_fault = fault;
}
