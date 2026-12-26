#include <assert.h>

void divmod(int a, int b, int *q, int *r)
{
  *q = a / b;
  *r = a % b;
}

int add3(int x)
{
  return x + 3;
}

int unused(int x)
{
  return x * 2;
}

int helper(int v)
{
  return add3(v) - 3;
}

int main(void)
{
  int q, r;
  int t;
  divmod(17, 5, &q, &r);
  t = helper(4);
  assert(q == 3 && t == 4);
  return 0;
}
