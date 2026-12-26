#include <assert.h>
#include <string.h>

int main(void)
{
  int a[4] = {1, 2, 3, 4};
  memset(a, 0, sizeof(a));
  assert(a[2] == 0);
  return 0;
}
