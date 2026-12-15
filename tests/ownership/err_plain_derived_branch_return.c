#include <stdio.h>
#include <stdlib.h>

void f(char *p, int c)
{
    char *e;
    if (c)
        e = p + 1;
    else
        return;
    free(p);
    puts(e);
}
