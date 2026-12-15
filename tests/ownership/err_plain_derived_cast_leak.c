/* 'r' points into 'p', it does not keep it */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void f(void)
{
    char *p = strdup("abc");
    char *q = p + 1;
    char *r = (char *)q;
    puts(r);
}
