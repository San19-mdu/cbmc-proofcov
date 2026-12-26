int sum(int n, int x)
{
  int v[3] = {4, 5, 6};
  long i = 1;
  int s = 0;
  while(n-- > 0)
    s += 1;
  if(x)
    s += 10;
  if(v[i] > 4)
    s += 100;
  return s;
}

void main()
{
  __CPROVER_assert(sum(2, 1) == 112, "r");
}
