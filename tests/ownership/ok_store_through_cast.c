/* a store through a cast or '++' writes to the memory: the pointer itself
   gets no new value */
#include <stdlib.h>

struct S { char *f; };
struct O { char *[[owner]] f; };

/* free list: the link is kept in the block */
static void *push(void *head)
{
    char *p = malloc(sizeof(void *));
    if (!p)
        return head;
    *(void **)p = head;
    return p;
}

static void twice(void) { char *p = malloc(8); *(int *)(void *)p = 1; free(p); }
static void owner(void) { char *[[owner]] p = malloc(8); *(int *)p = 1; free(p); }
static void member(void) { struct S s; s.f = malloc(8); *(int *)s.f = 1; free(s.f); }
static void owner_member(void) { struct O s = { malloc(8) }; *(int *)s.f = 1; free(s.f); }
static void elem(void) { char *[[owner]] v[2] = { malloc(8), 0 }; *(int *)v[0] = 1; free(v[0]); }
static void incr(void) { char *p = malloc(8); *++p = 1; free(p - 1); }

int main(void)
{
    void *l = push(push(0)), *next;
    while (l) {
        next = *(void **)l;
        free(l);
        l = next;
    }
    twice();
    owner();
    member();
    owner_member();
    elem();
    incr();
    return 0;
}
