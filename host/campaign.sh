#!/bin/bash
# campaign.sh N - N real power cuts (kill -9 QEMU) at random moments:
# during a dose, during recovery, or while idle. After each reboot an in-doubt
# command is reconciled ONLY from the external witness. Invariant checked at
# the end on the witness log: no command id was ever delivered twice.
set -u
N=${1:-20}
VMDIR=${VMDIR:?set VMDIR}; VMKEY=${VMKEY:?set VMKEY}
WITNESS=${WITNESS:-$PWD/campaign_witness.log}
BIN=${BIN:-$(cd "$(dirname "$0")/.." && pwd)}
KNOWN=${KNOWN:-$(dirname "$VMKEY")/known_hosts}
SSHO=(-i "$VMKEY" -p 2222 -o UserKnownHostsFile="$KNOWN" -o LogLevel=ERROR -o BatchMode=yes
      -o ConnectTimeout=5 -o ServerAliveInterval=2 -o ServerAliveCountMax=2)
vm()   { ssh "${SSHO[@]}" root@127.0.0.1 "$@"; }
count(){ tr -d '\r' < "$WITNESS" | grep -o 'WITNESS DOSE [0-9]*' | grep -cx "WITNESS DOSE $1"; }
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
start() {
  vm "cd /data/act_once && (nohup ./act_out </dev/null >act.log 2>&1 &) && sleep 1 && (nohup ./onced -H 1500 </dev/null >onced.log 2>&1 &)"
  sleep 1
}

: > "$WITNESS"
boot
vm "mkdir -p /data/act_once && rm -f /data/act_once/journal.bin"
scp -q -P 2222 -i "$VMKEY" -o UserKnownHostsFile="$KNOWN" -o LogLevel=ERROR \
    "$BIN/onced" "$BIN/act_out" "$BIN/oncectl" root@127.0.0.1:/data/act_once/
next=1; doubts=0; refusals=0; reconciled_d=0; reconciled_n=0
for i in $(seq 1 "$N"); do
  start
  st=$(vm /data/act_once/oncectl status)
  if [[ $st == IN_DOUBT* ]]; then
    doubts=$((doubts + 1)); id=${st#IN_DOUBT }; id=${id%% *}
    out=$(vm /data/act_once/oncectl dose "$id"); [[ $out == REFUSED_IN_DOUBT* ]] && refusals=$((refusals + 1))
    if [ "$(count "$id")" -ge 1 ]; then
      vm /data/act_once/oncectl reconcile "$id" delivered >/dev/null; reconciled_d=$((reconciled_d + 1))
    else
      vm /data/act_once/oncectl reconcile "$id" not_delivered >/dev/null; reconciled_n=$((reconciled_n + 1))
    fi
  fi
  phase=$((RANDOM % 3))
  if [ $phase -eq 0 ]; then                       # cut during recovery
    sleep "0.$((RANDOM % 9 + 1))"
    where=recovery
  else
    for _ in $(seq 1 30); do vm /data/act_once/oncectl status | grep -q gate=OPEN && break; sleep 0.5; done
    last=$(vm /data/act_once/oncectl status | sed -n 's/.*last=\([0-9]*\).*/\1/p')
    next=$((last + 1))
    vm /data/act_once/oncectl dose "$next" >/dev/null 2>&1 &
    if [ $phase -eq 1 ]; then sleep "$((RANDOM % 2)).$((RANDOM % 10))"; where="dose #$next"
    else sleep 3; where="idle after #$next"; fi
  fi
  kill -9 "$PID"; wait "$PID" 2>/dev/null
  printf 'cut %2d/%d  during %s\n' "$i" "$N" "$where"
  boot
done
start; sleep 1
vm /data/act_once/oncectl status
kill -9 "$PID"; wait "$PID" 2>/dev/null

dups=$(tr -d '\r' < "$WITNESS" | grep -o 'WITNESS DOSE [0-9]*' | sort | uniq -d | wc -l)
total=$(tr -d '\r' < "$WITNESS" | grep -o 'WITNESS DOSE [0-9]*' | wc -l)
echo "RESULT: $N power cuts, $total doses witnessed outside the VM, $dups delivered twice"
echo "        $doubts reboots found a command in doubt, $refusals resends refused,"
echo "        reconciled from the witness: $reconciled_d delivered, $reconciled_n not delivered"
