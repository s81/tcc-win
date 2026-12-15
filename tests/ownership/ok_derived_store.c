/* a pointer into 'p' ('q = p + 1') that is stored where it lives on keeps
   'p': no leak */
#include <stdlib.h>
#include <string.h>

struct S { char *f; int n; };
static char *gl;
static void *kept;
static void keep(void *x) { kept = x; }

static void out_param(char **out) { char *p = strdup("abc"); char *q = p + 1; *out = q; }
static void out_cond(char **out, int c) { char *p = strdup("abc"); char *q = p + 1; *out = c ? q : p; }
static void field(struct S *s) { char *p = strdup("abc"); char *q = p + 1; s->f = q; }
static void global(void) { char *p = strdup("abc"); char *q = p + 1; gl = q; }
static void elem(char **v, int i) { char *p = strdup("abc"); char *q = p + 1; v[i] = q; }
static struct S by_value(void) { char *p = strdup("abc"); char *q = p + 1; struct S s; s.f = q; return s; }
static struct S by_init(void) { char *p = strdup("abc"); char *q = p + 1; struct S s = { q, 1 }; return s; }
static char *alias(void) { char *p = strdup("abc"); char *q = p + 1; char *r = q; return r; }

/* 'r' keeps pointing into 'p' when 'q' gets a new value */
static void alias_newval(char *o)
{
    char *p = strdup("abc");
    char *q = p + 1;
    char *r = q;
    q = o + 1;
    keep(r);
    q[0] = 0;
}

static char *outer_scope(void)
{
    char *o;
    {
        char *p = strdup("abc");
        o = p + 1;
    }
    return o;
}

int main(void)
{
    char *x, *v[2], buf[4];
    struct S s;
    out_param(&x);
    free(x - 1);
    out_cond(&x, 1);
    free(x - 1);
    field(&s);
    free(s.f - 1);
    global();
    free(gl - 1);
    elem(v, 1);
    free(v[1] - 1);
    s = by_value();
    free(s.f - 1);
    s = by_init();
    free(s.f - 1);
    x = alias();
    free(x - 1);
    alias_newval(buf);
    free((char *)kept - 1);
    x = outer_scope();
    free(x - 1);
    return 0;
}
