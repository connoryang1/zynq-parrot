#include <string.h>
void *counted_copy(void *, const void *, size_t);
void *counted_move(void *, const void *, size_t);
void *counted_clear(void *, int, size_t);
#define memcpy counted_copy
#define memmove counted_move
#define memset counted_clear
