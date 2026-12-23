#ifndef UART_RX_H
#define UART_RX_H

#include <stdint.h>

#include "main.h"

/*
 * 一路 UART 的非阻塞接收泵：DMA 循环缓冲 + 按 NDTR 增量搬运。
 *
 * 每个串口一个实例，缓冲由调用方提供。USART6（IMU）和 UART8（蓝牙）都走这里。
 *
 * 为什么是循环模式：
 *   DMA 自己转圈，任务不需要在每帧之间重启它。任务只需要看 NDTR 变没变，
 *   把新到的字节搬走。任务偶尔晚一两毫秒也不会丢数据，只要不落后一整圈。
 *
 * 并发模型：
 *   read / restart 只由任务上下文写；restart 由中断置 1（UartRx_OnError），
 *   所以是 volatile。DMA 只写 buf，任务只读已经搬完的部分。
 *
 * HAL 的接收状态是唯一真相：出错后 HAL 会把 RxState 复位成 READY 并中止
 * 接收 DMA，所以每次读取前检查 RxState，不在 BUSY_RX 就重新拉起，
 * 不需要依赖每个串口各自写一遍错误恢复逻辑。
 */

typedef struct
{
  UART_HandleTypeDef *huart;
  uint8_t            *buf;      /* 由调用方提供，至少 size 字节 */
  uint32_t            size;
  uint32_t            read;     /* 任务上下文写：下一字节从哪读 */
  volatile uint8_t    restart;  /* 中断置 1：下一轮重新启动 DMA */
} uart_rx_t;

/*
 * 初始化并启动接收。huart 必须已经 HAL_UART_Init 过，且 hdmarx 已配置。
 * buf 必须一直有效（静态数组），生命周期不短于 rx。
 */
void UartRx_Init(uart_rx_t *rx, UART_HandleTypeDef *huart, uint8_t *buf, uint32_t size);
void UartRx_Start(uart_rx_t *rx);

/* 由 HAL_UART_ErrorCallback 调用（中断上下文），只置标志。 */
void UartRx_OnError(uart_rx_t *rx);

/*
 * 取走所有新到的字节。
 *
 * 返回写入 out 的字节数（可能小于本次 DMA 新到的数量，超出的记入 dropped）；
 * 返回 -1 表示缓冲区状态异常，内部已安排重启，调用方只需记一次错误。
 *
 * 无论 cap 多小都会把 DMA 缓冲里的新字节全部消费掉，不会因为调用方暂时
 * 没地方放就卡住写指针——那是丢数据变成"永久落后一整圈"的根源。
 *
 * 建议在 1~10ms 的循环里调用，保证不落后一整圈。
 */
int32_t UartRx_Read(uart_rx_t *rx, uint8_t *out, uint32_t cap, uint32_t *dropped);

#endif
