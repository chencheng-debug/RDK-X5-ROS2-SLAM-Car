#include "bt_frame.h"

#include <stddef.h>
#include <string.h>

#define BT_MAX_FIELDS   8U

static uint8_t Bt_IsDigit(uint8_t c)
{
  return (uint8_t)((c >= (uint8_t)'0') && (c <= (uint8_t)'9'));
}

/* '0'..'9' 'A'..'F' -> 0..15，非法返回 0xFF */
static uint8_t Bt_HexVal(uint8_t c)
{
  if ((c >= (uint8_t)'0') && (c <= (uint8_t)'9'))
  {
    return (uint8_t)(c - (uint8_t)'0');
  }
  if ((c >= (uint8_t)'A') && (c <= (uint8_t)'F'))
  {
    return (uint8_t)(c - (uint8_t)'A' + 10U);
  }
  return 0xFFU;
}

/* [+-]ddd，必须正好 4 个字符，解析后检查范围 */
static uint8_t Bt_ParseSigned3(const uint8_t *s, int16_t lo, int16_t hi, int16_t *out)
{
  int16_t value = 0;

  if ((s[0] != (uint8_t)'+') && (s[0] != (uint8_t)'-'))
  {
    return 0U;
  }

  for (uint32_t i = 1U; i <= 3U; i++)
  {
    if (Bt_IsDigit(s[i]) == 0U)
    {
      return 0U;
    }
    value = (int16_t)((value * 10) + (int16_t)(s[i] - (uint8_t)'0'));
  }

  if (s[0] == (uint8_t)'-')
  {
    value = (int16_t)(-value);
  }

  if ((value < lo) || (value > hi))
  {
    return 0U;
  }

  *out = value;
  return 1U;
}

/* 定长无符号十进制，必须正好 width 位，允许前导零 */
static uint8_t Bt_ParseFixed(const uint8_t *s, uint32_t width, uint32_t hi, uint32_t *out)
{
  uint32_t value = 0U;

  for (uint32_t i = 0U; i < width; i++)
  {
    if (Bt_IsDigit(s[i]) == 0U)
    {
      return 0U;
    }
    value = (value * 10U) + (uint32_t)(s[i] - (uint8_t)'0');
  }

  if (value > hi)
  {
    return 0U;
  }

  *out = value;
  return 1U;
}

uint8_t Bt_Checksum(const uint8_t *buf, uint32_t len)
{
  uint8_t sum = 0U;

  for (uint32_t i = 0U; i < len; i++)
  {
    sum = (uint8_t)(sum + buf[i]);
  }

  return sum;
}

uint8_t Bt_ParseFrame(const uint8_t *buf, uint32_t len, bt_frame_t *out)
{
  uint32_t start[BT_MAX_FIELDS];
  uint32_t width[BT_MAX_FIELDS];
  uint32_t count = 0U;
  uint32_t field_start = 0U;
  uint32_t star;
  uint32_t i;
  uint8_t  hi_nib;
  uint8_t  lo_nib;
  uint8_t  want;
  int16_t  v;
  int16_t  w;
  uint32_t number;

  if ((buf == NULL) || (out == NULL))
  {
    return 0U;
  }

  /* 先清零，保证没赋值的字段不会残留上一次调用的垃圾值 */
  memset(out, 0, sizeof(*out));
  out->type = BT_FRAME_NONE;

  /* 容忍尾部 CR/LF */
  while ((len > 0U) && ((buf[len - 1U] == (uint8_t)'\r') || (buf[len - 1U] == (uint8_t)'\n')))
  {
    len--;
  }
  if (len < 4U)
  {
    return 0U;
  }

  /* 定位 '*'，它后面必须正好两位十六进制，不能有其他字符 */
  star = len;
  for (i = 0U; i < len; i++)
  {
    if (buf[i] == (uint8_t)'*')
    {
      star = i;
      break;
    }
  }
  if ((star == len) || ((star + 3U) != len))
  {
    return 0U;
  }

  hi_nib = Bt_HexVal(buf[star + 1U]);
  lo_nib = Bt_HexVal(buf[star + 2U]);
  if ((hi_nib == 0xFFU) || (lo_nib == 0xFFU))
  {
    return 0U;
  }

  want = (uint8_t)((uint8_t)(hi_nib << 4) | lo_nib);
  if (Bt_Checksum(buf, star) != want)
  {
    return 0U;
  }

  /* 只切 '*' 之前的部分 */
  for (i = 0U; i <= star; i++)
  {
    if ((i == star) || (buf[i] == (uint8_t)','))
    {
      if (count >= BT_MAX_FIELDS)
      {
        return 0U;
      }
      start[count] = field_start;
      width[count] = i - field_start;
      count++;
      field_start = i + 1U;
    }
  }

  if (width[0] != 1U)
  {
    return 0U;
  }

  switch (buf[start[0]])
  {
    case 'V':
      if (count != 4U)
      {
        return 0U;
      }
      if ((width[1] != 4U) || (width[2] != 4U) || (width[3] != 4U))
      {
        return 0U;
      }
      if (Bt_ParseSigned3(&buf[start[1]], -100, 100, &v) == 0U)
      {
        return 0U;
      }
      if (Bt_ParseSigned3(&buf[start[2]], -300, 300, &w) == 0U)
      {
        return 0U;
      }
      if (Bt_ParseFixed(&buf[start[3]], 4U, 9999U, &number) == 0U)
      {
        return 0U;
      }
      out->type = BT_FRAME_V;
      out->v = v;
      out->w = w;
      out->seq = (uint16_t)number;
      return 1U;

    case 'X':
      if (count != 1U)
      {
        return 0U;
      }
      out->type = BT_FRAME_X;
      return 1U;

    case 'H':
      if (count != 2U)
      {
        return 0U;
      }
      if (width[1] != 4U)
      {
        return 0U;
      }
      if (Bt_ParseFixed(&buf[start[1]], 4U, 9999U, &number) == 0U)
      {
        return 0U;
      }
      out->type = BT_FRAME_H;
      out->seq = (uint16_t)number;
      return 1U;

    case 'T':
      /*
       * T 帧是 4 个字段：T,<v>,<w>,<flags>。
       *
       * 这里曾经写成 6 个字段（T,v,w,batt,slam,pts），但固件从头到尾只发
       * 4 个。车端不解析 T 帧，所以那段代码从未被测到；而 bt_frame.h 的
       * 文档照抄了 6 字段，App 按文档写的解析器就会去数第 4、5 个逗号，
       * 越过行尾到下一帧里找，表现为 T 帧校验失败、报出跨帧的乱码。
       */
      if (count != 4U)
      {
        return 0U;
      }
      if ((width[1] != 4U) || (width[2] != 4U) ||
          (width[3] < 1U) || (width[3] > 2U))
      {
        return 0U;
      }
      if (Bt_ParseSigned3(&buf[start[1]], -100, 100, &v) == 0U)
      {
        return 0U;
      }
      if (Bt_ParseSigned3(&buf[start[2]], -300, 300, &w) == 0U)
      {
        return 0U;
      }
      out->v = v;
      out->w = w;

      /* flags 是 %X，1~2 位十六进制 */
      hi_nib = Bt_HexVal(buf[start[3]]);
      if (hi_nib == 0xFFU)
      {
        return 0U;
      }
      if (width[3] == 2U)
      {
        lo_nib = Bt_HexVal(buf[start[3] + 1U]);
        if (lo_nib == 0xFFU)
        {
          return 0U;
        }
        out->flags = (uint8_t)((hi_nib << 4) | lo_nib);
      }
      else
      {
        out->flags = hi_nib;
      }
      out->type = BT_FRAME_T;
      return 1U;

    default:
      return 0U;
  }
}
