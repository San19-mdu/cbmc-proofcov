int g(int v) { return v + 1; }

int h(int x, int a, int b, int c)
{
  int r = g(a && b);
  if((x ? a : b) && c)
    r += 2;
  return r;
}

void main()
{
  __CPROVER_assert(h(1, 1, 0, 1) == 3, "r");
}
