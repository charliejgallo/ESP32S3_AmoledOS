/*
 * PYTHON - the card as Python's filesystem.
 *
 * A VFS of the app's own mounted at "/", over the firmware's stdio: the
 * card's mount point is the root, the current directory starts at /python,
 * and open(), os.listdir(), os.mkdir(), os.remove(), os.rename(),
 * os.stat(), os.chdir() and import work as on any MicroPython board. From
 * P4OS's mod_card.c; what differs is the file object. P4OS used VfsPosix's,
 * on descriptors; the watch's firmware lends fopen() and its family but not
 * open()/read()/write(), so the file here is a FILE*, with an 8 KB buffer
 * (newlib's FILE has none on this build, docs/APP-GUIDE.md: a readline would
 * be one card access per byte).
 *
 * Named mod_*.c so tools/gen_upy.sh scans it for its names; no firmware
 * headers.
 */
#include "py/builtin.h"
#include "py/mperrno.h"
#include "py/runtime.h"
#include "py/objstr.h"
#include "py/stream.h"
#include "extmod/vfs.h"

#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* from aos_hal.h: not included, tools/gen_upy.sh scans this file with the
 * Mac's compiler */
const char *aos_hal_path_sd_root(void);

#define PATH_MAX_PY MICROPY_ALLOC_PATH_MAX
#define FILE_BUF    8192

/* --- the file -------------------------------------------------------------------- */

typedef struct {
    mp_obj_base_t base;
    FILE         *f;
} card_file_t;

extern const mp_obj_type_t card_fileio_type;
extern const mp_obj_type_t card_textio_type;

static void file_check(const card_file_t *o)
{
    if (!o->f) mp_raise_ValueError(MP_ERROR_TEXT("I/O operation on closed file"));
}

static void file_print(const mp_print_t *print, mp_obj_t self_in, mp_print_kind_t kind)
{
    (void)kind;
    mp_printf(print, "<io.%s>", mp_obj_get_type_str(self_in));
}

/* a file opened to write since the runtime last asked (py_rt.c) */
static bool s_opened_to_write;

bool py_card_take_written(void)
{
    bool w = s_opened_to_write;
    s_opened_to_write = false;
    return w;
}

static mp_obj_t file_open(const char *path, const char *mode_s)
{
    const mp_obj_type_t *type = &card_textio_type;
    char rw = 'r';
    bool plus = false, excl = false;
    for (const char *m = mode_s; *m; m++) {
        switch (*m) {
        case 'r': case 'w': case 'a': rw = *m; break;
        case 'x': rw = 'w'; excl = true; break;
        case '+': plus = true; break;
        case 'b': type = &card_fileio_type; break;
        case 't': type = &card_textio_type; break;
        default: mp_raise_ValueError(MP_ERROR_TEXT("invalid mode"));
        }
    }
    if (rw != 'r' || plus) s_opened_to_write = true;
    if (excl) {
        struct stat st;
        if (stat(path, &st) == 0) mp_raise_OSError(MP_EEXIST);
    }
    char mode[4] = { rw, 0, 0, 0 };
    int k = 1;
    if (plus) mode[k++] = '+';
    mode[k] = 'b';

    card_file_t *o = mp_obj_malloc_with_finaliser(card_file_t, type);
    o->f = NULL;
    errno = 0;
    FILE *f = fopen(path, mode);
    if (!f) mp_raise_OSError(errno ? errno : MP_ENOENT);
    setvbuf(f, NULL, _IOFBF, FILE_BUF);
    o->f = f;
    return MP_OBJ_FROM_PTR(o);
}

static mp_uint_t file_read(mp_obj_t o_in, void *buf, mp_uint_t size, int *errcode)
{
    card_file_t *o = MP_OBJ_TO_PTR(o_in);
    file_check(o);
    size_t r = fread(buf, 1, size, o->f);
    if (r == 0 && ferror(o->f)) {
        *errcode = MP_EIO;
        return MP_STREAM_ERROR;
    }
    return (mp_uint_t)r;
}

static mp_uint_t file_write(mp_obj_t o_in, const void *buf, mp_uint_t size, int *errcode)
{
    card_file_t *o = MP_OBJ_TO_PTR(o_in);
    file_check(o);
    size_t r = fwrite(buf, 1, size, o->f);
    if (r < size && ferror(o->f)) {
        *errcode = MP_EIO;
        return MP_STREAM_ERROR;
    }
    return (mp_uint_t)r;
}

static mp_uint_t file_ioctl(mp_obj_t o_in, mp_uint_t request, uintptr_t arg, int *errcode)
{
    card_file_t *o = MP_OBJ_TO_PTR(o_in);
    switch (request) {
    case MP_STREAM_FLUSH:
        file_check(o);
        if (fflush(o->f) != 0) {
            *errcode = MP_EIO;
            return MP_STREAM_ERROR;
        }
        return 0;
    case MP_STREAM_SEEK: {
        file_check(o);
        struct mp_stream_seek_t *s = (struct mp_stream_seek_t *)arg;
        if (fseek(o->f, (long)s->offset, s->whence) != 0) {
            *errcode = MP_EINVAL;
            return MP_STREAM_ERROR;
        }
        s->offset = ftell(o->f);
        return 0;
    }
    case MP_STREAM_CLOSE:
        if (o->f) fclose(o->f);
        o->f = NULL;
        return 0;
    default:
        *errcode = MP_EINVAL;
        return MP_STREAM_ERROR;
    }
}

static const mp_rom_map_elem_t file_locals_table[] = {
    { MP_ROM_QSTR(MP_QSTR_read), MP_ROM_PTR(&mp_stream_read_obj) },
    { MP_ROM_QSTR(MP_QSTR_readinto), MP_ROM_PTR(&mp_stream_readinto_obj) },
    { MP_ROM_QSTR(MP_QSTR_readline), MP_ROM_PTR(&mp_stream_unbuffered_readline_obj) },
    { MP_ROM_QSTR(MP_QSTR_readlines), MP_ROM_PTR(&mp_stream_unbuffered_readlines_obj) },
    { MP_ROM_QSTR(MP_QSTR_write), MP_ROM_PTR(&mp_stream_write_obj) },
    { MP_ROM_QSTR(MP_QSTR_seek), MP_ROM_PTR(&mp_stream_seek_obj) },
    { MP_ROM_QSTR(MP_QSTR_tell), MP_ROM_PTR(&mp_stream_tell_obj) },
    { MP_ROM_QSTR(MP_QSTR_flush), MP_ROM_PTR(&mp_stream_flush_obj) },
    { MP_ROM_QSTR(MP_QSTR_close), MP_ROM_PTR(&mp_stream_close_obj) },
    { MP_ROM_QSTR(MP_QSTR___del__), MP_ROM_PTR(&mp_stream_close_obj) },
    { MP_ROM_QSTR(MP_QSTR___enter__), MP_ROM_PTR(&mp_identity_obj) },
    { MP_ROM_QSTR(MP_QSTR___exit__), MP_ROM_PTR(&mp_stream___exit___obj) },
};
static MP_DEFINE_CONST_DICT(file_locals, file_locals_table);

static const mp_stream_p_t fileio_stream_p = {
    .read = file_read,
    .write = file_write,
    .ioctl = file_ioctl,
};

static const mp_stream_p_t textio_stream_p = {
    .read = file_read,
    .write = file_write,
    .ioctl = file_ioctl,
    .is_text = true,
};

MP_DEFINE_CONST_OBJ_TYPE(
    card_fileio_type,
    MP_QSTR_FileIO,
    MP_TYPE_FLAG_ITER_IS_STREAM,
    print, file_print,
    protocol, &fileio_stream_p,
    locals_dict, &file_locals
    );

MP_DEFINE_CONST_OBJ_TYPE(
    card_textio_type,
    MP_QSTR_TextIOWrapper,
    MP_TYPE_FLAG_ITER_IS_STREAM,
    print, file_print,
    protocol, &textio_stream_p,
    locals_dict, &file_locals
    );

/* --- paths ----------------------------------------------------------------------- */

typedef struct {
    mp_obj_base_t base;
    char root[64];              /* the card's mount point, no slash at the end */
    char cwd[PATH_MAX_PY];      /* within the card: "/" or "/python", no slash at the end */
} card_t;

/* "a/../b", against the current directory, into "/b" (within the card) and
 * the path the firmware wants (root + that). ".." never climbs out of the
 * card. false when it does not fit. */
static bool card_resolve(const card_t *self, const char *path, char *in_card, char *full)
{
    char joined[2 * PATH_MAX_PY + 2];
    int n = path[0] == '/' ? snprintf(joined, sizeof joined, "%s", path)
                           : snprintf(joined, sizeof joined, "%s/%s", self->cwd, path);
    if (n < 0 || (size_t)n >= sizeof joined) return false;

    size_t len = 0;
    for (const char *seg = joined; *seg;) {
        size_t s = 0;
        while (seg[s] && seg[s] != '/') s++;
        if (s == 0 || (s == 1 && seg[0] == '.')) {
            /* "//" or "/./" */
        } else if (s == 2 && seg[0] == '.' && seg[1] == '.') {
            while (len > 0 && in_card[len - 1] != '/') len--;
            if (len > 0) len--;                 /* the slash before it */
        } else {
            if (len + 1 + s >= PATH_MAX_PY) return false;
            in_card[len++] = '/';
            memcpy(in_card + len, seg, s);
            len += s;
        }
        seg += s;
        if (*seg == '/') seg++;
    }
    if (len == 0) in_card[len++] = '/';
    in_card[len] = 0;

    n = snprintf(full, PATH_MAX_PY + sizeof self->root, "%s%s", self->root, len == 1 ? "" : in_card);
    return n > 0 && (size_t)n < PATH_MAX_PY + sizeof self->root;
}

typedef struct {
    char in_card[PATH_MAX_PY];
    char full[PATH_MAX_PY + 64];
} card_path_t;

static const char *card_full(card_t *self, mp_obj_t path_in, card_path_t *p)
{
    if (!card_resolve(self, mp_obj_str_get_str(path_in), p->in_card, p->full)) mp_raise_OSError(MP_EINVAL);
    return p->full;
}

static void raise_errno(void)
{
    mp_raise_OSError(errno ? errno : MP_EIO);
}

/* --- the VFS protocol ------------------------------------------------------------ */

static mp_import_stat_t card_import_stat(void *self_in, const char *path)
{
    card_t *self = self_in;
    card_path_t p;
    struct stat st;
    if (!card_resolve(self, path, p.in_card, p.full) || stat(p.full, &st) != 0) return MP_IMPORT_STAT_NO_EXIST;
    if (S_ISDIR(st.st_mode)) return MP_IMPORT_STAT_DIR;
    return S_ISREG(st.st_mode) ? MP_IMPORT_STAT_FILE : MP_IMPORT_STAT_NO_EXIST;
}

static mp_obj_t card_mount(mp_obj_t self_in, mp_obj_t readonly, mp_obj_t mkfs)
{
    (void)self_in;
    (void)readonly;
    if (mp_obj_is_true(mkfs)) mp_raise_OSError(MP_EPERM);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_3(card_mount_obj, card_mount);

static mp_obj_t card_umount(mp_obj_t self_in)
{
    (void)self_in;
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(card_umount_obj, card_umount);

static mp_obj_t card_open(mp_obj_t self_in, mp_obj_t path_in, mp_obj_t mode_in)
{
    card_path_t p;
    if (mp_obj_is_small_int(path_in)) mp_raise_OSError(MP_EBADF);
    return file_open(card_full(MP_OBJ_TO_PTR(self_in), path_in, &p), mp_obj_str_get_str(mode_in));
}
static MP_DEFINE_CONST_FUN_OBJ_3(card_open_obj, card_open);

static mp_obj_t card_chdir(mp_obj_t self_in, mp_obj_t path_in)
{
    card_t *self = MP_OBJ_TO_PTR(self_in);
    card_path_t p;
    struct stat st;
    card_full(self, path_in, &p);
    if (strcmp(p.in_card, "/") != 0) {
        if (stat(p.full, &st) != 0) raise_errno();
        if (!S_ISDIR(st.st_mode)) mp_raise_OSError(MP_ENOTDIR);
    }
    strcpy(self->cwd, p.in_card);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_2(card_chdir_obj, card_chdir);

static mp_obj_t card_getcwd(mp_obj_t self_in)
{
    card_t *self = MP_OBJ_TO_PTR(self_in);
    return mp_obj_new_str_from_cstr(self->cwd);
}
static MP_DEFINE_CONST_FUN_OBJ_1(card_getcwd_obj, card_getcwd);

/* the whole directory at once, into a list: no directory stays open between
 * two steps of the iterator (a program that stops halfway would leak it) */
static mp_obj_t card_ilistdir(mp_obj_t self_in, mp_obj_t path_in)
{
    card_path_t p;
    card_full(MP_OBJ_TO_PTR(self_in), path_in, &p);
    bool as_bytes = mp_obj_get_type(path_in) == &mp_type_bytes;
    DIR *d = opendir(p.full);
    if (!d) raise_errno();
    mp_obj_t list = mp_obj_new_list(0, NULL);
    nlr_buf_t nlr;
    if (nlr_push(&nlr) == 0) {
        size_t base = strlen(p.full);
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            mp_int_t type = 0;
            if (e->d_type == DT_DIR) type = MP_S_IFDIR;
            else if (e->d_type == DT_REG) type = MP_S_IFREG;
            else if (base + 1 + strlen(e->d_name) < sizeof p.full) {
                struct stat st;
                snprintf(p.full + base, sizeof p.full - base, "/%s", e->d_name);
                if (stat(p.full, &st) == 0) type = S_ISDIR(st.st_mode) ? MP_S_IFDIR : MP_S_IFREG;
                p.full[base] = 0;
            }
            mp_obj_t t[3] = {
                as_bytes ? mp_obj_new_bytes((const byte *)e->d_name, strlen(e->d_name))
                         : mp_obj_new_str_from_cstr(e->d_name),
                MP_OBJ_NEW_SMALL_INT(type),
                MP_OBJ_NEW_SMALL_INT(0),
            };
            mp_obj_list_append(list, mp_obj_new_tuple(3, t));
        }
        nlr_pop();
    } else {
        closedir(d);
        nlr_jump(nlr.ret_val);
    }
    closedir(d);
    return mp_getiter(list, NULL);
}
static MP_DEFINE_CONST_FUN_OBJ_2(card_ilistdir_obj, card_ilistdir);

static mp_obj_t card_mkdir(mp_obj_t self_in, mp_obj_t path_in)
{
    card_path_t p;
    if (mkdir(card_full(MP_OBJ_TO_PTR(self_in), path_in, &p), 0777) != 0) raise_errno();
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_2(card_mkdir_obj, card_mkdir);

static mp_obj_t card_remove(mp_obj_t self_in, mp_obj_t path_in)
{
    card_path_t p;
    struct stat st;
    card_full(MP_OBJ_TO_PTR(self_in), path_in, &p);
    if (stat(p.full, &st) != 0) raise_errno();
    /* the card's unlink() would take an empty directory too */
    if (S_ISDIR(st.st_mode)) mp_raise_OSError(MP_EISDIR);
    if (unlink(p.full) != 0) raise_errno();
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_2(card_remove_obj, card_remove);

static mp_obj_t card_rmdir(mp_obj_t self_in, mp_obj_t path_in)
{
    card_path_t p;
    struct stat st;
    card_full(MP_OBJ_TO_PTR(self_in), path_in, &p);
    if (stat(p.full, &st) != 0) raise_errno();
    if (!S_ISDIR(st.st_mode)) mp_raise_OSError(MP_ENOTDIR);
    if (!strcmp(p.in_card, "/")) mp_raise_OSError(MP_EPERM);
    #ifdef ESP_PLATFORM
    /* the firmware lends no rmdir(); on the card's FAT unlink() takes an
     * empty directory (FatFs's f_unlink, which is what rmdir() calls) */
    int r = unlink(p.full);
    #else
    int r = rmdir(p.full);
    #endif
    if (r != 0) raise_errno();
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_2(card_rmdir_obj, card_rmdir);

/* as Python's: an existing file at the new name is replaced (FAT refuses) */
static mp_obj_t card_rename(mp_obj_t self_in, mp_obj_t old_in, mp_obj_t new_in)
{
    card_t *self = MP_OBJ_TO_PTR(self_in);
    card_path_t a, b;
    card_full(self, old_in, &a);
    card_full(self, new_in, &b);
    if (rename(a.full, b.full) != 0) {
        struct stat st;
        if (stat(b.full, &st) != 0 || S_ISDIR(st.st_mode) || unlink(b.full) != 0 || rename(a.full, b.full) != 0) raise_errno();
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_3(card_rename_obj, card_rename);

static mp_obj_t card_stat(mp_obj_t self_in, mp_obj_t path_in)
{
    card_path_t p;
    struct stat st;
    card_full(MP_OBJ_TO_PTR(self_in), path_in, &p);
    bool root = !strcmp(p.in_card, "/");
    if (!root && stat(p.full, &st) != 0) raise_errno();
    mp_obj_tuple_t *t = MP_OBJ_TO_PTR(mp_obj_new_tuple(10, NULL));
    t->items[0] = MP_OBJ_NEW_SMALL_INT(root || S_ISDIR(st.st_mode) ? MP_S_IFDIR : MP_S_IFREG);
    t->items[1] = MP_OBJ_NEW_SMALL_INT(0);
    t->items[2] = MP_OBJ_NEW_SMALL_INT(0);
    t->items[3] = MP_OBJ_NEW_SMALL_INT(1);
    t->items[4] = MP_OBJ_NEW_SMALL_INT(0);
    t->items[5] = MP_OBJ_NEW_SMALL_INT(0);
    t->items[6] = mp_obj_new_int_from_uint(root ? 0 : (mp_uint_t)st.st_size);
    t->items[7] = mp_obj_new_int_from_ll(root ? 0 : (long long)st.st_atime);
    t->items[8] = mp_obj_new_int_from_ll(root ? 0 : (long long)st.st_mtime);
    t->items[9] = mp_obj_new_int_from_ll(root ? 0 : (long long)st.st_ctime);
    return MP_OBJ_FROM_PTR(t);
}
static MP_DEFINE_CONST_FUN_OBJ_2(card_stat_obj, card_stat);

static const mp_rom_map_elem_t card_locals_table[] = {
    { MP_ROM_QSTR(MP_QSTR_mount), MP_ROM_PTR(&card_mount_obj) },
    { MP_ROM_QSTR(MP_QSTR_umount), MP_ROM_PTR(&card_umount_obj) },
    { MP_ROM_QSTR(MP_QSTR_open), MP_ROM_PTR(&card_open_obj) },
    { MP_ROM_QSTR(MP_QSTR_chdir), MP_ROM_PTR(&card_chdir_obj) },
    { MP_ROM_QSTR(MP_QSTR_getcwd), MP_ROM_PTR(&card_getcwd_obj) },
    { MP_ROM_QSTR(MP_QSTR_ilistdir), MP_ROM_PTR(&card_ilistdir_obj) },
    { MP_ROM_QSTR(MP_QSTR_mkdir), MP_ROM_PTR(&card_mkdir_obj) },
    { MP_ROM_QSTR(MP_QSTR_remove), MP_ROM_PTR(&card_remove_obj) },
    { MP_ROM_QSTR(MP_QSTR_rename), MP_ROM_PTR(&card_rename_obj) },
    { MP_ROM_QSTR(MP_QSTR_rmdir), MP_ROM_PTR(&card_rmdir_obj) },
    { MP_ROM_QSTR(MP_QSTR_stat), MP_ROM_PTR(&card_stat_obj) },
};
static MP_DEFINE_CONST_DICT(card_locals, card_locals_table);

static const mp_vfs_proto_t card_proto = {
    .import_stat = card_import_stat,
};

static MP_DEFINE_CONST_OBJ_TYPE(
    card_type,
    MP_QSTR_Card,
    MP_TYPE_FLAG_NONE,
    protocol, &card_proto,
    locals_dict, &card_locals
    );

/* --- at start -------------------------------------------------------------------- */

/* the card at "/", /python made if missing and made the current directory,
 * and sys.path: the current directory, /python/lib */
bool py_card_mount(void)
{
    const char *sd = aos_hal_path_sd_root();
    if (!sd || strlen(sd) >= sizeof ((card_t *)0)->root) return false;
    card_t *card = mp_obj_malloc(card_t, &card_type);
    snprintf(card->root, sizeof card->root, "%s", sd);
    strcpy(card->cwd, "/");

    mp_vfs_mount_t *m = m_new_obj(mp_vfs_mount_t);
    m->str = "/";
    m->len = 1;
    m->obj = MP_OBJ_FROM_PTR(card);
    m->next = NULL;
    MP_STATE_VM(vfs_mount_table) = m;

    char dir[sizeof card->root + 16];
    snprintf(dir, sizeof dir, "%s/python", card->root);
    mkdir(dir, 0777);
    snprintf(dir, sizeof dir, "%s/python/lib", card->root);
    mkdir(dir, 0777);
    mp_vfs_chdir(MP_OBJ_NEW_QSTR(qstr_from_str("/python")));

    mp_sys_path = mp_obj_new_list(0, NULL);
    mp_obj_list_append(mp_sys_path, MP_OBJ_NEW_QSTR(MP_QSTR_));
    mp_obj_list_append(mp_sys_path, mp_obj_new_str_from_cstr("/python/lib"));
    return true;
}
