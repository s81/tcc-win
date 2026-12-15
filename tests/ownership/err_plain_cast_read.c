/* '*(int *)p' reads the memory */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int f(char *p)
{
    free(p);
    return *(int *)p;
}
