/* '*v[i]' reads the memory, it does not keep 'p' */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void f(int i)
{
    char *v[2];
    char *p = strdup("abc");
    v[0] = p + 1;
    v[1] = p + 2;
    putchar(*v[i]);
}
