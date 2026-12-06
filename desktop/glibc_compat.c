/* glibc_compat.c - linked into Sixteen04.clap with -Wl,--wrap=sqrtf,--wrap=asinf. A new toolchain (glibc 2.43+)
   binds sqrtf / asinf to their 2.43 symbol versions, which Bitwig's Flatpak runtime (freedesktop 25.08, glibc 2.42)
   does not have, so the plugin would not load there. These shims call the original x86-64 versions instead. */
#include <features.h>
#if defined(__x86_64__) && defined(__GLIBC__)
float compat_sqrtf(float);
float compat_asinf(float);
__asm__(".symver compat_sqrtf,sqrtf@GLIBC_2.2.5");
__asm__(".symver compat_asinf,asinf@GLIBC_2.2.5");
float __wrap_sqrtf(float x) { return compat_sqrtf(x); }
float __wrap_asinf(float x) { return compat_asinf(x); }
#endif
