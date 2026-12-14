/* the links of plain pointers at the join of branches, and array members
   behind a second '->'; '(strchr)' calls the function, not the
   <string.h> macro */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

struct A { struct A *next; char buf[4]; };
struct B { char tag; struct A *next; };

/* 'q' gets a new value on every path: no longer an alias of 'p' */
static void alias_both(char *a, char *b, int c)
{
    char *p = malloc(8);
    char *q = p;
    if (c)
        q = a;
    else
        q = b;
    free(q);
    free(p);
}

/* 'e' gets a new value on every path: no longer points into 'p' */
static void derived_both(char *a, char *b, int c)
{
    char *p = malloc(8);
    char *e = p + 1;
    if (c)
        e = a;
    else
        e = b;
    free(p);
    puts(e);
}

/* the same in a switch */
static void derived_switch(char *a, char *b, int c)
{
    char *p = malloc(8);
    char *e = p + 1;
    switch (c) {
    case 0: e = a; break;
    default: e = b; break;
    }
    free(p);
    puts(e);
}

/* 'buf' is in the memory of '->next', not of 'p' */
static void second_arrow(char *p)
{
    char *t = ((struct B *)(strchr)(p, 'c'))->next->buf;
    free(p);
    puts(t);
}

int main(void)
{
    struct A n = { 0, "ok" };
    struct B *b = malloc(sizeof *b);
    char *x = malloc(1), *y = malloc(1);
    alias_both(x, y, 1);
    free(y);
    x = malloc(1), y = malloc(1);
    alias_both(x, y, 0);
    free(x);
    derived_both("a", "b", 1);
    derived_switch("a", "b", 2);
    b->tag = 'c', b->next = &n;
    second_arrow((char *)b);
    return 0;
}
