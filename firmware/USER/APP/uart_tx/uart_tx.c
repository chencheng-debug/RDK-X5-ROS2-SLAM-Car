#include "uart_tx.h"

#include <string.h>

static void UartTx_Kick(uart_tx_t *tx, UART_HandleTypeDef *huart)
{
  uint32_t off;

  if (tx->busy != 0U)
  {
    return;
  }
  if (tx->tail == tx->head)
  {
    return;
  }

  /*
   * 硬件必须真的空闲才动手。
   *
   * HAL_UART_Transmit_DMA() 自己也会查 gState，但它是在更后面查的；这里
   * 先查一次是为了在启动前就把"发不出去"的情况挡掉，语义更清楚。
   *
   * 这里绝不"自愈"：原来有一段 HAL_UART_AbortTransmit()，发现 gState 卡在
   * BUSY_TX 就强行中止好继续发。中止会把一帧砍成两截，线上留下半截帧，
   * 接收端只能当校验失败——比丢一帧更糟。宁可这一轮不发，等下一次 Poll。
   */
  if (huart->gState != HAL_UART_STATE_READY)
  {
    return;
  }

  off = (uint32_t)tx->tail * tx->size;

  tx->busy = 1U;
  if (HAL_UART_Transmit_DMA(huart, (uint8_t *)&tx->store[off], tx->len[tx->tail]) != HAL_OK)
  {
    /* 启动失败：这一槽保持不动，下次 Poll 再试 */
    tx->busy = 0U;
  }
}

void UartTx_Init(uart_tx_t *tx, char *storage, uint32_t slot_size, uint32_t depth)
{
  tx->store = storage;
  tx->size  = slot_size;
  tx->depth = (uint8_t)depth;
  tx->head  = 0U;
  tx->tail  = 0U;
  tx->busy  = 0U;

  memset(tx->len, 0, sizeof(tx->len));
}

uint8_t UartTx_Send(uart_tx_t *tx, UART_HandleTypeDef *huart,
                    const char *text, uint32_t len)
{
  uint8_t next;

  if ((len == 0U) || (len >= tx->size))
  {
    return 0U;
  }

  /* 留一个空槽区分"满"和"空"，所以实际能排 depth-1 帧 */
  next = (uint8_t)((tx->head + 1U) & (tx->depth - 1U));
  if (next == tx->tail)
  {
    return 0U;
  }

  memcpy(&tx->store[(uint32_t)tx->head * tx->size], text, len);
  tx->len[tx->head] = (uint16_t)len;
  tx->head = next;

  /* 顺手启动一次，让空闲链路不用等到下一个 Poll */
  UartTx_Kick(tx, huart);

  return 1U;
}

void UartTx_Poll(uart_tx_t *tx, UART_HandleTypeDef *huart)
{
  UartTx_Kick(tx, huart);
}

void UartTx_OnTxCplt(uart_tx_t *tx)
{
  /*
   * 真的发完了才释放这一槽。
   *
   * HAL 是在 TC（Transmit Complete）中断里调这个回调的，也就是最后一个
   * 字节已经完全移出移位寄存器，DMA 和 USART 都不再引用这块内存。此时
   * 推进 tail 才是安全的。
   *
   * busy 为 0 说明这一轮根本没有帧在发（比如初始化之前的杂散中断），
   * 这时候推进 tail 会凭空丢掉一帧，必须挡住。
   */
  if (tx->busy == 0U)
  {
    return;
  }

  tx->tail = (uint8_t)((tx->tail + 1U) & (tx->depth - 1U));
  tx->busy = 0U;
}

void UartTx_OnError(uart_tx_t *tx, UART_HandleTypeDef *huart)
{
  /*
   * 只有 TX 方向的 DMA 错误才能跳过这一帧。
   *
   * PE / FE / NE / ORE 都是接收侧错误，HAL 处理它们时只把 RxState 复位，
   * gState 仍然停在 BUSY_TX，发送 DMA 还在跑。这时候如果误判，就会把
   * 正在发送的那一帧也跳过去，后面的帧全乱。
   */
  if ((huart->ErrorCode & HAL_UART_ERROR_DMA) == 0U)
  {
    return;
  }

  if (tx->busy != 0U)
  {
    /* DMA 已中止，这一帧只发出去一半，放弃它，继续发后面的 */
    tx->tail = (uint8_t)((tx->tail + 1U) & (tx->depth - 1U));
    tx->busy = 0U;
  }
}
