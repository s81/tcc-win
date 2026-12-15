/* the resource lives on in 'e', then in 'd', which is never handed on */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void f(void)
{
    char *d;
    {
        char *e;
        {
            char *p = strdup("abc");
            e = p + 1;
        }
        d = e + 1;
    }
    puts(d);
}
