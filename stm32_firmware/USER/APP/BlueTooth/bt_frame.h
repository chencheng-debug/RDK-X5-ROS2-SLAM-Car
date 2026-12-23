#ifndef BT_FRAME_H_INCLUDED
#define BT_FRAME_H_INCLUDED

#include <stdint.h>

/*
 * 蓝牙协议解析。纯函数，不依赖 HAL。
 *
 * 帧格式：<帧头>,<字段>...*<CS>\r\n
 * 校验和：'*' 之前所有字节之和的低 8 位，两位大写十六进制。
 *
 * 车端接收（App -> MCU）：
 *   V,v,w,seq     运动帧
 *   X             急停帧，不带 seq
 *   H,seq         心跳帧
 *
 * 车端发送（MCU -> App）。两种都是 18 字节，都在单个 BLE 通知（20 字节）内：
 *   T,v,w,flags   10Hz，实测速度 + 状态位
 *                 T,+012,-012,5*8B\r\n
 *   S,batt,slam,pts  1Hz，电池 / 建图
 *                 S,000,1,00000*88\r\n
 *
 *   v     cm/s      -100..+100    线速度
 *   w     0.01rad/s -300..+300    角速度，正值 = 左转（逆时针，REP-103）
 *   seq   0000..9999              V 和 H 共用同一个计数器
 *   flags 见 bt_link.h 的 BT_FLAG_*，单个十六进制位
 *   batt  000..999                电压 x0.1V
 *   slam  0..3                    上位机实际建图状态：0 空闲未运行
 *                                 1 运行中 2 已暂停 3 地图保存成功且已停止；
 *                                 这是 1Hz 基线，状态变化另有异步事件
 *   pts   00000..99999            地图点数
 *
 * 注意 T 帧是 **4 个字段**（v, w, flags），别再按 6 个字段去解析。
 * 电池和地图点数在 S 帧里，不在 T 帧里：把 T 帧塞成 6 个字段会变成 29 字节，
 * 超过单个 BLE 通知的 20 字节，反而引入跨包分片。
 *
 * 解析顺序固定：先校验和 → 再字段个数 → 最后数值范围。
 * 这样「校验对但越界」和「校验错」才能区分开。
 */

typedef enum
{
  BT_FRAME_NONE = 0,
  BT_FRAME_V,     /* 运动帧，车端执行 */
  BT_FRAME_X,     /* 急停帧，车端执行，不带 seq */
  BT_FRAME_H,     /* 心跳帧，车端只做序号去重 */
  BT_FRAME_T      /* 状态帧，车端只发；保留解析能力以便自检 */
} bt_frame_type_t;

typedef struct
{
  bt_frame_type_t type;
  int16_t  v;      /* cm/s */
  int16_t  w;      /* 0.01 rad/s */
  uint16_t seq;    /* V / H */
  uint8_t  flags;  /* T，见 BT_FLAG_* */
  uint16_t batt;   /* S */
  uint8_t  slam;   /* S */
  uint32_t pts;    /* S */
} bt_frame_t;

/*
 * 解析一整行，允许尾部带 '\r' / '\n'。
 * 成功返回 1 并写入 out；失败返回 0 且 out->type = BT_FRAME_NONE。
 * JSON 行（首字节 '{'）不走这里。
 */
uint8_t Bt_ParseFrame(const uint8_t *buf, uint32_t len, bt_frame_t *out);

/* '*' 之前所有字节之和的低 8 位 */
uint8_t Bt_Checksum(const uint8_t *buf, uint32_t len);

#endif
