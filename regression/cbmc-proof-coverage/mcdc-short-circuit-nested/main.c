int f(int v) { return v > 0; }

int k(int p, int q, int r)
{
  if(p && f(q || r))
    return 1;
  return 0;
}

void main()
{
  __CPROVER_assert(k(0, 1, 0) == 0, "r");
}
