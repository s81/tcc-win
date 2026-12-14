#include <stdlib.h>

int f(char *end)
{
    char *p = malloc(8);
    char *q = p + 1;
    return q == end;
}
