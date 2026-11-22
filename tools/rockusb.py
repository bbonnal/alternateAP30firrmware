#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
"""Rockusb client for the AP30 loader USB mode.

Speaks the bulk-only command protocol used by Rockchip's rkdeveloptool
(CBW "USBC" 31 bytes -> optional data -> CSW "USBS" 13 bytes).
Writes exist only through the guarded functions of ap30flash.py (named regions, backup
check, image validation, header last, read-back of every chunk): see docs/03-plan.md 10.4.

usage (from tools/):  uv run rockusb.py <cmd> [args]
  list                       show Rockchip devices (VID 2207 / 071b)
  info                       test-unit-ready, flash id/info, chip info, capability
  read <lba> <count> <out>   read sectors (512 B) to a file
  dump <out> [--sectors N]   read the whole storage (or N sectors) + sha256
  backup                     the full backup every write asks for: work/backup/, with its hash
                             beside it; never over one that is there
  reset                      DEVICE_RESET (use before unplugging, or the loader may hang)
  wait [seconds]             wait until the loader (2207:262d) is there
  flash <fw1|fw2> <image> [--dry-run] [--vendor]   install an RKnanoFW image into a slot
  verify <fw1|fw2> <image>   compare a slot with an image
  restore <fw1|fw2|stock> [--dry-run]              put back a slot (or both) from the backup
  rehearse <1|2|3>           prove the write path with identical data (plan 10.4)

Stock firmware in USB-disk mode ("File Transfer") also accepts a Rockchip vendor SCSI
command, decoded from AP30 V1.7.8 overlay 12 (handler 0x03083cb6) and overlay 9:
  CDB = FF E0 <sub: u32 BE> <arg: u16 BE> 00 00
  sub 0xFFFFFFFF arg 12 -> 12 bytes IN          sub 0xFFFFFFFC arg 16 -> 16 bytes IN ("RKNANOC"...)
  sub 0xFFFFFFFE arg !=0 -> msg 0xB8 -> SysReboot(0,3): PMU_SYS_REG3=0xffff18af, reset -> loader Rockusb
  sub 0xFFFFFFFE arg 0   -> msg 0xB9 -> SysReboot(0x8c,1): jump to boot ROM [0x8c] -> mask-ROM Rockusb
  msc-info                   send the two read-only vendor queries
  msc-reboot loader|maskrom  ask the stock firmware to reboot into a Rockusb mode
"""
import hashlib
import random
import struct
import sys
import time

import usb.core
import usb.util

VIDS = (0x2207, 0x071B)
SECTOR = 512
CHUNK = 32  # sectors per READ_LBA: Echo Mini notes say larger transfers time out
TIMEOUT_MS = 5000

OP = dict(TEST_UNIT_READY=0x00, READ_FLASH_ID=0x01, READ_LBA=0x14, WRITE_LBA=0x15, READ_FLASH_INFO=0x1A,
          READ_CHIP_INFO=0x1B, READ_CAPABILITY=0xAA, DEVICE_RESET=0xFF)
DIR_IN, DIR_OUT = 0x80, 0x00


class RockUsb:
    def __init__(self, ready=True):
        devs = [d for d in usb.core.find(find_all=True) if d.idVendor in VIDS]
        devs = [d for d in devs if any(i.bInterfaceClass == 0xFF for c in d for i in c)]
        if not devs:
            sys.exit("no Rockusb device (vendor-class interface on VID 2207/071b) found")
        self.dev = devs[0]
        try:
            if self.dev.is_kernel_driver_active(0):
                self.dev.detach_kernel_driver(0)
        except (NotImplementedError, usb.core.USBError):
            pass
        intf = next(i for i in self.dev.get_active_configuration() if i.bInterfaceClass == 0xFF)
        usb.util.claim_interface(self.dev, intf.bInterfaceNumber)
        eps = intf.endpoints()
        self.ep_in = next(e for e in eps if usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_IN)
        self.ep_out = next(e for e in eps if usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_OUT)
        # Always TEST_UNIT_READY first. On 2026-11-20 a READ_LBA sent as the very first command
        # to a freshly started loader failed mid-transfer and left it deaf, twice; sessions that
        # began with TEST_UNIT_READY never did. (Cause not established; the rule is cheap.)
        if ready:
            st, _ = self.cmd(OP["TEST_UNIT_READY"], DIR_IN, 6)
            if st != 0:
                raise IOError(f"TEST_UNIT_READY status {st}")

    def cmd(self, op, flags, cblen, xfer_len=0, address=0, length=0, sub=0, out=None):
        tag = random.getrandbits(32)
        # CBWCB: opcode, reserved/subcode, u32 address (BE), reserved, u16 length (BE), 7 reserved
        cb = struct.pack(">BBIBH7x", op, sub, address, 0, length)
        cbw = struct.pack("<IIIBBB", 0x43425355, tag, xfer_len, flags, 0, cblen) + cb
        self.ep_out.write(cbw, TIMEOUT_MS)
        data = b""
        if out is not None:
            self.ep_out.write(out, TIMEOUT_MS)
        if xfer_len and flags == DIR_IN:
            while len(data) < xfer_len:
                data += bytes(self.ep_in.read(max(xfer_len - len(data), 512), TIMEOUT_MS))
        csw = bytes(self.ep_in.read(13, TIMEOUT_MS))
        sig, rtag, residue, status = struct.unpack("<IIIB", csw[:13])
        if sig != 0x53425355 or rtag != tag:
            raise IOError(f"bad CSW {csw.hex()}")
        return status, data[:xfer_len]

    def simple_in(self, name, n):
        return self.cmd(OP[name], DIR_IN, 6, n)

    def read_lba(self, lba, count):
        st, data = self.cmd(OP["READ_LBA"], DIR_IN, 10, count * SECTOR, lba, count)
        if st != 0:
            raise IOError(f"READ_LBA {lba:#x}+{count} status {st}")
        return data

    def _write_lba(self, lba, data):
        """Raw WRITE_LBA. Not for direct use: go through ap30flash, which holds the guards."""
        if len(data) % SECTOR or not 0 < len(data) // SECTOR <= CHUNK:
            raise ValueError("write must be 1..32 whole sectors")
        st, _ = self.cmd(OP["WRITE_LBA"], DIR_OUT, 10, len(data), lba, len(data) // SECTOR, out=data)
        if st != 0:
            raise IOError(f"WRITE_LBA {lba:#x}+{len(data) // SECTOR} status {st}")

    # the device interface ap30flash expects
    def read(self, lba, count):
        return self.read_lba(lba, count)

    def write(self, lba, data):
        self._write_lba(lba, data)

    def reset(self):
        return self.cmd(OP["DEVICE_RESET"], DIR_OUT, 6)[0]


class MscBot:
    """Raw USB mass-storage Bulk-Only Transport, to send the stock firmware's vendor SCSI command."""

    def __init__(self):
        self.dev = next((d for d in usb.core.find(find_all=True) if d.idVendor in VIDS
                         and any(i.bInterfaceClass == 0x08 for c in d for i in c)), None)
        if self.dev is None:
            sys.exit("no Rockchip USB-disk device found (is the player in File Transfer mode?)")
        intf = next(i for i in self.dev.get_active_configuration() if i.bInterfaceClass == 0x08)
        self.ifnum = intf.bInterfaceNumber
        self.detached = False
        if self.dev.is_kernel_driver_active(self.ifnum):
            self.dev.detach_kernel_driver(self.ifnum)  # unbinds usb-storage: the disks disappear meanwhile
            self.detached = True
        usb.util.claim_interface(self.dev, self.ifnum)
        eps = intf.endpoints()
        self.ep_in = next(e for e in eps if usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_IN)
        self.ep_out = next(e for e in eps if usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_OUT)

    def vendor(self, sub, arg, data_in=0):
        cdb = struct.pack(">BBIH2x", 0xFF, 0xE0, sub, arg)
        tag = random.getrandbits(32)
        cbw = struct.pack("<IIIBBB", 0x43425355, tag, data_in, 0x80 if data_in else 0, 0, len(cdb)) + cdb.ljust(16, b"\0")
        self.ep_out.write(cbw, TIMEOUT_MS)
        data = bytes(self.ep_in.read(max(data_in, 512), TIMEOUT_MS)) if data_in else b""
        csw = bytes(self.ep_in.read(13, TIMEOUT_MS))
        return data, csw

    def close(self):
        usb.util.release_interface(self.dev, self.ifnum)
        if self.detached:
            try:
                self.dev.attach_kernel_driver(self.ifnum)
            except usb.core.USBError:
                pass


def cmd_msc_info():
    m = MscBot()
    try:
        for sub, n in ((0xFFFFFFFF, 12), (0xFFFFFFFC, 16)):
            data, csw = m.vendor(sub, n, n)
            print(f"sub {sub:#010x}: data {data.hex()} {data!r}  csw {csw.hex()}")
    finally:
        m.close()


def cmd_msc_reboot(target):
    arg = {"loader": 1, "maskrom": 0}[target]
    m = MscBot()
    try:
        data, csw = m.vendor(0xFFFFFFFE, arg)
        print(f"sent reboot-to-{target}; csw {csw.hex()}")
    except usb.core.USBError as e:
        print(f"sent reboot-to-{target}; device dropped the link ({e}), which is expected")
    print("watch for a 2207:xxxx device, then run: uv run rockusb.py info")


def cmd_list():
    for d in usb.core.find(find_all=True):
        if d.idVendor in VIDS:
            ifs = [f"{i.bInterfaceClass:02x}/{i.bInterfaceSubClass:02x}/{i.bInterfaceProtocol:02x}" for c in d for i in c]
            print(f"{d.idVendor:04x}:{d.idProduct:04x} bcdDevice={d.bcdDevice:04x} bus {d.bus} addr {d.address} ifaces {ifs}")


def cmd_info():
    r = RockUsb()
    d = r.dev
    print(f"device {d.idVendor:04x}:{d.idProduct:04x} bcdDevice={d.bcdDevice:04x} "
          f"(bit0 of bcdDevice: 0 = loader, 1 = mask ROM, per rkdeveloptool)")
    print("TEST_UNIT_READY status", r.cmd(OP["TEST_UNIT_READY"], DIR_IN, 6)[0])
    # READ_CAPABILITY (0xAA) is not answered by the AP30 loader (times out), so it is not sent.
    for name, n in (("READ_FLASH_ID", 5), ("READ_FLASH_INFO", 11), ("READ_CHIP_INFO", 16)):
        try:
            st, data = r.simple_in(name, n)
            extra = ""
            if name == "READ_FLASH_INFO" and len(data) >= 4:
                secs = struct.unpack_from("<I", data)[0]
                extra = f"  -> {secs} sectors = {secs * SECTOR / 2**20:.1f} MiB"
            if name == "READ_CHIP_INFO":
                extra = f"  -> {data[::-1].decode('ascii', 'replace')!r} (reversed)"
            print(f"{name:16} status {st} data {data.hex()}{extra}")
        except (usb.core.USBError, IOError) as e:
            print(f"{name:16} failed: {e}")
    try:
        s0 = r.read_lba(0, 1)
        print("LBA 0 first 64 bytes:", s0[:64].hex())
    except (usb.core.USBError, IOError) as e:
        print("READ_LBA 0 failed:", e)


def cmd_read(lba, count, out):
    r = RockUsb()
    with open(out, "wb") as f:
        for pos in range(lba, lba + count, CHUNK):
            f.write(r.read_lba(pos, min(CHUNK, lba + count - pos)))
    print(f"wrote {count} sectors from LBA {lba:#x} to {out}")


def cmd_dump(out, sectors=None):
    r = RockUsb()
    if sectors is None:
        st, info = r.simple_in("READ_FLASH_INFO", 11)
        sectors = struct.unpack_from("<I", info)[0]
        print(f"flash info: {sectors} sectors ({sectors * SECTOR / 2**20:.1f} MiB)")
    h = hashlib.sha256()
    t0 = time.time()
    with open(out, "wb") as f:
        for pos in range(0, sectors, CHUNK):
            n = min(CHUNK, sectors - pos)
            for attempt in range(3):
                try:
                    data = r.read_lba(pos, n)
                    break
                except (usb.core.USBError, IOError) as e:
                    print(f"\nLBA {pos:#x}: {e}, retry {attempt + 1}")
            else:
                sys.exit(f"giving up at LBA {pos:#x}; partial dump kept in {out}")
            f.write(data)
            h.update(data)
            if pos % (CHUNK * 256) == 0:
                done = (pos + n) * SECTOR
                print(f"\r{done / 2**20:8.1f} MiB  {done / 2**20 / max(time.time() - t0, 1e-3):5.2f} MiB/s",
                      end="", flush=True)
    print(f"\ndone: {out}  sha256 {h.hexdigest()}")
    with open(out + ".sha256", "w") as f:
        f.write(f"{h.hexdigest()}  {out}\n")


def loader_present():
    return any(d.idVendor == 0x2207 and d.idProduct == 0x262D for d in usb.core.find(find_all=True))


def cmd_wait(seconds=60.0):
    t0 = time.time()
    while time.time() - t0 < seconds:
        if loader_present():
            time.sleep(0.5)
            print(f"loader present after {time.time() - t0:.1f} s")
            return True
        time.sleep(0.25)
    print(f"no loader (2207:262d) after {seconds:.0f} s")
    return False


def _progress(done, total):
    if done == total or done % (CHUNK * 64) == 0:
        print(f"\r  {done * SECTOR / 2**20:6.1f} / {total * SECTOR / 2**20:.1f} MiB", end="\n" if done == total else "", flush=True)


def cmd_flash(slot, image, dry_run, vendor):
    import ap30flash
    data = open(image, "rb").read()
    return ap30flash.flash_slot(RockUsb(), slot, data, ours=not vendor, dry_run=dry_run, progress=_progress)


def cmd_verify(slot, image):
    import ap30flash
    data = open(image, "rb").read()
    h = ap30flash.validate_image(data, ours=False)
    n = h["size"] // SECTOR + 1
    same = ap30flash.read_range(RockUsb(), ap30flash.REGIONS[slot][0], n) == data[:n * SECTOR]
    print(f"{slot}: {'identical to' if same else 'DIFFERENT from'} {image} ({n} sectors)")
    return same


def cmd_restore(what, dry_run):
    import ap30flash
    r = RockUsb()
    for slot in (("fw2", "fw1") if what == "stock" else (what,)):
        ap30flash.restore_slot(r, slot, dry_run=dry_run, progress=_progress)


def cmd_rehearse(step):
    import ap30flash
    ap30flash.rehearse(RockUsb(), step, progress=_progress)


def main():
    a = sys.argv[1:]
    if not a:
        print(__doc__)
        return
    if a[0] == "list":
        cmd_list()
    elif a[0] == "info":
        cmd_info()
    elif a[0] == "read":
        cmd_read(int(a[1], 0), int(a[2], 0), a[3])
    elif a[0] == "dump":
        n = int(a[a.index("--sectors") + 1], 0) if "--sectors" in a else None
        cmd_dump(a[1], n)
    elif a[0] == "backup":
        import ap30flash
        if ap30flash.BACKUP.exists():
            sys.exit(f"REFUSED: there is a backup already: {ap30flash.BACKUP} (move it away yourself if you mean it)")
        ap30flash.BACKUP.parent.mkdir(parents=True, exist_ok=True)
        cmd_dump(str(ap30flash.BACKUP))
        print("Keep a second copy of that file somewhere else: it holds this player's stock firmware and your files.")
    elif a[0] == "msc-info":
        cmd_msc_info()
    elif a[0] == "msc-reboot" and len(a) > 1 and a[1] in ("loader", "maskrom"):
        cmd_msc_reboot(a[1])
    elif a[0] == "reset":
        print("DEVICE_RESET status", RockUsb().reset())
    elif a[0] == "wait":
        sys.exit(0 if cmd_wait(float(a[1]) if len(a) > 1 else 60.0) else 1)
    elif a[0] in ("flash", "verify", "restore", "rehearse"):
        import ap30flash
        try:
            if a[0] == "flash" and len(a) > 2 and a[1] in ("fw1", "fw2"):
                cmd_flash(a[1], a[2], "--dry-run" in a, "--vendor" in a)
            elif a[0] == "verify" and len(a) > 2 and a[1] in ("fw1", "fw2"):
                sys.exit(0 if cmd_verify(a[1], a[2]) else 1)
            elif a[0] == "restore" and len(a) > 1 and a[1] in ("fw1", "fw2", "stock"):
                cmd_restore(a[1], "--dry-run" in a)
            elif a[0] == "rehearse" and len(a) > 1 and a[1] in ("1", "2", "3"):
                cmd_rehearse(int(a[1]))
            else:
                print(__doc__)
        except ap30flash.Refused as e:
            sys.exit(f"REFUSED: {e}")
    else:
        print(__doc__)


if __name__ == "__main__":
    main()
