#include <stdio.h>
#include <stdlib.h>

void f(char *p, char *a, int c)
{
    char *e = p + 1;
    while (c--)
        e = a;
    free(p);
    puts(e); /* into p if the loop did not run */
}
