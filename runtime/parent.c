// The headless Sway parent defaults to xdg-shell 5. Nested Hyprland needs 6.
// Only load this adapter in the private parent, never in Hyprland.
#define _GNU_SOURCE
#include <dlfcn.h>
void *wlr_xdg_shell_create(void *display, unsigned version) {
    void *(*create)(void *,unsigned) = dlsym(RTLD_NEXT,"wlr_xdg_shell_create");
    return create(display,6);
}
