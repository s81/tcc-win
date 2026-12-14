#include <stdlib.h>
#include <stdio.h>
void f(void) { char *p = malloc(8); char *old = p; char *e = p + 1; p = malloc(9); free(p); free(old); puts(e); }
