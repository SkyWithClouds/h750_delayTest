#include "board.h"
// Compile-time policy. There is no console command to change role or authorize hardware.
bool host_permitted(void) {
#if defined(ROLE_MONITOR) || defined(ROLE_BENCH)
    return true;
#else
    return false;
#endif
}
bool drive_permitted(void) {
#ifdef ROLE_BENCH
    return true;
#else
    return false;
#endif
}
