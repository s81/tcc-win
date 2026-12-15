/* 'e' is never handed on: each round leaks */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void f(int n)
{
    char *e;
    while (n--) {
        char *p = strdup("abc");
        e = p + 1;
        puts(e);
    }
}
