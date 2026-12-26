#include <assert.h>

struct node { struct node *next; int v; };

int main(void)
{
  struct node b = { 0, 2 };
  struct node a = { 0, 1 };
  struct node *p = &a;
  a.next = &b;
  b.v = 7;
  p = p->next;
  assert(p->v == 7);
  return 0;
}
