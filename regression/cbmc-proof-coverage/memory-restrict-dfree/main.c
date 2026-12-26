#include <assert.h>
#include <stdlib.h>
void test(void)
{
  int *p = malloc(sizeof(int));
  *p = 5;
  assert(*p == 5);
  free(p);
  free(p);
}
