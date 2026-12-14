/* more results of strchr ... and derived pointers that are not errors;
   '(strchr)' calls the function, not the <string.h> macro */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

struct S2 { char *f; int n; };
struct A { char arr[4]; };
static void *kept;
static void keep(void *x) { kept = x; }

/* two steps from 'p': 'r' points into 'q', which points into 'p' */
static void keep_two(void)
{
    char *p = strdup("ab");
    char *q = p + 0;
    char *r = q + 0;
    keep((strchr)(r, 'a'));
}

/* another strchr result, or a test of one, in the other operand */
static char *two_calls(char *q)
{
    char *p = strdup("a:b");
    return (strchr)(p, ':') + ((strchr)(q, ';') - q) - 2;
}
static char *call_in_test(char *q)
{
    char *p = strdup("a:b");
    return (strchr)(p, ':') + ((strchr)(q, ';') ? 1 : 0) - 2;
}

/* the integer first */
static char *int_first(void)
{
    char *p = strdup("a:b");
    return -1 + (strchr)(p, ':');
}

/* a declaration in a statement expression inside the initializer */
static char *nested_decl(void)
{
    char *p = strdup("ab");
    char *q = (struct S2){ .f = (strchr)(p, 'a'), .n = ({ char *t = 0; t != 0; }) }.f;
    return q;
}

/* an array member reached through a strchr result */
static char *member_array(void)
{
    char *p = malloc(8);
    char *q;
    p[0] = 'x';
    q = ((struct A *)(strchr)(p, 'x'))->arr;
    return q;
}

/* a derived pointer that is returned or passed on keeps the memory it
   points into */
static char *ret_derived(void)
{
    char *p = strdup("ab");
    char *q = p + 0;
    return q;
}
static void keep_derived(void)
{
    char *p = strdup("ab");
    char *q = p + 0;
    keep(q);
}

int main(void)
{
    char *s;
    keep_two();
    free(kept);
    s = two_calls("x;");
    free(s);
    s = call_in_test("x;");
    free(s);
    s = int_first();
    free(s);
    s = nested_decl();
    free(s);
    s = member_array();
    free(s);
    s = ret_derived();
    free(s);
    keep_derived();
    free(kept);
    return 0;
}
