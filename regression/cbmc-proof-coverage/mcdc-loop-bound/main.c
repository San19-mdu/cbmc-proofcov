int popcount(unsigned x)
{
  int n = 0;
  while(x)
  {
    n += x & 1;
    x >>= 1;
  }
  return n;
}

void main()
{
  __CPROVER_assert(popcount(0xFFFFFFFFu) == 32, "r");
}
