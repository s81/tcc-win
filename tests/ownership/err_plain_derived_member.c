#include <stdlib.h>
#include <stdio.h>
void f(char (*m)[4]) { char *q = &m[1][2]; free(m); puts(q); }
