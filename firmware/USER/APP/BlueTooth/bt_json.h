#ifndef BT_JSON_H_INCLUDED
#define BT_JSON_H_INCLUDED

#include <stdint.h>

/*
 * 蓝牙 JSON 命令的极简取值。
 *
 * 不追求通用 JSON 解析：只处理扁平对象里的字符串值和数字，不做转义、
 * 不处理嵌套。App 侧四条建图命令就长这样，够用且好测。
 *
 * 输入必须以 NUL 结尾（bt_link 在分发前补）。容忍 ':' 两侧和值前的空格/制表符。
 * 键必须完整匹配："t" 不会命中 "time"。
 */

/* "id":<十进制>，找不到或没有数字返回 0 */
uint32_t Bt_JsonId(const char *text);

/*
 * 取 "key":"value" 的字符串值。
 * 成功返回 1 并把 value 写进 out（含结尾 NUL）；
 * 找不到、值不是双引号字符串、值太长、引号没闭合都返回 0。
 */
uint8_t Bt_JsonStr(const char *text, const char *key, char *out, uint32_t out_size);

#endif
