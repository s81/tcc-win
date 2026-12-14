#include <stdlib.h>
#include <stdio.h>
void f(char *p, char *o, char *o2, int c) { char *e = p + 1; if (c) { char *t; p = o; t = p + 1; p = o2; (void)t; } else { free(p); puts(e); } }
