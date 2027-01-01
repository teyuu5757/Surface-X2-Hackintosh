#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026-2027 teyuu5757 and the Surface X2 Hackintosh contributors
# Boot the candidate's ESP in the emulator from a USB disk image, with the log slot of the EFI.
source scripts/release/env.sh
container
DIR=$(linux mktemp -d /tmp/m66.XXXXXXXX)
trap '[[ "$DIR" == /tmp/m66.* ]] && linux rm -rf "$DIR"' EXIT
python3 -B - "$D/M66.BIN" <<'PY'
from pathlib import Path
import sys
Path(sys.argv[1]).write_bytes(b"SURFACE-2076-M66-V1".ljust(17*1024,b'\0'))
PY
docker cp "$D/esp/." "$C:$DIR/"
docker cp "$D/M66.BIN" "$C:$DIR/"
linux bash -ec 'cd "$1"; truncate -s 520M test.img; sgdisk -o -n4:2048:+512M -t4:ef00 test.img >/dev/null; F=test.img@@1048576; mformat -i "$F" -T 1048576 -F -v SURFACEM5 ::; mcopy -i "$F" -s EFI SHA256SUMS License-corecrypto.txt ::; mmd -i "$F" ::SURFLOG; mcopy -i "$F" M66.BIN ::SURFLOG/M66.BIN' -- "$DIR"
docker cp "$C:$DIR/test.img" "$D/test.img"
python3 -B - "$D" "$Q" <<'PY'
import subprocess as sp,sys,time,os,select
from pathlib import Path
d,q=map(Path,sys.argv[1:])
sys.path.insert(0,'tests/system')
import run_qemu,types
cfg=types.SimpleNamespace(qemu=q/'../../qemu-test',firmware=q/'share/qemu/edk2-aarch64-code.fd')
cmd=run_qemu.command(cfg,None,None,d/'qmp','no-controller',boot_disk=True)
cmd+=['-device','qemu-xhci,id=usb,addr=2','-drive',f'if=none,id=t5,format=raw,file={d}/test.img','-device','usb-storage,drive=t5,bus=usb.0,bootindex=1']
with sp.Popen(cmd,stdin=sp.PIPE,stdout=sp.PIPE,stderr=sp.STDOUT) as proc:
 log=b''; start=time.monotonic(); sent=False
 try:
  while time.monotonic()-start<85:
   if not select.select([proc.stdout],[],[],.4)[0]:continue
   buf=os.read(proc.stdout.fileno(),65536)
   if not buf:break
   log+=buf
   if not sent and b'menu: shown 1 entries' in log:
    sent=True
    proc.stdin.write(b'1');proc.stdin.flush()
   if b'before EBS EL2' in log or b'firmware retained' in log: break
 finally:
  proc.terminate()
  try: proc.wait(4)
  except sp.TimeoutExpired: proc.kill();proc.wait()
  (d/'usb.log').write_bytes(log)
  print([i for i in log.splitlines() if b'M6.6' in i or b'before EBS' in i][-2:])
  assert b'before EBS EL2' in log and b'file=0 file_us=' in log
PY
docker cp "$D/test.img" "$C:$DIR/booted.img"
linux bash -ec 'cd "$1"; mcopy -i booted.img@@1048576 ::SURFLOG/M66.BIN result.bin; fsck.fat --help >/dev/null 2>&1 || :' -- "$DIR"
docker cp "$C:$DIR/result.bin" "$D/qemu-result.bin"
