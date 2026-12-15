/* 'q' is only used by the nested store of a number */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void f(char **out, char *b, int *n, char *s)
{
    char *p = strdup("abc");
    char *q = p + 1;
    *out = (*n = q - b, s);
}
