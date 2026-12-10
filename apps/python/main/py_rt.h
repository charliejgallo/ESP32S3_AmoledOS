/*
 * PYTHON - MicroPython on the app's worker (py_rt.c).
 *
 * The interpreter runs on the HAL's worker, never in the LVGL task: a
 * script that loops for ever only stops answering itself. The interface
 * hands it source to run and takes back what it printed; Stop raises
 * KeyboardInterrupt inside the script, as Ctrl-C does on a computer.
 *
 * Every call here is made from the LVGL task. The two sides share flags and
 * a ring of output, each word written by one side only, with acquire and
 * release: the HAL hands an app no mutex.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    PY_FILE,                    /* a whole program                        */
    PY_SINGLE,                  /* a REPL line: an expression's value is printed */
    PY_APP,                     /* a Python app: the program, then aos's frames
                                 * for its init/tick/draw (mod_aos.c, _loop) */
} py_mode_t;

/* Boots an interpreter with heap_bytes of PSRAM to start (it grows as a
 * program needs, py_rt.c). One for the whole module: one already up is
 * stopped first. false if the worker or the memory is not there. */
bool     py_start(size_t heap_bytes);
bool     py_stop(void);                     /* waits for the worker, frees the heap; false if it did not stop */
bool     py_ready(void);                    /* booted, nothing running */
bool     py_busy(void);
bool     py_started(void);
uint32_t py_boot_ms(void);

/* Runs src (copied). false when something is still running. */
bool     py_run(const char *src, const char *name, py_mode_t mode);
/* KeyboardInterrupt in whatever is running. */
void     py_interrupt(void);
/* What was printed since the last call, up to n-1 bytes; 0 when nothing. */
size_t   py_take_output(char *out, size_t n);
/* The last run: how long it took and whether it ended in an exception. */
uint32_t py_last_ms(void);
bool     py_last_error(void);
/* It ended in sys.exit() (an ending, not an error: an app closes on it). */
bool     py_exited(void);
/* The heap after the last run: used and free bytes, and its whole size. */
void     py_mem(size_t *used, size_t *free_, size_t *total);

/* input(): the script asks the console for a line. While it waits,
 * py_wants_input() is true; the console answers with py_give_input().
 * Stop while it waits is a KeyboardInterrupt as usual. */
bool     py_wants_input(void);
void     py_give_input(const char *line);
