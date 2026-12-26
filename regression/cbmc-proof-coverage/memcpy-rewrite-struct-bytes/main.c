#include <assert.h>
#include <string.h>

struct point { int x; int y; };

int main(void)
{
  struct point p = { 3, 4 };
  unsigned char buf[sizeof(struct point)];
  struct point q;
  memcpy(buf, &p, sizeof(p));
  memcpy(&q, buf, sizeof(q));
  assert(q.y == 4);
  return 0;
}
