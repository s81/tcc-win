/* derived pointers and aliases: more patterns that are not errors */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#ifdef _WIN32 /* not in msvcrt; glibc declares it */
static char *stpcpy(char *d, const char *s)
{
    size_t n = strlen(s);
    memcpy(d, s, n + 1);
    return d + n;
}
#endif

static void *kept;
static void keep(void *x) { kept = x; }
static char *g;
static void reset_g([[owner]] char *x) { free(x); g = malloc(4); }

/* the result of a test of 'strchr(p, c)' points into neither operand */
static void cond(char *buf)
{
    char *p = strdup("a/b"), *q;
    char *r = strchr(p, '/') ? buf : NULL;
    q = strchr(p, '/') ? buf : NULL;
    free(p);
    puts(q);
    puts(r);
}

/* 'p' gets a new value: 'e' points into its old value, kept by 'old' */
static void newval(void)
{
    char *p = malloc(8), *old = p, *e = p + 1;
    strcpy(old, "ab");
    p = malloc(9);
    free(p);
    puts(e);
    free(old);
}

/* '&rows[1][2]' points into 'rows[1]', not into 'rows' */
static void rows2(char **rows)
{
    char *cell = &rows[1][2];
    free(rows);
    puts(cell);
}

/* a function of the program with an [[owner]] parameter may set a global */
static void global_reset(void)
{
    free(g);
    reset_g(strdup("x"));
    g[0] = 'y';
}

/* returning or keeping a pointer into 'p' hands 'p' on */
static char *ret_start(const char *s)
{
    char *p = malloc(strlen(s) + 1);
    return stpcpy(p, s) - strlen(s);
}
static void keep_in(void)
{
    char *p = strdup("ab");
    keep(strchr(p, 'a'));
}

int main(void)
{
    char *s, **rows;
    cond("x");
    newval();
    rows = malloc(2 * sizeof *rows);
    rows[0] = NULL;
    s = rows[1] = strdup("abcd");
    rows2(rows);
    free(s);
    g = strdup("a");
    global_reset();
    free(g);
    s = ret_start("abc");
    if (strcmp(s, "abc"))
        return 1;
    free(s);
    keep_in();
    free(kept);
    return 0;
}
