#include "uart_rx.h"

static uint8_t UartRx_Begin(uart_rx_t *rx)
{
  if ((rx == NULL) || (rx->huart == NULL) || (rx->huart->hdmarx == NULL))
  {
    return 0U;
  }

  /* Circular mode keeps the stream running without a restart from the task. */
  rx->huart->hdmarx->Init.Mode = DMA_CIRCULAR;
  if (HAL_DMA_Init(rx->huart->hdmarx) != HAL_OK)
  {
    return 0U;
  }

  rx->read = 0U;

  return (HAL_UART_Receive_DMA(rx->huart, rx->buf, rx->size) == HAL_OK) ? 1U : 0U;
}

void UartRx_Init(uart_rx_t *rx, UART_HandleTypeDef *huart, uint8_t *buf, uint32_t size)
{
  rx->huart   = huart;
  rx->buf     = buf;
  rx->size    = size;
  rx->read    = 0U;
  rx->restart = 0U;
}

void UartRx_Start(uart_rx_t *rx)
{
  (void)UartRx_Begin(rx);
}

void UartRx_OnError(uart_rx_t *rx)
{
  if (rx != NULL)
  {
    rx->restart = 1U;
  }
}

int32_t UartRx_Read(uart_rx_t *rx, uint8_t *out, uint32_t cap, uint32_t *dropped)
{
  uint32_t remaining;
  uint32_t pos;
  uint32_t n = 0U;
  uint32_t drop = 0U;

  if (dropped != NULL)
  {
    *dropped = 0U;
  }

  if ((rx == NULL) || (rx->huart == NULL) || (rx->huart->hdmarx == NULL) || (out == NULL))
  {
    return -1;
  }

  /* 出错后 HAL 会把 RxState 复位；restart 是中断侧的冗余信号 */
  if ((rx->restart != 0U) || (rx->huart->RxState != HAL_UART_STATE_BUSY_RX))
  {
    rx->restart = 0U;
    if (UartRx_Begin(rx) == 0U)
    {
      return -1;
    }
    return 0;
  }

  remaining = __HAL_DMA_GET_COUNTER(rx->huart->hdmarx);

  /* NDTR 被中止或异常污染时不能拿去做减法，否则会多算一整圈 */
  if (remaining > rx->size)
  {
    rx->restart = 1U;
    return -1;
  }

  pos = (rx->size - remaining) % rx->size;

  /*
   * 不管 cap 够不够都把新字节消费完：留下的那部分记 dropped。
   * 循环上限就是缓冲大小一圈，绝不会卡住调用它的任务。
   */
  while (rx->read != pos)
  {
    uint8_t byte = rx->buf[rx->read];

    rx->read = (rx->read + 1U) % rx->size;

    if (n < cap)
    {
      out[n++] = byte;
    }
    else
    {
      drop++;
    }
  }

  if (dropped != NULL)
  {
    *dropped = drop;
  }

  return (int32_t)n;
}
