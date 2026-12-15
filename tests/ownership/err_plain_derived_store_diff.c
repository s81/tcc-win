#include <stdlib.h>

void f(int *n, char *b)
{
    char *p = malloc(8);
    char *q = p + 1;
    q = (q + 1);
    *n = q - b; /* stores no pointer */
}
