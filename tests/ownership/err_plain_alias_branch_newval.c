#include <stdlib.h>
#include <stdio.h>
void f(char *p, char *o, int c) { char *q = p; if (c) p = o; else { free(p); puts(q); } }
