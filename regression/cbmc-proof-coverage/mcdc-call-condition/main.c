int days(int m) { return m == 2 ? 28 : 31; }

int check(int day, int m)
{
  if(day < 1 || day > days(m))
    return 0;
  return 1;
}

void main()
{
  __CPROVER_assert(check(30, 2) == 0, "r");
}
