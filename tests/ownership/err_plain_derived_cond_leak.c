/* 'r' may point into 'p', it does not keep it */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void f(int c, char *b)
{
    char *p = strdup("abc");
    char *q = p + 1;
    char *r;
    r = c ? q : b;
    puts(r);
}
