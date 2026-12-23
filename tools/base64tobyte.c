/* 어셈블리의 .base64 "…" 줄을 .byte 줄로 바꾼다.
 * gcc 14 이상은 문자열 상수를 .base64 로 내는데, binutils 2.42 이하의 as 는 이 지시어를 모른다.
 * 런타임 어셈블리(와 그걸 품은 bootstrap/hanc.s)를 옛 binutils 에서도 빌드되게 하려고 거른다.
 * 사용:  tools/base64tobyte < 입력.s > 출력.s   (다른 줄은 그대로 지나감) */
#include <stdio.h>
#include <string.h>

static int val(int c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

int main(void) {
    static char line[1 << 20];
    while (fgets(line, sizeof line, stdin)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (strncmp(p, ".base64", 7) != 0 || (p[7] != ' ' && p[7] != '\t')) {
            fputs(line, stdout);
            continue;
        }
        p += 7;
        unsigned acc = 0;
        int bits = 0, n = 0;
        for (; *p && *p != '\n'; p++) {
            int v = val((unsigned char)*p);
            if (v < 0) continue; /* 따옴표·쉼표·공백·'=' 는 건너뜀 */
            acc = (acc << 6) | (unsigned)v;
            bits += 6;
            if (bits >= 8) {
                bits -= 8;
                if (n % 16 == 0) printf("%s\t.byte\t", n ? "\n" : "");
                else putchar(',');
                printf("%u", (acc >> bits) & 0xffu);
                n++;
            }
        }
        if (n) putchar('\n');
    }
    return 0;
}
