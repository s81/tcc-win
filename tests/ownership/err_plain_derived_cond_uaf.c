/* both values of '?:' point into 'p' */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void f(int c)
{
    char *p = strdup("abc");
    char *q = p + 1;
    char *r = c ? q : q + 1;
    free(p);
    *r = 0;
}
