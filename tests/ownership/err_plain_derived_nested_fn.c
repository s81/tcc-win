#include <stdlib.h>
#include <string.h>
void f(void) { char *p = malloc(8); char *q = strcpy((strchr)(p, '/'), "x"); free(q); }
