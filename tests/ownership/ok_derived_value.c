/* pointers into 'p' that are handed on through '?:', a new value of their
   own, a nested store or a pointer of an outer block: no leak */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *gl;
static void *kept;
static void keep(void *x) { kept = x; }

static char *self_paren(void) { char *p = strdup("abc"); char *q = p + 1; q = (q + 1); return q; }
static char *self_cond(int c) { char *p = strdup("abc"); char *q = p + 1; q = c ? q + 1 : q; return q; }
static char *self_alias(void) { char *e; { char *p = strdup("abc"); e = p; e = e + 1; } return e; }
static char *cond(int c, char *s) { char *p = strdup("abc"); char *q = p + 1; char *r = c ? q : s; return r; }
static void nested(char **out) { char *p = strdup("abc"); char *q = p + 1, *r; *out = r = q; }
static void comma(char **out, char *s) { char *p = strdup("abc"); char *q = p + 1; *out = (s, q); }

/* kept by the global on one path, released on the other */
static void global_or_free(int c) { char *p = strdup("abc"); if (c) gl = p + 1; else free(p); }

/* 'r' may point elsewhere: it is not invalid after 'free(p)' */
static int cond_free(int c, char *s)
{
    char *p = strdup("abc");
    char *q = p + 1;
    char *r = c ? q : s;
    free(p);
    return c ? 0 : *r;
}

static char *loop_break(int n)
{
    char *e = 0;
    while (n--) {
        char *p = strdup("abc");
        if (n == 1) {
            e = p + 1;
            break;
        }
        free(p);
    }
    return e;
}

static void loop_free(int n)
{
    char *e = 0;
    while (n--) {
        char *p = strdup("abc");
        if (e)
            free(e - 1);
        e = p + 1;
    }
    if (e)
        free(e - 1);
}

static char *two_blocks(void)
{
    char *d;
    {
        char *e;
        {
            char *p = strdup("abc");
            e = p + 1;
        }
        d = e + 1;
    }
    return d;
}

static void element(int i)
{
    char *v[2];
    char *p = strdup("abc");
    v[0] = p + 1;
    v[1] = p + 1;
    keep(v[i]);
}

int main(void)
{
    char *x;
    free(self_paren() - 2);
    free(self_cond(1) - 2);
    free(self_alias() - 1);
    free(cond(1, 0) - 1);
    nested(&x);
    free(x - 1);
    comma(&x, 0);
    free(x - 1);
    global_or_free(0);
    global_or_free(1);
    free(gl - 1);
    free(loop_break(3) - 1);
    loop_free(3);
    free(two_blocks() - 2);
    element(1);
    free((char *)kept - 1);
    return cond_free(1, "x") + cond_free(0, "");
}
