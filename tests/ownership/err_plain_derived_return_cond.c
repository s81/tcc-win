#include <stdlib.h>

char *f(char *a, char *b, char *end)
{
    char *p = malloc(8);
    char *q = p + 1;
    return (q == end) ? a : b;
}
