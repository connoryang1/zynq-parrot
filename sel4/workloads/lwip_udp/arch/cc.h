#ifndef BP_LWIP_UDP_ARCH_CC_H
#define BP_LWIP_UDP_ARCH_CC_H

/* Newlib can expose ssize_t while omitting SSIZE_MAX. Stop lwIP's int
 * fallback from redeclaring the system type in that feature profile. */
#include <sys/types.h>
#include <stdint.h>
#include <limits.h>
#ifndef SSIZE_MAX
#define SSIZE_MAX INTPTR_MAX
#endif

/* Both supported targets (RV64 and the host test) are little endian. Keep
 * assertions active without adding diagnostic I/O to the measured operation. */
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "This lwIP port requires a little-endian target"
#endif
#ifndef BYTE_ORDER
#define BYTE_ORDER LITTLE_ENDIAN
#endif
#define LWIP_PLATFORM_DIAG(x) do { } while (0)
#define LWIP_PLATFORM_ASSERT(x) do { __builtin_trap(); } while (0)

#endif
