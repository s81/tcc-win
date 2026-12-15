#include <stdlib.h>

char *g(int);

char *f(char *end)
{
    char *p = malloc(8);
    char *q = p + 1;
    return g(q == end);
}
