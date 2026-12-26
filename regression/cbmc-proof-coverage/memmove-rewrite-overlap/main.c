#include <assert.h>
#include <string.h>

int main(void)
{
  int a[4] = {1, 2, 3, 4};
  memmove(&a[1], &a[0], 3 * sizeof(int));
  assert(a[1] == 1 && a[2] == 2 && a[3] == 3);
  return 0;
}
