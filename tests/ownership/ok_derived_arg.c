/* a derived pointer inside an argument hands on the memory it points into;
   '(strchr)' calls the function, not the <string.h> macro */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static char *kept;
static void keep(void *x) { kept = x; }
static char *same(char *x) { return x; }

static void arg_add(void) { char *p = strdup("abc"); char *q = p + 1; keep(q + 1); }
static void arg_cast(void) { char *p = strdup("abc"); char *q = p + 1; keep((void *)q); }
static char *ret_arg(void) { char *p = strdup("abc"); char *q = p + 1; return same(same(q + 1)); }

/* a strchr result that was dropped is not taken for the next value */
static void dropped(char *p, char *a)
{
    char *x, *y;
    x = ((strchr)(p, 'a'), a);
    y = ({ (strchr)(p, 'a'); a; });
    free(p);
    puts(x);
    puts(y);
}

int main(void)
{
    arg_add();
    free(kept - 2);
    arg_cast();
    free(kept - 1);
    kept = ret_arg();
    free(kept - 2);
    kept = strdup("a");
    dropped(kept, "ok");
    return 0;
}
