#include <stdio.h>
#include <stdlib.h>

void f(char *p)
{
    char *q = p + 1;
    *++q = 1; /* still into p */
    free(p);
    puts(q);
}
