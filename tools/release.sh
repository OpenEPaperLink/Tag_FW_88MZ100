#!/bin/sh -e
# Builds the release files in dist/ (upload them to a GitHub release): the firmware and manifest.json (OEPL2_Protocol, spec/10-firmware-update.md).
# Only panels that have run on a real tag. ARMGCC=/path/to/gcc-arm-none-eabi/bin/ tools/release.sh
cd "$(dirname "$0")/.."; rm -rf dist; mkdir dist
for p in ${PANELS:-75BWR 75BW 42BWR}; do
    make -s -C tag_fw/oepl2 clean
    make -s -j4 -C tag_fw/oepl2 PANEL=$p ARMGCC="$ARMGCC" firmware >dist/build.log 2>&1 || { tail -20 dist/build.log; exit 1; }
    if [ $p = 75BWR ]; then f=main2-fw.bin; else f=main2-$p-fw.bin; fi  # the Makefile names other panels' builds after them
    cp tag_fw/oepl2/build/$f dist/$p.tmp
done
rm -f dist/build.log
python3 - <<'P'
import glob, hashlib, json, os, re
files = []
for f in sorted(glob.glob('dist/*.tmp')):
    d = open(f, 'rb').read(); m = re.search(rb'OEPL2-FW/([A-Za-z0-9_]+)/0x([0-9A-Fa-f]{4})\0', d)
    build, ver = m[1].decode(), m[2].decode().upper(); name = 'oepl2-88mz100-%s-%s.bin' % (build, ver)
    os.rename(f, 'dist/' + name); print(name, len(d), 'bytes')
    files.append({'url': name, 'sha256': hashlib.sha256(d).hexdigest(), 'size': len(d), 'kind': 'tag', 'chip': '88mz100', 'build': build,
                  'ota_type': 'oepl2-88mz100-' + build, 'version': ver})
notes = re.search(r'^## %s\n(.*?)(?=^## |\Z)' % ver, open('CHANGELOG.md').read(), re.M | re.S)[1].strip()
json.dump({'schema': 1, 'files': files, 'notes': notes}, open('dist/manifest.json', 'w'), indent=1)
open('dist/notes.md', 'w').write(notes + '\n')
P
