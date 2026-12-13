#!/bin/bash
# demo.sh - "Two blackouts, one dose" on a QNX 8.0 QEMU VM, with REAL power cuts
# (kill -9 of the QEMU process). Runs on the Linux host.
#
# Needs: VMDIR (folder with output/ifs.bin and output/disk-qemu (raw image) from mkqnximage),
#        VMKEY (ssh private key for root on the VM). Optional: WITNESS (log file).
set -u
VMDIR=${VMDIR:?set VMDIR}; VMKEY=${VMKEY:?set VMKEY}
WITNESS=${WITNESS:-$PWD/witness.log}          # the serial line = the external counter
BIN=${BIN:-$(cd "$(dirname "$0")/.." && pwd)}
KNOWN=${KNOWN:-$(dirname "$VMKEY")/known_hosts}
PID=""; BLACKOUTS=0
SSHO=(-i "$VMKEY" -p 2222 -o UserKnownHostsFile="$KNOWN" -o LogLevel=ERROR -o BatchMode=yes
      -o ConnectTimeout=5 -o ServerAliveInterval=2 -o ServerAliveCountMax=2)
vm()   { ssh "${SSHO[@]}" root@127.0.0.1 "$@"; }
say()  { printf '\n\033[1m== %s\033[0m\n' "$*"; }
count(){ tr -d '\r' < "$WITNESS" 2>/dev/null | grep -o 'WITNESS DOSE [0-9]*' | grep -cx "WITNESS DOSE $1"; }

boot() {
  CPU="-cpu max"; [ -w /dev/kvm ] && CPU="-enable-kvm -cpu host"
  qemu-system-x86_64 $CPU -smp 2 -m 1G -display none \
    -kernel "$VMDIR/output/ifs.bin" -drive file="$VMDIR/output/disk-qemu",format=raw,if=ide \
    -netdev user,id=n0,hostfwd=tcp:127.0.0.1:2222-:22 -device virtio-net-pci,netdev=n0 \
    -chardev file,id=s0,path="$WITNESS",append=on -serial chardev:s0 >/dev/null 2>&1 &
  PID=$!
  for _ in $(seq 1 90); do vm true 2>/dev/null && return 0; sleep 2; done
  echo "VM did not boot"; exit 1
}
cut() {                                   # the power cut: no shutdown, no sync
  kill -9 "$PID"; wait "$PID" 2>/dev/null
  BLACKOUTS=$((BLACKOUTS + 1))
  printf '\033[31m  *** POWER CUT #%d (kill -9 QEMU) ***\033[0m\n' "$BLACKOUTS"
}
start() {                                 # what the boot scripts would do
  vm "cd /data/act_once && (nohup ./act_out </dev/null >act.log 2>&1 &) && sleep 1 && (nohup ./onced -H 3000 $1 </dev/null >onced.log 2>&1 &)"
  sleep 1
}
wait_gate() { for _ in $(seq 1 30); do vm /data/act_once/oncectl status | grep -q 'gate=OPEN' && return 0; sleep 1; done; return 1; }
panel() {
  printf '\n  +--------------------------------------------------+\n'
  printf   '  |  BLACKOUTS: %-3s  DOSES OF #42 (outside VM): %-3s |\n' "$BLACKOUTS" "$(count 42)"
  printf   '  +--------------------------------------------------+\n'
}

run() {                                   # $1 = "" (safe) or "-U" (naive retry)
  BLACKOUTS=0; : > "$WITNESS"
  say "Boot 1: install, clean journal, start controller ${1:-(safe)}"
  boot
  vm "mkdir -p /data/act_once && rm -f /data/act_once/journal.bin"
  scp -q -P 2222 -i "$VMKEY" -o UserKnownHostsFile="$KNOWN" -o LogLevel=ERROR \
      "$BIN/onced" "$BIN/act_out" "$BIN/oncectl" root@127.0.0.1:/data/act_once/
  start "$1"; wait_gate; vm /data/act_once/oncectl status
  say "oncectl dose 42  ->  cut the power the moment the dose leaves the machine"
  vm /data/act_once/oncectl dose 42 >/dev/null 2>&1 &
  for _ in $(seq 1 300); do [ "$(count 42)" -ge 1 ] && break; sleep 0.05; done
  echo "  witness: $(count 42) x WITNESS DOSE 42"; cut; panel

  say "Boot 2: power returns... and fails again during recovery"
  boot; start "$1"; sleep 2; vm /data/act_once/oncectl status; cut; panel

  say "Boot 3: power stable"
  boot; start "$1"; sleep 7
  vm cat /data/act_once/onced.log
  vm /data/act_once/oncectl status
  echo "\$ oncectl dose 42"; vm /data/act_once/oncectl dose 42
  echo "\$ oncectl dose 43"; vm /data/act_once/oncectl dose 43
  panel
}

say "SAFE controller"
run ""
say "Operator reconciles #42 against the external witness ($(count 42) dose seen)"
[ "$(count 42)" -eq 1 ] && vm /data/act_once/oncectl reconcile 42 delivered
wait_gate; vm /data/act_once/oncectl status
echo "\$ oncectl dose 43"; vm /data/act_once/oncectl dose 43; sleep 4
echo "  witness lines: #42 = $(count 42), #43 = $(count 43)"
SAFE42=$(count 42); SAFE43=$(count 43)
kill -9 "$PID"; wait "$PID" 2>/dev/null

say "NEGATIVE CONTROL: the same two blackouts with a naive retry (-U)"
run "-U"
UNSAFE42=$(count 42)
kill -9 "$PID"; wait "$PID" 2>/dev/null

say "RESULT"
echo "  safe controller : 2 blackouts -> #42 delivered $SAFE42 time(s), then #43 delivered $SAFE43 time(s)"
echo "  naive retry     : 2 blackouts -> #42 delivered $UNSAFE42 time(s)"
