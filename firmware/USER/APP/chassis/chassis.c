/*
 * TB6612 + quadrature encoder chassis driver
 *
 *   PWM    LEFT  = PA3  TIM2_CH4
 *          RIGHT = PA2  TIM2_CH3
 *   DIR    LEFT  = PA5(AIN1) / PA4(AIN2)
 *          RIGHT = PC1(BIN1) / PC5(BIN2)
 *   STBY   tied to VCC (always enabled)
 *   ENC    LEFT  = PI5(E1A) / PI6(E1B)  TIM8_CH1/CH2
 *          RIGHT = PH10(E2A) / PH11(E2B) TIM5_CH1/CH2
 *
 * Call order: MX_*_Init() from main, then Chassis_Init(), then poll
 * Chassis_Update() from the control loop (>= 10 Hz for a sane RPM).
 */

#include "chassis.h"

#include "tim.h"

typedef struct
{
  TIM_HandleTypeDef *htim;
  uint32_t           channel;
  GPIO_TypeDef      *in1_port;
  uint16_t           in1_pin;
  GPIO_TypeDef      *in2_port;
  uint16_t           in2_pin;
  int8_t             invert;
} chassis_motor_cfg_t;

typedef struct
{
  TIM_HandleTypeDef *htim;
  int8_t             invert;
  uint8_t            is_32bit;
} chassis_encoder_cfg_t;

static const chassis_motor_cfg_t s_motor_cfg[CHASSIS_WHEEL_COUNT] =
{
  { &htim2, TIM_CHANNEL_4, GPIOA, GPIO_PIN_5, GPIOA, GPIO_PIN_4, 1 },
  { &htim2, TIM_CHANNEL_3, GPIOC, GPIO_PIN_1, GPIOC, GPIO_PIN_5, 1 },
};

/*
 * invert = +1 or -1, applied to the encoder count only.
 *
 * The right motor is mounted mirrored, so its encoder counts down while the
 * wheel drives forward. Both sides must report positive counts for forward
 * or the PID on that side runs as positive feedback.
 */
static const chassis_encoder_cfg_t s_encoder_cfg[CHASSIS_WHEEL_COUNT] =
{
  { &htim8,  1, 0 },
  { &htim5, -1, 1 },
};

static int32_t  s_encoder_total[CHASSIS_WHEEL_COUNT];
static uint32_t s_encoder_last[CHASSIS_WHEEL_COUNT];
static float    s_encoder_rpm[CHASSIS_WHEEL_COUNT];
static int16_t  s_duty[CHASSIS_WHEEL_COUNT];
static uint32_t s_update_tick;

static chassis_snapshot_t s_snap;

static uint32_t Chassis_Tim2Clock(void)
{
  uint32_t pclk1 = HAL_RCC_GetPCLK1Freq();
  uint32_t ppre1 = (RCC->CFGR & RCC_CFGR_PPRE1) >> RCC_CFGR_PPRE1_Pos;

  return (ppre1 == RCC_CFGR_PPRE1_DIV1) ? pclk1 : (pclk1 * 2U);
}

static void Chassis_ConfigPwm(void)
{
  uint32_t tim_clk = Chassis_Tim2Clock();

  uint32_t psc = 0;
  uint32_t ticks = tim_clk / CHASSIS_PWM_FREQ_HZ;
  while (ticks > 65536U)
  {
    psc++;
    ticks = tim_clk / (CHASSIS_PWM_FREQ_HZ * (psc + 1U));
  }

  __HAL_TIM_SET_PRESCALER(&htim2, psc);
  __HAL_TIM_SET_AUTORELOAD(&htim2, ticks - 1U);
  htim2.Instance->EGR = TIM_EGR_UG;
}

static void Chassis_ConfigEncoderPins(void)
{
  GPIO_InitTypeDef gpio = {0};

  gpio.Mode  = GPIO_MODE_AF_PP;
  gpio.Pull  = GPIO_PULLUP;
  gpio.Speed = GPIO_SPEED_FREQ_HIGH;

  /* Left: PI5 = TIM8_CH1, PI6 = TIM8_CH2 (AF3) */
  gpio.Pin       = GPIO_PIN_5 | GPIO_PIN_6;
  gpio.Alternate = GPIO_AF3_TIM8;
  HAL_GPIO_Init(GPIOI, &gpio);

  /* Right: PH10 = TIM5_CH1, PH11 = TIM5_CH2 (AF2) */
  gpio.Pin       = GPIO_PIN_10 | GPIO_PIN_11;
  gpio.Alternate = GPIO_AF2_TIM5;
  HAL_GPIO_Init(GPIOH, &gpio);
}

static void Chassis_ConfigEncoder(void)
{
  TIM_Encoder_InitTypeDef enc = {0};
  enc.EncoderMode   = TIM_ENCODERMODE_TI12;
  enc.IC1Polarity   = TIM_ICPOLARITY_RISING;
  enc.IC1Selection  = TIM_ICSELECTION_DIRECTTI;
  enc.IC1Prescaler  = TIM_ICPSC_DIV1;
  enc.IC1Filter     = CHASSIS_ENCODER_FILTER;
  enc.IC2Polarity   = TIM_ICPOLARITY_RISING;
  enc.IC2Selection  = TIM_ICSELECTION_DIRECTTI;
  enc.IC2Prescaler  = TIM_ICPSC_DIV1;
  enc.IC2Filter     = CHASSIS_ENCODER_FILTER;

  HAL_TIM_Encoder_Init(&htim8, &enc);
  HAL_TIM_Encoder_Init(&htim5, &enc);

  /* The hall outputs are open drain, so the internal pull-ups are what give
   * them a defined high level. Without them the floating inputs pick up PWM
   * and motor noise and the counters drift while the wheels stand still. */
  Chassis_ConfigEncoderPins();
}

static void Chassis_ApplyDuty(const chassis_motor_cfg_t *cfg, int16_t duty)
{
  if (duty > (int16_t)CHASSIS_DUTY_MAX)
  {
    duty = (int16_t)CHASSIS_DUTY_MAX;
  }
  else if (duty < -(int16_t)CHASSIS_DUTY_MAX)
  {
    duty = -(int16_t)CHASSIS_DUTY_MAX;
  }

  int16_t applied = (int16_t)(duty * cfg->invert);

  if (applied > 0)
  {
    HAL_GPIO_WritePin(cfg->in1_port, cfg->in1_pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(cfg->in2_port, cfg->in2_pin, GPIO_PIN_RESET);
  }
  else if (applied < 0)
  {
    HAL_GPIO_WritePin(cfg->in1_port, cfg->in1_pin, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(cfg->in2_port, cfg->in2_pin, GPIO_PIN_SET);
  }
  else
  {
    HAL_GPIO_WritePin(cfg->in1_port, cfg->in1_pin, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(cfg->in2_port, cfg->in2_pin, GPIO_PIN_RESET);
  }

  uint32_t period = __HAL_TIM_GET_AUTORELOAD(cfg->htim);
  uint32_t magnitude = (uint32_t)(applied < 0 ? -applied : applied);
  __HAL_TIM_SET_COMPARE(cfg->htim, cfg->channel,
                        (period + 1U) * magnitude / CHASSIS_DUTY_MAX);
}

static int32_t Chassis_ReadDelta(chassis_wheel_t wheel)
{
  const chassis_encoder_cfg_t *cfg = &s_encoder_cfg[wheel];

  uint32_t raw = __HAL_TIM_GET_COUNTER(cfg->htim);
  int32_t delta;

  if (cfg->is_32bit)
  {
    delta = (int32_t)(raw - s_encoder_last[wheel]);
  }
  else
  {
    delta = (int32_t)(int16_t)(uint16_t)(raw - s_encoder_last[wheel]);
  }

  s_encoder_last[wheel] = raw;
  return delta * cfg->invert;
}

void Chassis_Init(void)
{
  Chassis_ConfigPwm();
  Chassis_ConfigEncoder();

  for (uint32_t i = 0; i < CHASSIS_WHEEL_COUNT; i++)
  {
    HAL_GPIO_WritePin(s_motor_cfg[i].in1_port, s_motor_cfg[i].in1_pin, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(s_motor_cfg[i].in2_port, s_motor_cfg[i].in2_pin, GPIO_PIN_RESET);
    __HAL_TIM_SET_COMPARE(s_motor_cfg[i].htim, s_motor_cfg[i].channel, 0);
    HAL_TIM_PWM_Start(s_motor_cfg[i].htim, s_motor_cfg[i].channel);

    __HAL_TIM_SET_COUNTER(s_encoder_cfg[i].htim, 0);
    s_encoder_last[i]  = 0;
    s_encoder_total[i] = 0;
    s_encoder_rpm[i]   = 0.0f;
    HAL_TIM_Encoder_Start(s_encoder_cfg[i].htim, TIM_CHANNEL_ALL);
  }

  s_update_tick = HAL_GetTick();
}

void Chassis_Update(void)
{
  uint32_t now = HAL_GetTick();
  uint32_t elapsed = now - s_update_tick;

  if (elapsed == 0)
  {
    return;
  }
  s_update_tick = now;

  for (uint32_t i = 0; i < CHASSIS_WHEEL_COUNT; i++)
  {
    int32_t delta = Chassis_ReadDelta((chassis_wheel_t)i);
    s_encoder_total[i] += delta;
    s_encoder_rpm[i] = (float)delta * 60000.0f /
                       ((float)elapsed * CHASSIS_COUNTS_PER_REV);
  }

  /*
   * 计数和时刻作为一个整体发布。中间被更高优先级的任务打断时，读的人会
   * 看到"新计数 + 旧时刻"或者反过来，那样算出来的速度和距离都是错的。
   * 三个字段一共 12 字节，关中断几个指令周期就写完，代价可以忽略。
   */
  uint32_t primask = __get_PRIMASK();
  __disable_irq();
  s_snap.count_l = s_encoder_total[CHASSIS_WHEEL_LEFT];
  s_snap.count_r = s_encoder_total[CHASSIS_WHEEL_RIGHT];
  s_snap.tick    = now;
  __set_PRIMASK(primask);
}

void Chassis_SetDuty(chassis_wheel_t wheel, int16_t duty)
{
  if (wheel >= CHASSIS_WHEEL_COUNT)
  {
    return;
  }
  s_duty[wheel] = duty;
  Chassis_ApplyDuty(&s_motor_cfg[wheel], duty);
}

int16_t Chassis_GetDuty(chassis_wheel_t wheel)
{
  if (wheel >= CHASSIS_WHEEL_COUNT)
  {
    return 0;
  }
  return s_duty[wheel];
}

void Chassis_SetDutyLR(int16_t left, int16_t right)
{
  Chassis_SetDuty(CHASSIS_WHEEL_LEFT, left);
  Chassis_SetDuty(CHASSIS_WHEEL_RIGHT, right);
}

void Chassis_Stop(void)
{
  Chassis_SetDutyLR(0, 0);
}

int32_t Chassis_GetCount(chassis_wheel_t wheel)
{
  if (wheel >= CHASSIS_WHEEL_COUNT)
  {
    return 0;
  }
  return s_encoder_total[wheel];
}

float Chassis_GetRpm(chassis_wheel_t wheel)
{
  if (wheel >= CHASSIS_WHEEL_COUNT)
  {
    return 0.0f;
  }
  return s_encoder_rpm[wheel];
}

void Chassis_ResetCount(chassis_wheel_t wheel)
{
  if (wheel >= CHASSIS_WHEEL_COUNT)
  {
    return;
  }
  s_encoder_total[wheel] = 0;
  s_encoder_last[wheel] = __HAL_TIM_GET_COUNTER(s_encoder_cfg[wheel].htim);
}

void Chassis_GetSnapshot(chassis_snapshot_t *out)
{
  uint32_t primask = __get_PRIMASK();

  __disable_irq();
  *out = s_snap;
  __set_PRIMASK(primask);
}
