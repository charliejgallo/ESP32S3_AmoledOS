#!/bin/zsh
#
# Uploads the built .so files to the board over wifi, without taking the card
# out.
#
#   ./tools/install_apps.sh 192.168.1.116          all of them
#   ./tools/install_apps.sh 192.168.1.116 gemas    just one
#
# build_apps.sh BUILDS but does not install: it leaves the .so files in
# apps/<x>/build/ and says "ready to copy to /sdcard/apps/". If you forget this
# step, the board goes on running the old binaries and the symptom is thoroughly
# confusing -it really happened-: the firmware and its built-in apps show in the
# new language, and the dynamic apps stay in Spanish, because the card's .so
# files predate the marking.
#
# The firmware loads the .so files ONCE at startup, so this restarts the board
# when it finishes. Without the restart nothing changes and it looks as though
# it did not work.
#
# An app's portal page (apps/<x>/web/<x>.html) goes next to its .so, and the
# watch serves it at /<x> (docs/PORTAL.md). A page needs no restart, only a
# reload in the browser, so when nothing but pages goes up -an app whose .so
# is not built, or PAGES=1- the board is not restarted.
#
#   PAGES=1 ./tools/install_apps.sh charlie.local radio   only Radio's page
#
# The watchfaces of faces/ (v0.15.0, docs/FACES.md) go with them, by name like
# an app ("face_agua"), and not to the card: straight into the flash
# (dir=faces), where they run from. Their page goes beside them.
# Off a trusted network the watch's API wants its token (docs/SECURITY.md):
# AOS_TOKEN=<token> from the portal's Settings, sent with every request.
curl() { command curl ${AOS_TOKEN:+-H} ${AOS_TOKEN:+"Authorization: Bearer $AOS_TOKEN"} "$@"; }
set -e
ROOT=${0:a:h:h}
HOST=${1:?usage: install_apps.sh <ip-or-name> [app...]}
shift
WANT=("$@")

files=()
dirs=()                 # where each one goes: dir=apps, or dir=faces
cuts=()                 # temporary directories with a pack's parts
stale=()                # dest/name.N: the first part number a pack no longer has
PART=7340032            # 7 MB: the portal takes 8 MB per upload
pages=0
for d in $ROOT/apps/*(/) $ROOT/faces/face_*(/N); do
    name=${d:t}
    (( ${#WANT[@]} )) && [[ ${WANT[(Ie)$name]} -eq 0 ]] && continue
    dest=apps
    [[ $d == $ROOT/faces/* ]] && dest=faces
    for page in $d/web/*.html(.N); do files+=($page); dirs+=($dest); pages=$((pages + 1)); done
    [[ -n $PAGES ]] && continue
    so=($d/build/*.so(.N))
    (( ${#so[@]} )) && { files+=($so[1]); dirs+=($dest); }
    # an app's own data pack (golf's art): it goes next to the .so. A pack
    # over the portal's 8 MB per upload goes in 7 MB parts (monsterhop.pak,
    # monsterhop.pak.1...), which the app reads as one file. The parts are
    # cut here from assets/<name>.pak, every time: the ones pack_assets.py
    # leaves in assets/card/ are not in git, and a checkout that got a new
    # pack through a merge kept the old parts (2026-12-05: Monster Hop's of
    # 22/9 against the pack of 28/9; the upload of the first part failed and
    # the portal left it empty on the card).
    paks=($d/assets/*.pak(.N))
    (( ${#paks[@]} )) || paks=($d/assets/card/*.pak*(.N))      # a card-only pack
    for pak in $paks; do
        size=$(wc -c < $pak | tr -d ' ')
        if [[ $pak == */card/* ]] || (( size <= 8000000 )); then
            files+=($pak); dirs+=($dest)
            continue
        fi
        cut=$(mktemp -d)
        cuts+=($cut)
        n=$(( (size + PART - 1) / PART ))
        for (( i = 0; i < n; i++ )); do
            part=$cut/${pak:t}
            (( i )) && part=$part.$i
            dd if=$pak of=$part bs=$PART skip=$i count=1 2>/dev/null
            files+=($part); dirs+=($dest)
        done
        # a pack that shrank: the parts after the last must go, or the app
        # reads them as the rest of the file
        stale+=("$dest/${pak:t}.$n")
    done
done
(( ${#cuts[@]} )) && trap "rm -rf ${(j: :)cuts}" EXIT
(( ${#files[@]} )) || { echo "no .so found - run ./tools/build_apps.sh first"; exit 1; }

echo "== ${#files[@]} files ($pages pages) -> $HOST =="
total=0
for (( k = 1; k <= ${#files[@]}; k++ )); do
    f=$files[$k]
    name=${f:t}
    size=$(wc -c < $f | tr -d ' ')
    # 7 MB took 70 s on 2026-12-05: a minute plus 50 KB/s
    code=$(curl -sS -o /dev/null -w '%{http_code}' --max-time $(( 60 + size / 50000 )) \
        -X POST "http://$HOST/api/upload?dir=$dirs[$k]&name=$name" --data-binary "@$f") || code=000
    if [[ $code == 2* ]]; then
        printf "   %-18s %7s B  ok\n" $name $size
        (( total += size ))
    else
        printf "   %-18s %7s B  FAILED (HTTP %s)\n" $name $size $code
        exit 1
    fi
done
echo "   $total bytes in total"
for s in $stale; do
    base=${s:t:r} k=${s:e}
    for (( j = k; j < k + 4; j++ )); do
        curl -s -o /dev/null --max-time 10 -X POST "http://$HOST/api/delete?dir=${s:h}&name=$base.$j"
    done
done
echo
if (( ${#files[@]} == pages )); then
    echo "only pages: no restart, reload the page in the browser"
    exit 0
fi
# A bare 'python' may be the system's python2, which has no pyserial: the
# upload succeeds, the restart fails with an ImportError and the board is left
# with the old .so files loaded, which is exactly the symptom this script
# exists to prevent. We look for an interpreter that HAS pyserial, not one that
# exists.
#
# And mind WHERE to look: on a Mac with ESP-IDF installed, the only python with
# pyserial is usually the IDF's virtual environment's, not the system's.
# Without this search the script uploads the .so files and then reports that it
# cannot restart, which is half the job and the less obvious half.
PYBIN=""
for cand in \
    ${IDF_PYTHON_ENV_PATH:+$IDF_PYTHON_ENV_PATH/bin/python} \
    ~/.espressif/python_env/*/bin/python(N) \
    python3 python
do
    if command -v $cand > /dev/null 2>&1 && $cand -c "import serial" 2>/dev/null; then
        PYBIN=$cand
        break
    fi
done

echo "restarting the board (the .so files are loaded at startup)..."
ports=(/dev/cu.usbmodem*(N))
PORT=${ports[1]}
if [[ -n $PORT && -n $PYBIN ]]; then
    $PYBIN - $PORT <<'PY'
import sys, time, serial
s = serial.Serial(sys.argv[1], 115200)
s.dtr = False; s.rts = True; time.sleep(0.1); s.rts = False
PY
    echo "   done, restarted over $PORT"
elif [[ -n $PORT ]]; then
    echo "   there is a port but no python with pyserial (try 'source ~/esp/esp-idf/export.sh')"
    echo "   restart the board by hand so it picks up the new .so files"
else
    # No cable: the portal restarts it (the same call install_fw.sh makes
    # after an OTA, which restarts whether or not an image is pending).
    if [[ $(curl -s -o /dev/null -w '%{http_code}' --max-time 10 -X POST \
            "http://$HOST/api/ota/restart") == 2* ]]; then
        echo "   done, restarted over wifi"
    else
        echo "   no serial port and the portal did not answer: restart the board by hand"
    fi
fi
