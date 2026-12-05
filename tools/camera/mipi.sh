#!/system/bin/sh
# S5K6B2 normal mode with the MIPI settings from the vision init, restart stream
w(){ i2ctransfer -f -y 13 w3@0x35 $(( $1 >> 8 )) $(( $1 & 0xff )) $2 >/dev/null 2>&1; }
w 0x4100 0x00
w 0x0100 0x00
for p in $*; do w ${p%%:*} ${p##*:}; done
w 0x0100 0x01
