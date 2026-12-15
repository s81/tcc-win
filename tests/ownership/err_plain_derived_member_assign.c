/* 's = t' replaces the only pointer into 'p' */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct S { char *f; };
void f(void)
{
    struct S s, t = { 0 };
    {
        char *p = strdup("abc");
        s.f = p + 1;
        s = t;
    }
}
