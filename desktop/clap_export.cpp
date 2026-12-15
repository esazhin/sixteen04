// clap_export.cpp - Thin CLAP entry symbol file for clap-wrapper's clap-first CMake build.
// Recompiled per plugin format (CLAP, VST3) and linked against the sixteen04-impl static library.
#include <clap/clap.h>

extern bool sixteen04_clap_init(const char* path);
extern void sixteen04_clap_deinit(void);
extern const void* sixteen04_clap_get_factory(const char* id);

extern "C"
{
#ifdef __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"
#endif

extern const CLAP_EXPORT struct clap_plugin_entry clap_entry = {
    CLAP_VERSION,
    sixteen04_clap_init,
    sixteen04_clap_deinit,
    sixteen04_clap_get_factory
};

#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif
}
