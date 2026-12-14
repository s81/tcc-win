#include <stdlib.h>
#include <stdio.h>
#include <string.h>
struct A { char arr[4]; };
void f(void) { char *p = malloc(8); char *q = ((struct A *)(strchr)(p, 0x78))->arr; free(p); puts(q); }
