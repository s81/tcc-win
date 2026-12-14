#include <stdlib.h>
#include <stdio.h>
void f(char *p, char *o, int c) { char *e = p + 1; if (c) p = o; else { free(p); puts(e); } }
