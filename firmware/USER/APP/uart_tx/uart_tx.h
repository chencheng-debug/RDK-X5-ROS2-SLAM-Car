#ifndef UART_TX_H
#define UART_TX_H

#include <stdint.h>

#include "main.h"

/*
 * 一路 UART 的非阻塞发送器：环形队列 + DMA。
 *
 * 每个串口一个实例，缓冲由调用方提供，这样 Flash 里只有一份状态机。
 * UART8（蓝牙）和 UART7（上位机定位）都走这里。
 *
 * 为什么是队列而不是单槽：
 *   单槽只有一个"正在发"的位置，DMA 还在搬上一帧时，新帧只能丢掉。
 *   9600 下 18 字节要 18.75ms，而 T 帧 100ms 就来一次、回执 37 字节要
 *   38.5ms，撞上是常态。线路占用率其实只有 21%，瓶颈不是带宽而是"没地方
 *   排队"。
 *
 * 并发模型（关键）：
 *   没有锁，也没有临界区，靠的是"每个变量只有一个写者"。
 *
 *     head  只由生产者（当前是 ImuTask）写，中断只读
 *     tail  只由 TX 完成中断写，生产者只读
 *     busy  只由生产者写，中断只写 0
 *
 *   并且 HAL_UART_Transmit_DMA() 只在生产者上下文里调用（UartTx_Send 和
 *   UartTx_Poll），中断里绝不碰 HAL。这样就不存在"中断和任务同时启动
 *   DMA"的竞态，也就不需要关中断。
 *
 *   代价是队列里排着的帧要等下一次 UartTx_Poll() 才会被推出去。调用方在
 *   1ms 循环里调它，所以帧间隔最多多 1ms——比 18.75ms 的发送时间小得多。
 */

/* 队列深度上限，必须是 2 的幂（索引用掩码取，不做除法） */
#define UART_TX_MAX_DEPTH   8U

typedef struct
{
  char    *store;                    /* 深度 × slot_size 字节 */
  uint32_t size;                     /* 每槽字节数，发送长度必须小于它 */
  uint8_t  depth;                    /* 实际槽数，2 的幂 */
  uint16_t len[UART_TX_MAX_DEPTH];   /* 每槽的有效字节数 */

  volatile uint8_t head;             /* 生产者写：下一帧放哪 */
  volatile uint8_t tail;             /* 中断写：下一帧从哪发 */
  volatile uint8_t busy;             /* DMA 正在发 tail 那一槽 */
} uart_tx_t;

/*
 * storage 必须至少有 depth * slot_size 字节，且一直有效（静态数组）。
 * depth 必须是 2 的幂，且不超过 UART_TX_MAX_DEPTH。
 */
void UartTx_Init(uart_tx_t *tx, char *storage, uint32_t slot_size, uint32_t depth);

/*
 * 排队一帧并立刻尝试启动发送。
 *
 * 返回 1 表示已入队（可能已经在发，也可能排着等）。返回 0 表示丢弃：
 * 长度非法，或者队列满了。绝不阻塞调用者。
 *
 * 注意"已入队"不等于"已上线"——真正的发送在 UartTx_Poll() 或下次
 * UartTx_Send() 里推进。
 */
uint8_t UartTx_Send(uart_tx_t *tx, UART_HandleTypeDef *huart,
                    const char *text, uint32_t len);

/*
 * 把队列里排着的帧推给 DMA。建议在 1ms 循环里每轮调用。
 *
 * 存在这个函数是因为：一帧发完只会在中断里挪 tail，如果此时队列里还有
 * 别的帧，而生产者又不马上发新帧，就得有人去启动它。放在这里而不是放在
 * 中断里，是为了让 HAL 调用只发生在一个上下文。
 */
void UartTx_Poll(uart_tx_t *tx, UART_HandleTypeDef *huart);

/*
 * TX 完成回调里调用。只挪 tail、清 busy，不碰 HAL。
 *
 * tail 必须在这里推进，不能在启动 DMA 时推进：那时数据还在搬，
 * 提前释放槽位会让生产者覆盖正在发送的字节，线上就是"前半截旧帧 +
 * 后半截新帧"。
 */
void UartTx_OnTxCplt(uart_tx_t *tx);

/*
 * 错误回调里调用。只有 TX 方向的 DMA 错误才作数：那一帧已经废了，
 * 跳过它继续发后面的。接收侧错误（PE/FE/NE/ORE）必须忽略，否则会
 * 误丢正在发送的帧。
 */
void UartTx_OnError(uart_tx_t *tx, UART_HandleTypeDef *huart);

#endif
