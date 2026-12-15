#include <stdlib.h>

void f(char *p, int c)
{
    char *q;
    if (c)
        q = p;
    else
        return;
    free(q);
    free(p);
}
