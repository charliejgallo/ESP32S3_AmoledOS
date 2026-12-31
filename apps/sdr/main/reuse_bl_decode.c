/* apps/ble's bl_decode.c, built into this module too: one source for both apps. */
/* The simulator links every app into one program: it has apps/ble's already. */
#ifndef AOS_SIM_BUILTIN
#include "../../ble/main/bl_decode.c"
#endif
