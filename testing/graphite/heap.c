#include <stddef.h>
#include <stdint.h>
#include <errno.h>
/* U-mode image with a private heap mapped at [2 MiB, 3 MiB). */
void *_sbrk(ptrdiff_t delta)
{
    static uintptr_t cursor = 0x200000;
    if (delta > (ptrdiff_t)(0x300000 - cursor) || delta < -(ptrdiff_t)(cursor - 0x200000)) {
        errno = ENOMEM;
        return (void *)-1;
    }
    uintptr_t base = cursor;
    cursor += delta;
    return (void *)base;
}
