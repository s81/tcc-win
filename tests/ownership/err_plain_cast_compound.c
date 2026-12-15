/* '*(int *)p += 1' uses the memory */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void f(char *p)
{
    free(p);
    *(int *)p += 1;
}
