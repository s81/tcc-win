#include <stdlib.h>
void f(int c) { char *p = malloc(8); char *q; if (c) { q = p; free(q); } else free(p); free(p); }
