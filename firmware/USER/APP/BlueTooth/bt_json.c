#include "bt_json.h"

#include <string.h>

/*
 * 找 "key" 之后的位置。键必须完整匹配，避免找 "t" 时命中 "time"。
 * 返回指向右引号后一字节的指针（通常是 ':'），找不到返回 NULL。
 */
static const char *Bt_JsonKey(const char *text, const char *key)
{
  uint32_t    klen = (uint32_t)strlen(key);
  const char *p = text;

  while ((p = strchr(p, '"')) != NULL)
  {
    if ((strncmp(p + 1, key, klen) == 0) && (p[1 + klen] == '"'))
    {
      return p + klen + 2;
    }
    p++;
  }

  return NULL;
}

/* 跳过空格和制表符 */
static const char *Bt_SkipSpace(const char *p)
{
  while ((*p == ' ') || (*p == '\t'))
  {
    p++;
  }
  return p;
}

uint32_t Bt_JsonId(const char *text)
{
  const char *p;
  uint32_t    value = 0U;

  if (text == NULL)
  {
    return 0U;
  }

  p = Bt_JsonKey(text, "id");
  if (p == NULL)
  {
    return 0U;
  }

  p = Bt_SkipSpace(p);
  if (*p != ':')
  {
    return 0U;
  }
  p = Bt_SkipSpace(p + 1);

  while ((*p >= '0') && (*p <= '9'))
  {
    value = (value * 10U) + (uint32_t)(*p - '0');
    p++;
  }

  return value;
}

uint8_t Bt_JsonStr(const char *text, const char *key, char *out, uint32_t out_size)
{
  const char *p;
  uint32_t    o = 0U;

  if ((text == NULL) || (key == NULL) || (out == NULL) || (out_size == 0U))
  {
    return 0U;
  }
  if (strlen(key) == 0U)
  {
    return 0U;
  }

  p = Bt_JsonKey(text, key);
  if (p == NULL)
  {
    return 0U;
  }

  p = Bt_SkipSpace(p);
  if (*p != ':')
  {
    return 0U;
  }
  p = Bt_SkipSpace(p + 1);

  if (*p != '"')
  {
    return 0U;
  }
  p++;

  while ((*p != '\0') && (*p != '"'))
  {
    if ((o + 1U) >= out_size)
    {
      return 0U;
    }
    out[o] = *p;
    o++;
    p++;
  }

  if (*p != '"')
  {
    return 0U;
  }

  out[o] = '\0';
  return (o > 0U) ? 1U : 0U;
}
