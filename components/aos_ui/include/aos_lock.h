/*
 * AmoledOS - the PIN.
 *
 * With a four-digit PIN set, the watch locks when its screen dims or goes
 * off (at once, or some minutes later) and when it starts. Locked, the face
 * is still there; the menu, the apps, the control centre, the face picker
 * and allowing a browser into the portal ask for it first, and then what was
 * asked for goes on. A notification says only which app it is from. An alarm
 * and a call are answered without it.
 *
 * What it does not do: the card's files can be read by taking the card out,
 * and the USB port and the flash are open to whoever has the watch in hand.
 * It keeps the curious out, not someone with tools (docs/SECURITY.md).
 *
 * Five wrong ones in a row and it waits, 30 s and doubling. Forgotten, the
 * portal takes it off (a browser that is already let in).
 */
#pragma once

#include <stdbool.h>

bool aos_lock_enabled(void);            /* there is a PIN */
bool aos_lock_locked(void);             /* and it is asked for now */

/* True: go on. False: it is locked, the pad is up, and with the right PIN
 * then(arg) runs. 'arg' has to outlive the wait. */
bool aos_lock_gate(void (*then)(void *arg), void *arg);

/* Settings. done(true) once it is set, or typed right. */
void aos_lock_set_new(void (*done)(bool ok));
void aos_lock_ask(void (*done)(bool ok));

void aos_lock_remove(void);             /* from any task */
int  aos_lock_after_min(void);          /* minutes with the screen dim or off */
void aos_lock_set_after(int minutes);

bool aos_lock_pad_visible(void);
void aos_lock_pad_cancel(void);
void aos_lock_display(bool active);     /* the screen's state changed */
void aos_lock_tick(void);
