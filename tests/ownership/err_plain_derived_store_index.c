/* only an index is computed from 'q': '*out' does not keep 'p' */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void f(char **out, char *b, char **tab)
{
    char *p = strdup("abc");
    char *q = p + 1;
    *out = tab[q - b];
}
