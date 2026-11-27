/**
 * @file text_validation.c
 * @brief 文本校验：UTF-8 编码、控制字符及单行或多行格式检查。
 */

#include "message_router.h"

bool chat_text_is_valid(const char *text, size_t length, bool multiline)
{
    if (text == NULL || length == 0) {
        return false;
    }
    const unsigned char *s = (const unsigned char *)text;
    for (size_t i = 0; i < length;) {
        unsigned char c = s[i++];
        if (c < 0x80) {
            if (c < 0x20 && !(multiline && (c == '\n' || c == '\r' || c == '\t'))) {
                return false;
            }
            if (c == 0x7f) {
                return false;
            }
            continue;
        }
        unsigned count;
        uint32_t value;
        uint32_t minimum;
        if (c >= 0xc2 && c <= 0xdf) {
            count = 1; value = c & 0x1f; minimum = 0x80;
        } else if (c >= 0xe0 && c <= 0xef) {
            count = 2; value = c & 0x0f; minimum = 0x800;
        } else if (c >= 0xf0 && c <= 0xf4) {
            count = 3; value = c & 0x07; minimum = 0x10000;
        } else {
            return false;
        }
        if (count > length - i) {
            return false;
        }
        while (count--) {
            unsigned char next = s[i++];
            if ((next & 0xc0) != 0x80) {
                return false;
            }
            value = (value << 6) | (next & 0x3f);
        }
        if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) {
            return false;
        }
        // 拒绝 Unicode C1 控制字符。
        if (value >= 0x80 && value <= 0x9f) {
            return false;
        }
    }
    return true;
}
