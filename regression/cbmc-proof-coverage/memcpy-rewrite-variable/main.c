#include <assert.h>
#include <string.h>

void copy(int *dst, const int *src, unsigned n)
{
  memcpy(dst, src, n * sizeof(int));
}

int main(void)
{
  int src[3] = {7, 8, 9};
  int dst[3] = {0, 0, 0};
  copy(dst, src, 2);
  assert(dst[1] == 8);
  return 0;
}
