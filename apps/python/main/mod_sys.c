/*
 * PYTHON - what the port adds to MicroPython's builtins and sys: input()
 * and sys.stdin, which say there is no keyboard; sys.stdout/stderr on the
 * script's output; and help() in the interface's language. From P4OS's
 * mod_p4.c.
 *
 * The watch only runs scripts: they are written in the portal's page, so a
 * script that asks for a line gets an EOFError that says so, as a program
 * whose stdin is closed does on a computer.
 *
 * Named mod_*.c so tools/gen_upy.sh scans it for its names; no firmware
 * headers (the scan uses the Mac's compiler), so the one it needs is
 * declared here.
 */
#include "py/builtin.h"
#include "py/objlist.h"
#include "py/objmodule.h"
#include "py/runtime.h"
#include "py/mphal.h"
#include "py/stream.h"

#include <stdlib.h>
#include <string.h>

const char *aos_tr(const char *s);         /* aos_i18n.h */
#define _(s) aos_tr(s)

static void no_keyboard(void)
{
    mp_raise_msg(&mp_type_EOFError, MP_ERROR_TEXT("input(): the watch has no keyboard"));
}

static mp_obj_t py_input(size_t n_args, const mp_obj_t *args)
{
    if (n_args == 1) {
        mp_obj_print(args[0], PRINT_STR);
        mp_print_str(MP_PYTHON_PRINTER, "\n");
    }
    no_keyboard();
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(py_input_obj, 0, 1, py_input);

/* --- sys.stdin, sys.stdout, sys.stderr -------------------------------------------- */

typedef struct {
    mp_obj_base_t base;
    int           fd;
} py_stdio_t;

static mp_uint_t stdio_read(mp_obj_t self_in, void *buf, mp_uint_t size, int *errcode)
{
    (void)self_in;
    (void)buf;
    (void)size;
    (void)errcode;
    return 0;                                   /* end of file: there is no keyboard */
}

static mp_uint_t stdio_write(mp_obj_t self_in, const void *buf, mp_uint_t size, int *errcode)
{
    py_stdio_t *self = MP_OBJ_TO_PTR(self_in);
    if (self->fd == 0) {
        *errcode = MP_EBADF;
        return MP_STREAM_ERROR;
    }
    /* the output is painted red between these bytes, as errors are */
    if (self->fd == 2) mp_hal_stdout_tx_strn("\x01", 1);
    mp_hal_stdout_tx_strn(buf, size);
    if (self->fd == 2) mp_hal_stdout_tx_strn("\x02", 1);
    return size;
}

static mp_uint_t stdio_ioctl(mp_obj_t self_in, mp_uint_t request, uintptr_t arg, int *errcode)
{
    (void)self_in;
    (void)arg;
    if (request == MP_STREAM_FLUSH || request == MP_STREAM_CLOSE) return 0;
    *errcode = MP_EINVAL;
    return MP_STREAM_ERROR;
}

static const mp_stream_p_t stdio_stream_p = {
    .read = stdio_read,
    .write = stdio_write,
    .ioctl = stdio_ioctl,
    .is_text = true,
};

static const mp_rom_map_elem_t stdio_locals_table[] = {
    { MP_ROM_QSTR(MP_QSTR_read), MP_ROM_PTR(&mp_stream_read_obj) },
    { MP_ROM_QSTR(MP_QSTR_readinto), MP_ROM_PTR(&mp_stream_readinto_obj) },
    { MP_ROM_QSTR(MP_QSTR_readline), MP_ROM_PTR(&mp_stream_unbuffered_readline_obj) },
    { MP_ROM_QSTR(MP_QSTR_readlines), MP_ROM_PTR(&mp_stream_unbuffered_readlines_obj) },
    { MP_ROM_QSTR(MP_QSTR_write), MP_ROM_PTR(&mp_stream_write_obj) },
    { MP_ROM_QSTR(MP_QSTR_flush), MP_ROM_PTR(&mp_stream_flush_obj) },
};
static MP_DEFINE_CONST_DICT(stdio_locals, stdio_locals_table);

static MP_DEFINE_CONST_OBJ_TYPE(
    py_stdio_type,
    MP_QSTR_TextIOWrapper,
    MP_TYPE_FLAG_ITER_IS_STREAM,
    protocol, &stdio_stream_p,
    locals_dict, &stdio_locals
    );

/* py/modsys.c asks for these names */
const py_stdio_t mp_sys_stdin_obj = { { &py_stdio_type }, 0 };
const py_stdio_t mp_sys_stdout_obj = { { &py_stdio_type }, 1 };
const py_stdio_t mp_sys_stderr_obj = { { &py_stdio_type }, 2 };

/* --- help() ---------------------------------------------------------------------- */

static const char *help_text(void)
{
    /* one literal: the catalogue's key is the whole text. Lines of 34
     * characters at most, the output's width. */
    return _("Esto es MicroPython 1.29.\n\nLos scripts se escriben en el\n  portal, en la página Python, y\n  el reloj los corre.\nhelp('modules') lista los\n  módulos; help(math), uno.\nLa tarjeta es '/' y se empieza\n  en /python: open(), os e\n  import como en cualquier Python.\nUn script que usa el módulo aos\n  dibuja en toda la pantalla.\n");
}

static void help_item(mp_obj_t name, mp_obj_t value)
{
    mp_print_str(MP_PYTHON_PRINTER, "  ");
    mp_obj_print(name, PRINT_STR);
    mp_print_str(MP_PYTHON_PRINTER, " -- ");
    mp_obj_print(value, PRINT_STR);
    mp_print_str(MP_PYTHON_PRINTER, "\n");
}

static void help_modules(void)
{
    mp_obj_t list = mp_obj_new_list(0, NULL);
    /* two tables: the extensible ones (random, json, re, time...) apart */
    const mp_map_t *maps[] = {
        &mp_builtin_module_map,
        #if MICROPY_HAVE_REGISTERED_EXTENSIBLE_MODULES
        &mp_builtin_extensible_module_map,
        #endif
    };
    for (size_t m = 0; m < MP_ARRAY_SIZE(maps); m++) {
        for (size_t i = 0; i < maps[m]->alloc; i++) {
            mp_obj_t k = maps[m]->table[i].key;
            if (k != MP_OBJ_NULL) mp_obj_list_append(list, k);
        }
    }
    mp_obj_list_sort(1, &list, (mp_map_t *)&mp_const_empty_map);
    size_t len;
    mp_obj_t *items;
    mp_obj_list_get(list, &len, &items);
    for (size_t i = 0; i < len; i++) {
        /* three columns of 12, the last one unpadded: 35, the console's
         * width */
        mp_printf(MP_PYTHON_PRINTER, i % 3 == 2 ? "%s" : "%-12s", mp_obj_str_get_str(items[i]));
        if (i % 3 == 2 || i == len - 1) mp_print_str(MP_PYTHON_PRINTER, "\n");
    }
    mp_print_str(MP_PYTHON_PRINTER, _("Y los .py y .mpy de /python y\n/python/lib.\n"));
}

static mp_obj_t py_help(size_t n_args, const mp_obj_t *args)
{
    if (n_args == 0) {
        mp_print_str(MP_PYTHON_PRINTER, help_text());
        return mp_const_none;
    }
    mp_obj_t obj = args[0];
    if (mp_obj_is_str(obj) && !strcmp(mp_obj_str_get_str(obj), "modules")) {
        help_modules();
        return mp_const_none;
    }
    const mp_obj_type_t *type = mp_obj_get_type(obj);
    mp_print_str(MP_PYTHON_PRINTER, "object ");
    mp_obj_print(obj, PRINT_STR);
    mp_printf(MP_PYTHON_PRINTER, " is of type %q\n", type->name);
    mp_map_t *map = NULL;
    if (type == &mp_type_module) {
        map = &mp_obj_module_get_globals(obj)->map;
    } else {
        if (type == &mp_type_type) type = MP_OBJ_TO_PTR(obj);
        if (MP_OBJ_TYPE_HAS_SLOT(type, locals_dict)) map = &MP_OBJ_TYPE_GET_SLOT(type, locals_dict)->map;
    }
    if (map) {
        for (size_t i = 0; i < map->alloc; i++) {
            if (map->table[i].key != MP_OBJ_NULL) help_item(map->table[i].key, map->table[i].value);
        }
    }
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(py_help_obj, 0, 1, py_help);
