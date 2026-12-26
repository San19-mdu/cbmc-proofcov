int nondet_int(void);
int main(void)
{
  int a = 0;
  int b = 0;
  int *p;
  if (nondet_int())
    p = &a;
  else
    p = &b;
  *p = 5;
  assert(a == 5 || b == 5);
  return 0;
}
