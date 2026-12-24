#ifndef ODOM_LINK_H
#define ODOM_LINK_H

#include <stdint.h>

/*
 * 上位机定位链路：UART7（PE8 = TX，PE7 = RX），双向。
 *
 * MCU -> 上位机，50Hz：
 *
 *   O,<seq>,<cl>,<cr>,<yaw>,<gz>,<t>,<flags>,<mode>*<CS>\r\n
 *
 *   seq    每帧加一，u32 回绕。有跳号说明中间丢了帧
 *   cl     左轮累计编码器计数，int32，有符号，正转为正
 *   cr     右轮累计编码器计数，int32，有符号，正转为正
 *   yaw    IMU 原始偏航角，毫度（deg * 1000）
 *   gz     IMU 陀螺 z 轴角速度，毫度/秒
 *   t      取计数快照那一刻的 HAL_GetTick()，ms
 *   flags  见下面的 ODOM_FLAG_*
 *   mode   建图模式，见下面的 ODOM_MODE_*
 *   CS     '*' 之前所有字节之和的低 8 位，两位大写十六进制
 *
 * 另有一条命令帧，只在需要一次性动作时插入同一条线：
 *
 *   M,<seq>,<action>*<CS>\r\n     action 3 = 保存地图
 *
 * 上位机按行首字节分流：'O' 是里程计，'M' 是命令。两条流共用一条串口，
 * 所以 PC 必须按行解析，不能假设每一行都是 O 帧。
 *
 * 上位机 -> MCU：状态改变时立即发送，默认每 500 ms 重发当前状态。
 *
 *   A,<actual_mode>*<CS>\r\n
 *
 *   actual_mode 见 ODOM_ACT_*：0 空闲、1 建图中、2 已暂停、3 已保存并停止。
 *   A 帧报告状态，不带命令序号。重发周期由 X5 的 ack_period_ms 配置。
 *
 *   收到 3 说明上位机已经保存并停下，MCU 会把期望模式拉回 0，否则 O 帧
 *   会一直让上位机重新开始建图。
 *
 *   MCU 收到合法 A 帧后通过蓝牙通知手机，并将该状态用于 S 帧。
 *
 * 上位机按相邻两帧的计数差计算每轮行程：
 *   距离(m) = 计数差 × 2π × wheel_radius_m / counts_per_wheel_rev
 * 两轮使用同一组换算参数，见 firos_mcu_bridge/config/mcu_uart.yaml。
 *
 * 丢帧不影响距离：累计值在下一帧差分时自动补回跨度，这正是发累计计数
 * 而不是增量的原因。慢速爬行时单帧计数很少，靠跨帧差分也不受影响。
 *
 * yaw / gz 必须是**原始** IMU 数据，不能换成 Heading_GetAngle()：
 * 那个函数在 IMU 掉线时返回 0，恢复后还会重新对齐零点，上位机看到的是
 * 航向突然跳到另一个零点，积分出来的轨迹会直接拐弯。
 */
#define ODOM_PERIOD_MS      20U   /* 50Hz */

/*
 * flags，上位机按位与判断。
 *
 *   bit0 编码器有效  —— 快照新鲜，控制环在跑；为 0 说明 MotorTask 停摆了
 *   bit1 IMU 有效    —— Imu_IsFresh() 通过；为 0 时 yaw/gz 是冻结值
 *   bit2 急停锁存中
 *   bit3 蓝牙遥控接管中
 *
 * bit1 用 Imu_IsFresh() 而不是 imu_data_t.valid：后者一旦置 1 永不清零，
 * IMU 拔掉后仍然是 1，会给出"一切正常"的假象。
 */
#define ODOM_FLAG_ENC_OK    0x1U
#define ODOM_FLAG_IMU_OK    0x2U
#define ODOM_FLAG_ESTOP     0x4U
#define ODOM_FLAG_REMOTE    0x8U

/*
 * 快照超过这么久没更新就认为编码器不可信，ms。
 * 控制环 10ms 更新一次，100ms 相当于连续丢了 10 次。
 */
#define ODOM_ENC_TIMEOUT_MS 100U

/*
 * O 帧里的**期望**建图模式，由蓝牙 JSON 命令写入，上位机执行后通过 A 帧
 * 回报实际状态（ODOM_ACT_*）。
 *
 * 这三个是**电平**：持续存在的状态，每帧 O 都带一次。丢一帧无所谓，
 * 20ms 后自然恢复，这正是把它塞进 50Hz 帧而不是单独发一次的原因——
 * "只发一次"的命令一旦丢了就永久丢失。
 */
#define ODOM_MODE_IDLE      0U
#define ODOM_MODE_MAPPING   1U
#define ODOM_MODE_PAUSED    2U

/*
 * A 帧里的**实际**模式，编码由上位机定义，MCU 只做透传。
 * 注意和上面的期望模式是两套值：3 在期望模式里不存在，表示保存成功且
 * 建图已停止；收到它时 MCU 把期望模式拉回 0。
 */
#define ODOM_ACT_STOPPED    0U
#define ODOM_ACT_RUNNING    1U
#define ODOM_ACT_PAUSED     2U
#define ODOM_ACT_SAVED      3U

void Odom_Init(void);

/* 按 ODOM_PERIOD_MS 发帧，建议在 1ms 的循环里调用 */
void Odom_Update(void);

/*
 * 设置期望的建图模式，由蓝牙 JSON 命令调用。
 *
 * 这是**期望值**，只代表 MCU 已经把意图连续推给上位机了，不代表上位机
 * 真的照做了。实际状态看 A 帧回执，用 Odom_GetActualMode() 读。
 */
void    Odom_SetMode(uint8_t mode);
uint8_t Odom_GetMode(void);

/*
 * 最近一帧 A 帧的 actual_mode。
 * 上电后从没收到过 A 帧时返回期望模式，保持 RDK 未升级时 S 帧的旧行为。
 */
uint8_t Odom_GetActualMode(void);

/*
 * 请求保存地图。拼一帧 M,<seq>,3，并重复发 ODOM_SAVE_REPEAT 次，
 * 每次间隔 ODOM_SAVE_RETRY_MS，重传沿用原序号。
 *
 * A 帧不回传 seq，保存并停止的结果由 actual_mode=3 表示。
 */
void Odom_RequestSave(void);

/* 由 HAL_UART_TxCpltCallback 调用（中断上下文） */
void Odom_OnTxCplt(void);

/* 由 HAL_UART_ErrorCallback 调用（中断上下文），只置标志 */
void Odom_OnUartError(void);

/*
 * 推进 UART7 的收发：先把 DMA 里新到的 A 帧搬出来解析，再把发送队列里的
 * 帧推给 DMA。建议在 1ms 循环里每轮调用。
 *
 * 中断只负责挪 tail，真正启动 DMA 必须在这里做，保证 HAL 调用
 * 只发生在任务上下文，从而不需要临界区。
 */
void Odom_Poll(void);

#endif
