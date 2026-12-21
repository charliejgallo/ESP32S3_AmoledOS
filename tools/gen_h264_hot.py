#!/usr/bin/env python3
"""The H.264 decoder's fast part as a block that can be loaded anywhere.

    gen_h264_hot.py --lib libtinyh264.a --prefix .../xtensa-esp32s3-elf- \\
                    --out DIR --entries h264bsdGetBits,h264bsdFlushBits,...

Run by the build (components/aos_hal/CMakeLists.txt). tinyh264 comes compiled,
with six objects that want to run from internal RAM: 21 KB that the watch
used to pay always, for one app. Now the library stays whole in flash, and
this makes a second copy of those six to be put in internal RAM while a
decoder is open (aos_h264_hot.c):

- The six are linked on their own at a made-up address, code first and the
  constant tables after it, seen through the data bus. Everything inside
  moves together, so an address inside only needs the distance added.
- What they use from outside (memcpy, the rest of tinyh264) and the few
  variables they share with it are listed by name, and the firmware's link
  gives their addresses.
- The entries are the functions the rest of tinyh264 calls. The firmware
  links with --wrap for them, and aos_h264_hot.S jumps through a table: the
  flash version, or the one in RAM while it is loaded.

To know that no address was missed, the block is linked at a second address
and has to come out as the first one moved by these tables.
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile

from elftools.elf.elffile import ELFFile

HOT = ["h264bsd_reconstruct", "h264bsd_cavlc", "h264bsd_transform",
       "h264bsd_vlc", "h264bsd_stream", "h264bsd_intra_prediction"]
BASE = 0x40380000
I_D = 0x6F0000              # SOC_I_D_OFFSET: the same RAM on the data bus
SHARED = 0x3E000000         # where nothing is: the variables both copies share
OUTSIDE = 0x60000000        # and what is not in the block, 64 KB apart: out of a
                            # short call's reach, in the same GB as all code
R_XTENSA_32 = 1

LD = """
SECTIONS {
  . = %#x;
  .text : { *(.literal .literal.*) *(.text .text.*) . = ALIGN(16); }
  hot_end = .;
  .rodata (hot_end - %#x) : { *(.rodata .rodata.*) . = ALIGN(16); }
  .shared %#x : { *(.data .data.*) *(.bss .bss.* COMMON) }
  /DISCARD/ : { *(.debug*) *(.xt.*) *(.xtensa.info) *(.comment) *(.eh_frame*) }
}
"""


def run(*cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        sys.exit("gen_h264_hot: %s\n%s" % (" ".join(cmd[:3]), r.stderr[:2000]))
    return r.stdout


def names(prefix, objs, *flags):
    out = run(prefix + "nm", *flags, *objs)
    return {l.split()[-1] for l in out.splitlines() if l.strip() and not l.endswith(":")}


def link(prefix, tmp, objs, outside, base):
    script = os.path.join(tmp, "hot.ld")
    with open(script, "w") as f:
        f.write(LD % (base, I_D, SHARED))
    elf = os.path.join(tmp, "hot_%x.elf" % base)
    run(prefix + "ld", "--emit-relocs", "--no-warn-rwx-segments", "-e", "0", "-T", script, "-o", elf,
        *["--defsym=%s=%#x" % (n, OUTSIDE + i * 0x10000) for i, n in enumerate(outside)], *objs)
    with open(elf, "rb") as f:
        e = ELFFile(f)
        text = e.get_section_by_name(".text")
        ro = e.get_section_by_name(".rodata")
        image = text.data() + ro.data()
        if ro["sh_addr"] + I_D != text["sh_addr"] + len(text.data()):
            sys.exit("gen_h264_hot: the tables do not follow the code")
        syms = {s.name: (s["st_value"], s["st_shndx"]) for s in
                e.get_section_by_name(".symtab").iter_symbols() if s.name}
        words = set()
        for sec in e.iter_sections():
            if sec["sh_type"] != "SHT_RELA" or sec.name not in (".rela.text", ".rela.rodata"):
                continue
            home = 0 if sec.name == ".rela.text" else I_D
            for r in sec.iter_relocations():
                if r["r_info_type"] == R_XTENSA_32:
                    words.add(r["r_offset"] + home - base)
    return image, syms, sorted(words)


def main():
    ap = argparse.ArgumentParser()
    for a in ("--lib", "--prefix", "--out", "--entries"):
        ap.add_argument(a, required=True)
    args = ap.parse_args()
    entries = args.entries.split(",")

    with tempfile.TemporaryDirectory() as tmp:
        lib = os.path.abspath(args.lib)
        members = run(args.prefix + "ar", "t", lib).split()
        subprocess.run([args.prefix + "ar", "x", lib], cwd=tmp, check=True)
        hot = [os.path.join(tmp, h + ".c.obj") for h in HOT]
        cold = [os.path.join(tmp, m) for m in members if os.path.join(tmp, m) not in hot]

        code = {l.split()[-1] for l in run(args.prefix + "nm", "--defined-only", *hot).splitlines()
                if re.search(r" T \S+$", l)}
        called = sorted(code & names(args.prefix, cold, "-u"))
        if called != sorted(entries):
            sys.exit("gen_h264_hot: the entries in CMakeLists.txt are not the library's:\n  "
                     + " ".join(called))
        outside = sorted(names(args.prefix, hot, "-u") -
                         names(args.prefix, hot, "--defined-only"))

        image, syms, words = link(args.prefix, tmp, hot, outside, BASE)
        far = BASE + 0x12340
        image2, _, _ = link(args.prefix, tmp, hot, outside, far)

    def word(b, off):
        return int.from_bytes(b[off:off + 4], "little")

    shared = sorted((v, n) for n, (v, _) in syms.items() if SHARED <= v < SHARED + 0x10000
                    and n.startswith("h264"))
    inside, imports, used = [], [], []
    for off in words:
        v = word(image, off)
        if BASE <= v < BASE + len(image) or BASE - I_D <= v < BASE - I_D + len(image):
            inside.append(off)
            continue
        if OUTSIDE <= v < OUTSIDE + len(outside) * 0x10000:
            i = (v - OUTSIDE) >> 16
            name, add = outside[i], (v - OUTSIDE) & 0xFFFF
        else:
            near = [(b, n) for b, n in shared if b <= v]
            if not near or v >= SHARED + 0x10000:
                sys.exit("gen_h264_hot: the word at %#x points nowhere known (%#x)" % (off, v))
            name, add = near[-1][1], v - near[-1][0]
        if name not in used:
            used.append(name)
        imports.append((off, used.index(name), add))

    # the check: the first image, moved by the tables, is the second
    moved = bytearray(image)
    for off in inside:
        moved[off:off + 4] = (word(image, off) + far - BASE).to_bytes(4, "little")
    if bytes(moved) != image2:
        sys.exit("gen_h264_hot: moved, the block is not the one linked there")

    def rows(vals, per):
        return ",\n".join("    " + ", ".join(vals[i:i + per]) for i in range(0, len(vals), per))

    os.makedirs(args.out, exist_ok=True)
    with open(os.path.join(args.out, "aos_h264_hot_image.c"), "w") as f:
        f.write("/* Generated by tools/gen_h264_hot.py from libtinyh264.a. */\n"
                '#include "aos_h264_hot_image.h"\n\n')
        for i, n in enumerate(used):
            f.write('extern char out%d[] asm("%s");\n' % (i, n))
        for i, n in enumerate(entries):
            f.write('extern char ent%d[] asm("__real_%s");\n' % (i, n))
        f.write("\nconst uint32_t aos_h264_hot_base = %#xu;\n" % BASE)
        f.write("const uint32_t aos_h264_hot_size = %d;\n" % len(image))
        f.write("const uint32_t aos_h264_hot_words[] = {\n%s\n};\n" % rows(
            ["0x%08x" % word(image, o) for o in range(0, len(image), 4)], 8))
        f.write("const int aos_h264_hot_n_inside = %d;\n" % len(inside))
        f.write("const uint16_t aos_h264_hot_inside[] = {\n%s\n};\n" % rows(
            ["%d" % (o // 4) for o in inside], 16))
        f.write("const int aos_h264_hot_n_imports = %d;\n" % len(imports))
        f.write("const aos_h264_hot_import_t aos_h264_hot_imports[] = {\n%s\n};\n" % rows(
            ["{ %d, out%d + %d }" % (o // 4, i, a) for o, i, a in imports], 4))
        f.write("const int aos_h264_hot_n_entries = %d;\n" % len(entries))
        f.write("const uint16_t aos_h264_hot_entry[] = {\n%s\n};\n" % rows(
            ["%d" % (syms[n][0] - BASE) for n in entries], 12))
        f.write("const void *const aos_h264_hot_flash[] = {\n%s\n};\n" % rows(
            ["ent%d" % i for i in range(len(entries))], 8))
        f.write("/* what aos_h264_hot.S jumps through */\n"
                "const void *aos_h264_hot_now[] = {\n%s\n};\n" % rows(
                    ["ent%d" % i for i in range(len(entries))], 8))

    with open(os.path.join(args.out, "aos_h264_hot_jump.S"), "w") as f:
        f.write("""/* Generated by tools/gen_h264_hot.py.
 *
 * One jump per entry. It runs in the caller's window, before the entry of the
 * function it goes to, so it may only touch a register that is nobody's yet:
 * after a call8, a9 is where that entry will put the new stack pointer.
 */
    .text
""")
        for i, n in enumerate(entries):
            f.write("""
    .literal_position
    .align 4
    .global __wrap_%s
    .type __wrap_%s, @function
__wrap_%s:
    movi    a9, aos_h264_hot_now
    l32i    a9, a9, %d
    jx      a9
    .size __wrap_%s, . - __wrap_%s
""" % (n, n, n, i * 4, n, n))
    print("gen_h264_hot: %d bytes, %d addresses inside, %d outside (%s), %d entries"
          % (len(image), len(inside), len(imports), " ".join(used), len(entries)))


if __name__ == "__main__":
    main()
