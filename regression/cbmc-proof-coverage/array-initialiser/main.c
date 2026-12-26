#include <assert.h>

int main(void)
{
  int a[3] = {4, 5, 6};
  int b[3];
  b[1] = 9;
  int i = 1;
  assert(a[i] + b[i] == 14);
  return 0;
}
