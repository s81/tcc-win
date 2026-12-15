/* a derived pointer that may leave through the returned value hands on the
   memory it points into */
#include <stdlib.h>
#include <string.h>

struct S { char *f; };

static char *ret_add(void) { char *p = strdup("abc"); char *q = p + 1; return q + 1; }
static void *ret_cast(void) { char *p = strdup("abc"); char *q = p + 1; return (void *)q; }
static char *ret_cond(int c)
{
    char *p = strdup("abc");
    char *q = p + 1;
    return c ? q : p;
}
static char *ret_chain(int c, int d)
{
    char *p = strdup("abc");
    char *q = p + 1;
    return c ? q : d ? q + 1 : (q);
}
static char *ret_elvis(void) { char *p = strdup("abc"); char *q = p + 1; return q ?: 0; }
static struct S ret_struct(void)
{
    char *p = strdup("abc");
    char *q = p + 1;
    return (struct S){ q };
}
static char *ret_nested(int c)
{
    char *p = strdup("abc");
    char *q = p + 1;
    return ({ if (c) { free(p); return 0; } q; });
}

/* the alias is made on one of two paths that go on */
static void alias_one(char *p, char *a, int c)
{
    char *q;
    if (c)
        q = p;
    else
        q = a;
    free(p);
    if (!c)
        free(q);
}

int main(void)
{
    char *s = ret_add();
    free(s - 2);
    s = ret_cast();
    free(s - 1);
    s = ret_cond(0);
    free(s);
    s = ret_chain(0, 1);
    free(s - 2);
    s = ret_elvis();
    free(s - 1);
    s = ret_struct().f;
    free(s - 1);
    s = ret_nested(0);
    free(s - 1);
    s = strdup("a");
    alias_one(s, 0, 1);
    return 0;
}
