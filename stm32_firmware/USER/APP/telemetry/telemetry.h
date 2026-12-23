#ifndef TELEMETRY_H
#define TELEMETRY_H

#include <stdint.h>

/*
 * UART8 (PE1 = TX, PE0 = RX)：接蓝牙模块，和 App 通信。
 *
 *   TX -> T / S 状态帧，10Hz / 1Hz
 *   RX -> 收 V / X / H 帧
 *
 * 帧格式、周期、flags 的定义只有一份，在 bt_link.h，这里不重复。
 *
 * 本模块另留了一路人看的调试文本，默认关闭（tuning.h 的
 * TELEM_TEXT_ENABLE）。蓝牙是窄带链路，调试文本会把模块缓冲撑爆，
 * 表现为连上十几秒后 App 报"车端无响应"。关闭时这段代码不参与编译。
 *
 * 要调参：拔掉蓝牙，PE0/PE1 改接 USB-TTL，把 TELEM_TEXT_ENABLE 改成 1。
 * 注意打开后要在 CMakeLists.txt 里恢复 -u _printf_float，否则 %f 打不出来。
 *
 * 发送全部走 DMA，忙不过来就丢帧，不会阻塞调用任务。
 */
#define TELEM_PERIOD_MS   100U

void Telemetry_Init(void);
void Telemetry_Update(void);

/*
 * 把 UART8 发送队列里排着的帧推给 DMA。建议在 1ms 循环里每轮调用。
 *
 * 单独开这个函数而不是塞进 Telemetry_Update()，是因为 Update 在
 * TELEM_TEXT_ENABLE=0 时整体编译掉，而队列推进必须一直有效。
 */
void Telemetry_Poll(void);

/*
 * 直接往 UART8 塞一段文本，DMA 发送，不阻塞调用者。
 * 上一帧还没发完就丢弃本次（返回 0）。蓝牙状态帧也走这里，
 * 避免再定义第二个 HAL_UART_TxCpltCallback。
 */
uint8_t Telemetry_SendRaw(const char *text, uint32_t len);

#endif
