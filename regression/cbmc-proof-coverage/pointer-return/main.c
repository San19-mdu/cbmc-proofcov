#include <assert.h>

char *first(char *s)
{
  s[0] = 'x';
  return s;
}

int main(void)
{
  char buf[3] = {'a', 'b', 0};
  char *r = first(buf);
  assert(*r == 'x');
  return 0;
}
