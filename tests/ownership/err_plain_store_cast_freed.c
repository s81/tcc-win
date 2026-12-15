#include <stdlib.h>

void f(char *p)
{
    free(p);
    *(int *)p = 1;
}
