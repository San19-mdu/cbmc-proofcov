struct pair { int a; int b; };

int both(struct pair s)
{
  int r = s.a > 0 && s.b > 0;
  return r;
}

void main()
{
  struct pair s = {3, 4};
  __CPROVER_assert(both(s) == 1, "r");
}
