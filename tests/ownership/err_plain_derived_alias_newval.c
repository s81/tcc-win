#include <stdio.h>
#include <stdlib.h>

void f(char *p, char *o)
{
    char *q = p + 1;
    char *r = q;
    q = o;
    free(p);
    puts(q);
    puts(r); /* still into p */
}
