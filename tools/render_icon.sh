#!/bin/sh
# Render resources/icon*.svg to icon.png (256), icon-small.png (64), icon.ico and icon.icns. Needs google-chrome
# (headless) and ImageMagick.
set -e
R=$(cd "$(dirname "$0")/../resources" && pwd); T=$(mktemp -d)
cp "$R/icon.svg" "$R/icon-bold.svg" "$T/"
for s in 1024 512 256 128 64 48 32 16; do
  f=icon.svg; [ $s -le 64 ] && f=icon-bold.svg
  printf '<html><body style="margin:0;background:transparent"><img src="%s" width="%s" height="%s"></body></html>' $f $s $s > "$T/i.html"
  google-chrome --headless=new --disable-gpu --hide-scrollbars --default-background-color=00000000 --window-size=$s,$s --screenshot="$T/icon-$s.png" "file://$T/i.html" 2>/dev/null
done
cd "$T"
convert icon-256.png icon-128.png icon-64.png icon-48.png icon-32.png icon-16.png "$R/icon.ico"
python3 -c "
import struct
e=[(b'ic07','icon-128.png'),(b'ic08','icon-256.png'),(b'ic09','icon-512.png'),(b'ic10','icon-1024.png')]
b=b''.join(t+struct.pack('>I',8+len(open(f,'rb').read()))+open(f,'rb').read() for t,f in e)
open('$R/icon.icns','wb').write(b'icns'+struct.pack('>I',8+len(b))+b)"
cp icon-256.png "$R/icon.png"; cp icon-64.png "$R/icon-small.png"
convert icon-32.png -scale 800% "$T/../libresorb-icon32-preview.png" 2>/dev/null || true
rm -r "$T"; echo "icons written to $R"
