/**
  * printer.c - print job engine for the LTP01 mechanism (two colour thermal paper)
  *
  * One dot line (0.125 mm) = 4 motor steps = 2 half dot lines.
  *
  * Two colour paper (orange / black) at VP = 9 V. Found with pulse tests: orange needs a
  * LOW heater power (the energy alone does not decide the colour), black needs the full
  * power. A dot line is therefore heated in two ways:
  *   colour dots: round robin chopping on EVERY motor step. The six DST blocks take turns
  *                in RR_SLOT_US slots, so each runs at 1/6 of the full power and all six
  *                are heated at the same time. e_color is the energy of one step. Firing
  *                on every step also closes the gaps between the lines, which are narrower
  *                than the line pitch at this low power.
  *   black dots:  one full power pulse on EVERY motor step, e_black per pulse. DST blocks
  *                are grouped so that no more than 64 dots are active at the same time
  *                (datasheet 5.2 (2), 5.3).
  * A step lasts as long as its heating needs, and at least COLOR_MIN_STEP_US with colour dots.
  *
  * Everything runs from the main loop. Printer_Task() executes at most one motor step
  * with its heating (or 4 feed steps) per call and returns, so that the serial protocol
  * is serviced in between. Step timing is carried across calls as a deadline.
  */
#include <string.h>
#include "printer.h"
#include "hw.h"
#include "motor.h"
#include "head.h"

#define PREBUFFER_LINES        16U      /* start the motor when this many lines are queued (or the job is closed) */
#define DATA_TIMEOUT_MS        5000U    /* abort an open job when the PC stops sending */
#define BACKLASH_STEPS         48U      /* datasheet 3.3.6: feed >= 48 steps after power-up / platen handling */
#define STEPS_PER_LINE         4U
#define STROBE_GAP_US          20U
/* Rest of a step after the heating has finished. Datasheet 3.5.5: the same heat element
 * needs a pause of at least 500 us between two activations. A line with one black group
 * only is the worst case: its pulse comes again right at the start of the next step. */
#define STEP_MARGIN_US         500U
#define RR_SLOT_US             30U      /* round robin slot (10 .. 30 us gave the same colour) */
#define MAX_STEP_US            60000U
/* Shortest step with colour dots. The round robin pass alone takes about 4 ms, so a line
 * with colour only was heated almost without a pause and a full width orange bar turned
 * brown, while orange next to black (steps of 5 .. 7.5 ms because of the black pulses)
 * stayed orange. The pause lets the dots cool between the steps in every case. */
#define COLOR_MIN_STEP_US      7000U
/* Activation cycle for the datasheet correction (eq. 9). Fixed to the step time of the pulse
 * tests, so that the energies found there give the same pulse widths here, whatever the
 * step time is. */
#define HEAT_CYCLE_US          4654U
#define HOLD_FEED_DELAY_MS     30U      /* printing stalled this long -> move the paper off the hot dots */
#define RAMP_RESTART_MS        6U       /* longer than the slowest table step: restart the acceleration ramp */

#define VP_MIN_MV              4500U
#define VP_MAX_MV              10000U
#define TEMP_PAUSE_C10         700      /* datasheet 3.5.9: stop heating above 70 C ... */
#define TEMP_RESUME_C10        600      /* ... resume below 60 C */
#define TEMP_ABORT_C10         850

typedef struct
{
  uint16_t mask;                        /* DST pins fired together */
  uint16_t t_us;
} Strobe;

static PrinterConfig s_cfg;

/* line queue (main loop context only) */
static uint8_t  s_queue[PRINTER_QUEUE_LINES][LINE_BYTES];
static uint16_t s_q_head;
static uint16_t s_q_count;

/* job state */
static uint8_t  s_state;
static uint8_t  s_error;
static uint8_t  s_job_active;
static uint8_t  s_job_end;
static uint8_t  s_started;
static uint8_t  s_cooling;
static uint8_t  s_quarter;              /* 0 .. 3: next motor step of the current dot line */
static uint8_t  s_heat_pending;         /* head fired since the last full blank dot line */
static uint8_t  s_need_backlash = 1;
static uint16_t s_prefeed_steps;
static uint16_t s_feed_after_lines;
static uint32_t s_feed_steps;
static uint32_t s_data_ms;
static uint32_t s_lines_printed;
static uint16_t s_underruns;
static uint16_t s_vp_load_min;          /* lowest VP seen while heating in this job [mV], 0 = not heated yet */
static uint16_t s_last_pulse_black;
static uint16_t s_last_pulse_color;

/* motion state */
static uint16_t s_step_t0;              /* HW_Micros() of the last step       */
static uint16_t s_step_T;               /* time that step must last           */
static uint32_t s_last_step_ms;
static uint8_t  s_accel;                /* index into the acceleration table  */
static uint16_t s_hold_T;               /* != 0: the last step was slowed down to this step time by the head */
static uint16_t s_min_step_us = MOTOR_START_STEP_US;

/* current dot line */
static Strobe   s_groups[HEAD_BLOCKS];  /* black: groups of blocks, t_us = one firing */
static uint8_t  s_ngroups;
static uint32_t s_black_us;             /* black: heating time of one step */
static uint16_t s_rr_turns[HEAD_BLOCKS];/* colour: round robin turns of every block per step */
static uint16_t s_rr_max;               /* largest entry of s_rr_turns, 0 = no colour dots */
static uint8_t  s_latched;              /* plane in the head latch: 0 none, 1 colour, 2 black */
static const uint8_t *s_line;

/* ------------------------------------------------------------------------- */

static void config_defaults(void)
{
  /* Black: energy of one pulse, fired on every motor step (4 per dot line).
   * Colour: energy of one motor step in round robin mode (4 steps per dot line). From the
   * pulse test at VP = 9 V: 340 uJ is about 650 us on time per step (600 .. 700 us was
   * orange, 800 us and more turned brown). */
  s_cfg.e_black_uJ   = 500;
  s_cfg.e_color_uJ   = 340;
  s_cfg.tc_black_nJ  = 2700;
  s_cfg.tc_color_nJ  = 2700;
  s_cfg.max_pps      = 800;
  s_cfg.motor_mA     = MOTOR_CURRENT_DEFAULT_MA;
  s_cfg.max_pulse_us = 3000;
  s_cfg.flags        = 0;
}

static uint16_t clamp16(uint16_t v, uint16_t lo, uint16_t hi)
{
  if (v < lo) { return lo; }
  if (v > hi) { return hi; }
  return v;
}

static void queue_clear(void)
{
  s_q_head = 0;
  s_q_count = 0;
}

static uint8_t check_conditions(void)
{
  uint16_t vp = HW_VpMillivolt();

  if (!HW_PaperPresent())
  {
    return PERR_NO_PAPER;
  }
  if ((s_cfg.flags & CFLAG_USE_PLATEN) && HW_PlatenOpen())
  {
    return PERR_PLATEN_OPEN;
  }
  if (HW_ThermistorFault())
  {
    return PERR_THERMISTOR;
  }
  if (HW_HeadTempC10() >= TEMP_ABORT_C10)
  {
    return PERR_OVERHEAT;
  }
  if (vp < VP_MIN_MV || vp > VP_MAX_MV)
  {
    return PERR_VP_RANGE;
  }
  return PERR_NONE;
}

static void fail(uint8_t err)
{
  Head_StrobeOff();
  Head_Power(0);
  queue_clear();
  s_job_active = 0;
  s_started = 0;
  s_feed_steps = 0;
  s_prefeed_steps = 0;
  s_error = err;
  s_state = PSTATE_IDLE;
  /* The motor keeps its phase and is switched off by the stop-step timeout in Printer_Task(). */
}

/* ----------------------------- motion ------------------------------------ */

static void motion_begin(void)
{
  if (!Motor_IsEnabled())
  {
    /* Start step: excite the phase the motor stopped on, then begin the ramp. */
    Motor_SetReverse((s_cfg.flags & CFLAG_MOTOR_REVERSE) ? 1U : 0U);
    Motor_Enable();
    s_step_t0 = HW_Micros();
    s_step_T = MOTOR_START_STEP_US;
    s_accel = 0;
    s_hold_T = 0;
    s_last_step_ms = HAL_GetTick();
  }
  else if ((HAL_GetTick() - s_last_step_ms) >= RAMP_RESTART_MS)
  {
    s_accel = 0;
    s_hold_T = 0;
  }
}

static void wait_step_deadline(void)
{
  while ((uint16_t)(HW_Micros() - s_step_t0) < s_step_T)
  {
  }
}

static void feed_step(uint8_t slow)
{
  uint16_t t;

  motion_begin();
  wait_step_deadline();
  Motor_StepPulse();
  s_step_t0 = HW_Micros();
  s_last_step_ms = HAL_GetTick();
  s_hold_T = 0;

  if (slow)
  {
    s_accel = 0;
    t = MOTOR_START_STEP_US;
  }
  else
  {
    t = Motor_AccelTime(s_accel);
    if (t < s_min_step_us)
    {
      t = s_min_step_us;
    }
    s_accel = Motor_AccelNext(s_accel, t);
  }
  s_step_T = t;
}

static void feed_steps_now(uint8_t n, uint8_t slow)
{
  while (n-- != 0U)
  {
    feed_step(slow);
    HW_WatchdogFeed();
  }
}

/* ----------------------------- head -------------------------------------- */

static uint16_t count_dots(const uint8_t *p, uint8_t len)
{
  static const uint8_t nibble_bits[16] = {0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4};
  uint16_t n = 0;

  while (len-- != 0U)
  {
    n += (uint16_t)(nibble_bits[*p >> 4] + nibble_bits[*p & 0x0FU]);
    p++;
  }
  return n;
}

static uint8_t build_groups(const uint8_t *plane, const HeadPulseCtx *ctx,
                            uint16_t e25_uJ, uint16_t tc_nJ, Strobe *out, uint16_t *last_pulse)
{
  uint8_t  n = 0;
  uint8_t  b;
  uint16_t mask = 0;
  uint16_t dots = 0;

  for (b = 0; b <= HEAD_BLOCKS; b++)
  {
    uint16_t c = (b < HEAD_BLOCKS) ? count_dots(plane + b * HEAD_BLOCK_BYTES, HEAD_BLOCK_BYTES) : 0U;

    /* close the current group at the end, or when this block would exceed 64 dots */
    if ((dots != 0U) && ((b == HEAD_BLOCKS) || ((uint16_t)(dots + c) > HEAD_MAX_SIMUL_DOTS)))
    {
      uint16_t t = Head_PulseUs(ctx, e25_uJ, tc_nJ, dots, s_cfg.max_pulse_us);
      if (t != 0U)
      {
        out[n].mask = mask;
        out[n].t_us = t;
        n++;
        *last_pulse = t;
      }
      mask = 0;
      dots = 0;
    }
    if (c != 0U)
    {
      mask |= Head_BlockMask(b);
      dots = (uint16_t)(dots + c);
    }
  }
  return n;
}

static void prepare_line(const uint8_t *line)
{
  HeadPulseCtx ctx;
  const uint8_t *color = line + HEAD_BYTES;
  uint8_t b;

  HW_Measure();
  s_min_step_us = Motor_MinStepTime(HW_VpMillivolt(), s_cfg.max_pps);

  s_line = line;
  s_latched = 0;

  /* colour plane: round robin turns per step for every block */
  Head_PulsePrepare(&ctx, HW_VpMillivolt(), HW_HeadTempC10(), HEAT_CYCLE_US);
  s_rr_max = 0;
  for (b = 0; b < HEAD_BLOCKS; b++)
  {
    uint16_t dots = count_dots(color + b * HEAD_BLOCK_BYTES, HEAD_BLOCK_BYTES);
    uint16_t turns = 0;

    if (dots != 0U)
    {
      /* on time of this block per step; only one block conducts at a time */
      uint16_t t = Head_PulseUs(&ctx, s_cfg.e_color_uJ, s_cfg.tc_color_nJ, dots, s_cfg.max_pulse_us);

      turns = (uint16_t)((t + RR_SLOT_US / 2U) / RR_SLOT_US);
      if (t != 0U)
      {
        s_last_pulse_color = t;
      }
    }
    s_rr_turns[b] = turns;
    if (turns > s_rr_max)
    {
      s_rr_max = turns;
    }
  }

  /* black plane: every group gets one full power pulse on EVERY step (4 per dot line).
   * Two pulses per dot line left gaps between the lines and stayed brown at 500 uJ; in the
   * pulse test black needed about 2400 uJ per dot line. e_black is the energy of one pulse. */
  s_ngroups = build_groups(line, &ctx, s_cfg.e_black_uJ, s_cfg.tc_black_nJ,
                           s_groups, &s_last_pulse_black);
  s_black_us = 0;
  for (b = 0; b < s_ngroups; b++)
  {
    s_black_us += (uint32_t)s_groups[b].t_us + STROBE_GAP_US;
  }
}

/* Colour pass of one step: the six blocks take turns, one RR_SLOT_US slot each. A block
 * that has finished (or has no colour dots) keeps its slot as a pause, so the others stay
 * at 1/6 power whatever the line looks like. */
static void fire_round_robin(void)
{
  uint16_t mask[HEAD_BLOCKS];
  uint16_t c;
  uint8_t  b;

  for (b = 0; b < HEAD_BLOCKS; b++)
  {
    mask[b] = Head_BlockMask(b);
  }
  for (c = 0; c < s_rr_max; c++)
  {
    for (b = 0; b < HEAD_BLOCKS; b++)
    {
      if (c < s_rr_turns[b])
      {
        Head_StrobeOn(mask[b]);
        HW_DelayUs(RR_SLOT_US);
        Head_StrobeOff();
      }
      else
      {
        HW_DelayUs(RR_SLOT_US);
      }
    }
    HW_WatchdogFeed();
  }
  Head_StrobeOff();
}

/* Black pass of one step: every group gets one full power pulse. */
static void fire_black(void)
{
  uint8_t g;

  for (g = 0; g < s_ngroups; g++)
  {
    uint16_t t = s_groups[g].t_us;
    uint16_t ts = HW_Micros();
    uint8_t  sampled = 0;

    Head_StrobeOn(s_groups[g].mask);
    while ((uint16_t)(HW_Micros() - ts) < t)
    {
      /* Diagnostic: VP under load, sampled once in the middle of every pulse. */
      if (!sampled && ((uint16_t)(HW_Micros() - ts) >= (t / 2U)))
      {
        uint16_t v = HW_VpSampleNow();
        sampled = 1;
        if ((v != 0U) && ((s_vp_load_min == 0U) || (v < s_vp_load_min)))
        {
          s_vp_load_min = v;
        }
      }
    }
    Head_StrobeOff();
    HW_DelayUs(STROBE_GAP_US);
  }
  Head_StrobeOff();
}

/* One motor step of the current dot line (s_quarter = 0 .. 3) with its heating:
 *   colour dots: round robin pass on every step
 *   black dots:  one full power pulse of every group on every step
 * The heating starts right after the step pulse and the step lasts until it has finished.
 * Returns 0 on success, 1 on a head SPI failure. */
static uint8_t step_line(void)
{
  uint8_t  do_color = (s_rr_max != 0U) ? 1U : 0U;
  uint8_t  do_black = (s_ngroups != 0U) ? 1U : 0U;
  uint32_t heat_us = 0;
  uint16_t table_t;
  uint16_t T;
  uint16_t t0;

  /* heating time of this step (estimate, for the step time) */
  if (do_color)
  {
    heat_us += (uint32_t)s_rr_max * HEAD_BLOCKS * (RR_SLOT_US + 3U);
    if (s_latched != 1U) { heat_us += HEAD_LOAD_TIME_US; }
  }
  if (do_black)
  {
    heat_us += s_black_us;
    if (do_color || (s_latched != 2U)) { heat_us += HEAD_LOAD_TIME_US; }
  }

  motion_begin();

  table_t = Motor_AccelTime(s_accel);
  /* The previous step was held at s_hold_T by the head. The acceleration index was set
   * back to the nearest slower table entry, which can be much slower (the table starts
   * 4654, 2876, 2221 us). Continuing at the speed the motor already has needs no
   * acceleration, so never go slower than the previous held step. */
  if ((s_hold_T != 0U) && (table_t > s_hold_T))
  {
    table_t = s_hold_T;
  }
  T = table_t;
  if (T < s_min_step_us)
  {
    T = s_min_step_us;
  }
  if ((heat_us != 0U) && ((heat_us + STEP_MARGIN_US) > T))
  {
    T = ((heat_us + STEP_MARGIN_US) > MAX_STEP_US) ? MAX_STEP_US : (uint16_t)(heat_us + STEP_MARGIN_US);
  }

  if (do_color && (T < COLOR_MIN_STEP_US))
  {
    T = COLOR_MIN_STEP_US;
  }

  wait_step_deadline();
  Motor_StepPulse();
  t0 = HW_Micros();
  s_last_step_ms = HAL_GetTick();

  if (do_color)
  {
    if (s_latched != 1U)
    {
      if (Head_Load(s_line + HEAD_BYTES) != 0U)
      {
        Head_StrobeOff();
        return 1;
      }
      s_latched = 1;
    }
    fire_round_robin();
  }
  if (do_black)
  {
    if (s_latched != 2U)
    {
      if (Head_Load(s_line) != 0U)
      {
        Head_StrobeOff();
        return 1;
      }
      s_latched = 2;
    }
    fire_black();
  }
  Head_StrobeOff();

  if ((uint16_t)(HW_Micros() - t0) >= T)
  {
    /* the heating took longer than estimated: the step ends a short rest from now */
    s_step_t0 = HW_Micros();
    s_step_T = STEP_MARGIN_US;
  }
  else
  {
    s_step_t0 = t0;
    s_step_T = T;
  }
  s_hold_T = (T > table_t) ? T : 0U;

  /* Slowed down by the head: fall back in the table at once. Otherwise advance by one
   * index per two steps only: half the acceleration of Table 3-6. The motor lost steps
   * when it sped up again right after a wide heated area (white gaps came out too short). */
  if ((T > Motor_AccelTime(s_accel)) || ((s_quarter & 1U) != 0U))
  {
    s_accel = Motor_AccelNext(s_accel, T);
  }

  HW_WatchdogFeed();
  return 0;
}

/* ----------------------------- job --------------------------------------- */

static void finish_job(void)
{
  Head_Power(0);
  s_job_active = 0;
  s_started = 0;
  /* Datasheet 3.3.6: after the head was fired, feed at least one more dot line before stopping. */
  s_feed_steps = (s_heat_pending ? STEPS_PER_LINE : 0U) + (uint32_t)s_feed_after_lines * STEPS_PER_LINE;
  s_heat_pending = 0;
  s_state = (s_feed_steps != 0U) ? PSTATE_FEEDING : PSTATE_IDLE;
}

static void task_feed(void)
{
  uint8_t n;

  if (s_feed_steps == 0U)
  {
    s_state = PSTATE_IDLE;
    return;
  }
  if (!HW_PaperPresent())
  {
    fail(PERR_NO_PAPER);                 /* never drive the motor without paper (datasheet 3.7) */
    return;
  }
  if ((s_cfg.flags & CFLAG_USE_PLATEN) && HW_PlatenOpen())
  {
    fail(PERR_PLATEN_OPEN);
    return;
  }

  s_min_step_us = Motor_MinStepTime(HW_VpMillivolt(), s_cfg.max_pps);
  n = (s_feed_steps > STEPS_PER_LINE) ? (uint8_t)STEPS_PER_LINE : (uint8_t)s_feed_steps;
  feed_steps_now(n, 0);
  s_feed_steps -= n;
  if (s_feed_steps == 0U)
  {
    s_state = PSTATE_IDLE;
  }
}

static void task_print(void)
{
  uint32_t now = HAL_GetTick();
  uint8_t  err = check_conditions();
  uint8_t  heated;

  if (err != PERR_NONE)
  {
    fail(err);
    return;
  }

  if (!s_started)
  {
    if ((s_q_count >= PREBUFFER_LINES) || s_job_end)
    {
      if (s_q_count == 0U)
      {
        finish_job();                    /* empty job */
        return;
      }
      s_started = 1;
      s_prefeed_steps = s_need_backlash ? BACKLASH_STEPS : 0U;
      s_need_backlash = 0;
    }
    else if ((now - s_data_ms) > DATA_TIMEOUT_MS)
    {
      fail(PERR_DATA_TIMEOUT);
    }
    return;
  }

  if (s_prefeed_steps != 0U)
  {
    uint8_t n = (s_prefeed_steps > STEPS_PER_LINE) ? (uint8_t)STEPS_PER_LINE : (uint8_t)s_prefeed_steps;
    feed_steps_now(n, 1);                /* constant speed at the 1st acceleration step */
    s_prefeed_steps = (uint16_t)(s_prefeed_steps - n);
    return;
  }

  if (s_quarter == 0U)
  {
    int16_t temp = HW_HeadTempC10();

    if (s_cooling)
    {
      if (temp <= TEMP_RESUME_C10) { s_cooling = 0; }
    }
    else if (temp >= TEMP_PAUSE_C10)
    {
      s_cooling = 1;
    }
    s_state = s_cooling ? PSTATE_COOLING : PSTATE_PRINTING;

    if ((s_q_count == 0U) && s_job_end)
    {
      finish_job();
      return;
    }

    if ((s_q_count == 0U) || s_cooling)
    {
      /* Nothing to print right now (PC too slow, or head too hot). */
      if ((s_q_count == 0U) && ((now - s_data_ms) > DATA_TIMEOUT_MS))
      {
        fail(PERR_DATA_TIMEOUT);
        return;
      }
      if (s_heat_pending && ((now - s_last_step_ms) >= HOLD_FEED_DELAY_MS))
      {
        /* Do not leave the paper standing on dots that were just heated. */
        s_min_step_us = Motor_MinStepTime(HW_VpMillivolt(), s_cfg.max_pps);
        feed_steps_now(STEPS_PER_LINE, 0);
        s_heat_pending = 0;
        if (s_q_count == 0U)
        {
          s_underruns++;
        }
      }
      return;
    }

    prepare_line(s_queue[s_q_head]);
  }

  if (step_line() != 0U)
  {
    fail(PERR_HEAD_SPI);
    return;
  }

  heated = ((s_rr_max != 0U) || (s_ngroups != 0U)) ? 1U : 0U;
  if (heated)
  {
    s_heat_pending = 1;
  }

  if (s_quarter < (STEPS_PER_LINE - 1U))
  {
    s_quarter++;
  }
  else
  {
    s_quarter = 0;
    if (!heated)
    {
      s_heat_pending = 0;                /* a complete blank dot line was fed */
    }
    s_q_head = (uint16_t)((s_q_head + 1U) % PRINTER_QUEUE_LINES);
    s_q_count--;
    s_lines_printed++;
  }
}

/* ----------------------------- public ------------------------------------ */

void Printer_Init(void)
{
  config_defaults();
  queue_clear();
  s_state = PSTATE_IDLE;
  s_error = PERR_NONE;
  s_last_step_ms = HAL_GetTick();
}

void Printer_Task(void)
{
  /* Stop step: the last phase stays excited for 65 ms, then the motor is released. */
  if (Motor_IsEnabled() && ((HAL_GetTick() - s_last_step_ms) >= MOTOR_STOP_HOLD_MS))
  {
    Motor_Disable();
  }

  if (!HW_PaperPresent() || ((s_cfg.flags & CFLAG_USE_PLATEN) && HW_PlatenOpen()))
  {
    s_need_backlash = 1;
  }

  switch (s_state)
  {
    case PSTATE_FEEDING:
      task_feed();
      break;
    case PSTATE_PRINTING:
    case PSTATE_COOLING:
      task_print();
      break;
    default:
      break;
  }
}

void Printer_GetConfig(PrinterConfig *cfg)
{
  *cfg = s_cfg;
}

void Printer_SetConfig(const PrinterConfig *cfg)
{
  s_cfg.e_black_uJ   = clamp16(cfg->e_black_uJ, 50, 600);
  s_cfg.e_color_uJ   = clamp16(cfg->e_color_uJ, 50, 600);
  s_cfg.tc_black_nJ  = clamp16(cfg->tc_black_nJ, 0, 6000);
  s_cfg.tc_color_nJ  = clamp16(cfg->tc_color_nJ, 0, 6000);
  s_cfg.max_pps      = clamp16(cfg->max_pps, 200, 2400);
  s_cfg.motor_mA     = clamp16(cfg->motor_mA, MOTOR_CURRENT_MIN_MA, MOTOR_CURRENT_MAX_MA);
  s_cfg.max_pulse_us = clamp16(cfg->max_pulse_us, 200, 4000);
  s_cfg.flags        = (uint8_t)(cfg->flags & (CFLAG_USE_PLATEN | CFLAG_MOTOR_REVERSE));
  Motor_SetCurrent(s_cfg.motor_mA);
}

uint8_t Printer_JobStart(void)
{
  uint8_t err;

  if (s_state != PSTATE_IDLE)
  {
    return PR_BUSY;
  }
  HW_Measure();
  err = check_conditions();
  if (err != PERR_NONE)
  {
    s_error = err;
    return PR_PRINTER_ERROR;
  }

  s_error = PERR_NONE;
  queue_clear();
  s_lines_printed = 0;
  s_underruns = 0;
  s_vp_load_min = 0;
  s_job_end = 0;
  s_started = 0;
  s_cooling = 0;
  s_quarter = 0;
  s_heat_pending = 0;
  s_prefeed_steps = 0;
  s_feed_after_lines = 0;
  s_data_ms = HAL_GetTick();

  Motor_SetCurrent(s_cfg.motor_mA);
  Head_Power(1);
  s_job_active = 1;
  s_state = PSTATE_PRINTING;
  return PR_OK;
}

uint8_t Printer_JobData(const uint8_t *lines, uint8_t count)
{
  uint8_t i;
  uint8_t k;

  if (!s_job_active || s_job_end)
  {
    return PR_NO_JOB;
  }
  if ((uint16_t)count > (uint16_t)(PRINTER_QUEUE_LINES - s_q_count))
  {
    return PR_QUEUE_FULL;
  }
  for (i = 0; i < count; i++)
  {
    uint8_t *dst = s_queue[(s_q_head + s_q_count) % PRINTER_QUEUE_LINES];
    memcpy(dst, lines + (uint32_t)i * LINE_BYTES, LINE_BYTES);
    for (k = 0; k < HEAD_BYTES; k++)
    {
      dst[HEAD_BYTES + k] &= (uint8_t)~dst[k];     /* a dot is either black or colour, black wins */
    }
    s_q_count++;
  }
  s_data_ms = HAL_GetTick();
  return PR_OK;
}

uint8_t Printer_JobEnd(uint16_t feed_after_lines)
{
  if (!s_job_active)
  {
    return PR_NO_JOB;
  }
  s_feed_after_lines = (feed_after_lines > 2000U) ? 2000U : feed_after_lines;
  s_job_end = 1;
  return PR_OK;
}

uint8_t Printer_Feed(uint16_t lines)
{
  if (s_state != PSTATE_IDLE)
  {
    return PR_BUSY;
  }
  if (!HW_PaperPresent())
  {
    s_error = PERR_NO_PAPER;
    return PR_PRINTER_ERROR;
  }
  if ((s_cfg.flags & CFLAG_USE_PLATEN) && HW_PlatenOpen())
  {
    s_error = PERR_PLATEN_OPEN;
    return PR_PRINTER_ERROR;
  }
  if (lines > 4000U)
  {
    lines = 4000U;
  }
  if (lines == 0U)
  {
    return PR_OK;
  }
  Motor_SetCurrent(s_cfg.motor_mA);
  s_feed_steps = (uint32_t)lines * STEPS_PER_LINE;
  s_state = PSTATE_FEEDING;
  return PR_OK;
}

void Printer_Cancel(void)
{
  Head_StrobeOff();
  Head_Power(0);
  queue_clear();
  s_job_active = 0;
  s_started = 0;
  s_prefeed_steps = 0;
  s_quarter = 0;
  s_feed_steps = s_heat_pending ? STEPS_PER_LINE : 0U;
  s_heat_pending = 0;
  s_state = (s_feed_steps != 0U) ? PSTATE_FEEDING : PSTATE_IDLE;
}

void Printer_ClearError(void)
{
  s_error = PERR_NONE;
}

uint8_t Printer_State(void)  { return s_state; }
uint8_t Printer_Error(void)  { return s_error; }

uint8_t Printer_Flags(void)
{
  uint8_t f = 0;

  if (HW_PaperPresent())  { f |= PFLAG_PAPER; }
  if (HW_PlatenOpen())    { f |= PFLAG_PLATEN_OPEN; }
  if (Head_IsPowered())   { f |= PFLAG_HEAD_POWER; }
  if (Motor_IsEnabled())  { f |= PFLAG_MOTOR_ON; }
  if (s_job_active)       { f |= PFLAG_JOB_ACTIVE; }
  return f;
}

uint16_t Printer_QueueFree(void)       { return (uint16_t)(PRINTER_QUEUE_LINES - s_q_count); }
uint16_t Printer_QueueUsed(void)       { return s_q_count; }
uint32_t Printer_LinesPrinted(void)    { return s_lines_printed; }
uint16_t Printer_Underruns(void)       { return s_underruns; }
uint16_t Printer_VpLoadMin(void)       { return s_vp_load_min; }
uint16_t Printer_LastPulseBlack(void)  { return s_last_pulse_black; }
uint16_t Printer_LastPulseColor(void)  { return s_last_pulse_color; }
