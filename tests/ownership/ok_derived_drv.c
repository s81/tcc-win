/* results of strchr ... that point into 'p': patterns that are not
   errors.  '(strchr)' calls the function, not the <string.h> macro */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

struct S { char *f; };
static void *kept;
static void keep(void *x) { kept = x; }

/* a ternary in the other operand: the result still points into 'p' */
static char *skip_colon(int skip)
{
    char *p = strdup("a:b");
    return (strchr)(p, ':') + (skip ? 1 : 0) - 1;
}

/* kept: a pointer into 'q', which points into 'p': 'p' is handed on */
static void keep_inner(void)
{
    char *p = strdup("ab");
    char *q = p + 0;
    keep((strchr)(q, 'a'));
}

/* a store in the initializer that is not the declaration's own */
static char *literal(void)
{
    char *p = strdup("ab");
    char *q = (struct S){ .f = (strchr)(p, 'a') }.f;
    return q;
}

/* '&strchr(p, c)[i]' points into 'p' */
static char *addr(void)
{
    char *p = strdup("ab");
    return &(strchr)(p, 'b')[-1];
}

int main(void)
{
    char *s = skip_colon(0);
    free(s);
    keep_inner();
    free(kept);
    s = literal();
    free(s);
    s = addr();
    free(s);
    return 0;
}
