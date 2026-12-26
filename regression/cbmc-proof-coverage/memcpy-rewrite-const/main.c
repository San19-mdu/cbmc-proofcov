#include <assert.h>
#include <string.h>

int main(void)
{
  int src[2] = {7, 8};
  int dst[2];
  memcpy(dst, src, sizeof(src));
  assert(dst[1] == 8);
  return 0;
}
