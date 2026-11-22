#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 alternateAP30firmware contributors
"""Talk to our own firmware in USB disk mode (development id 2207:a930), below the kernel's
disk driver: raw SCSI over the bulk-only transport.

  ap30usb.py info                 INQUIRY and capacity of both units, first sector of each
  ap30usb.py speed [unit] [MiB]   read speed
  ap30usb.py log                  the firmware's development log (vendor command FF E1)
  ap30usb.py loader               ask for the loader's USB mode (vendor command FF E0)
  ap30usb.py wait [seconds]       wait for the device
"""
import random
import struct
import sys
import time

import usb.core
import usb.util

VID, PID = 0x2207, 0xA930
TIMEOUT_MS = 5000


def present():
    return usb.core.find(idVendor=VID, idProduct=PID) is not None


class Disk:
    def __init__(self):
        self.dev = usb.core.find(idVendor=VID, idProduct=PID)
        if self.dev is None:
            sys.exit("our firmware's USB disk (2207:a930) is not there")
        intf = next(i for i in self.dev.get_active_configuration() if i.bInterfaceClass == 0x08)
        self.ifnum = intf.bInterfaceNumber
        self.detached = False
        try:
            if self.dev.is_kernel_driver_active(self.ifnum):
                self.dev.detach_kernel_driver(self.ifnum)
                self.detached = True
        except (NotImplementedError, usb.core.USBError):
            pass
        usb.util.claim_interface(self.dev, self.ifnum)
        eps = intf.endpoints()
        self.ep_in = next(e for e in eps if usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_IN)
        self.ep_out = next(e for e in eps if usb.util.endpoint_direction(e.bEndpointAddress) == usb.util.ENDPOINT_OUT)

    def scsi(self, lun, cdb, data_in=0, data_out=None):
        tag = random.getrandbits(32)
        n = data_in or (len(data_out) if data_out else 0)
        cbw = struct.pack("<IIIBBB", 0x43425355, tag, n, 0x80 if data_in else 0, lun, len(cdb)) + cdb.ljust(16, b"\0")
        self.ep_out.write(cbw, TIMEOUT_MS)
        data = b""
        if data_out:
            self.ep_out.write(data_out, TIMEOUT_MS)
        while len(data) < data_in:
            chunk = bytes(self.ep_in.read(data_in - len(data), TIMEOUT_MS))
            data += chunk
            if len(chunk) % 512:
                break
        csw = bytes(self.ep_in.read(13, TIMEOUT_MS))
        if len(csw) != 13 or csw[:4] != b"USBS" or csw[4:8] != cbw[4:8]:
            raise IOError(f"bad CSW {csw.hex()}")
        residue, status = struct.unpack_from("<IB", csw, 8)
        return status, data[:data_in - residue] if data_in else b""

    def sense(self, lun):
        st, d = self.scsi(lun, bytes([3, 0, 0, 0, 18, 0]), 18)
        return (d[2] & 15, d[12]) if len(d) >= 13 else None

    def capacity(self, lun):
        st, d = self.scsi(lun, bytes([0x25]) + bytes(9), 8)
        if st or len(d) < 8:
            return None
        last, bs = struct.unpack(">II", d)
        return last + 1, bs

    def read(self, lun, lba, count):
        st, d = self.scsi(lun, struct.pack(">BBIBHB", 0x28, 0, lba, 0, count, 0), count * 512)
        if st:
            raise IOError(f"READ(10) unit {lun} lba {lba}: failed, sense {self.sense(lun)}")
        return d

    def close(self):
        usb.util.release_interface(self.dev, self.ifnum)
        if self.detached:
            try:
                self.dev.attach_kernel_driver(self.ifnum)
            except usb.core.USBError:
                pass


def cmd_info(d):
    for lun in (0, 1):
        st, inq = d.scsi(lun, bytes([0x12, 0, 0, 0, 36, 0]), 36)
        print(f"unit {lun}: INQUIRY {inq[8:36].decode('ascii', 'replace')!r}")
        cap = d.capacity(lun)
        if not cap:
            print(f"  no medium (sense {d.sense(lun)})")
            continue
        print(f"  {cap[0]} sectors of {cap[1]} = {cap[0] * cap[1] / 2**20:.0f} MiB")
        s = d.read(lun, 0, 1)
        print(f"  sector 0: sig {s[510:512].hex()} oem {s[3:11]!r} type@82 {s[82:90]!r} part0 lba {struct.unpack_from('<I', s, 0x1c6)[0]}")


def cmd_speed(d, lun, mib):
    n, t0 = mib * 2048, time.time()
    for lba in range(0, n, 128):
        d.read(lun, lba, 128)
    dt = time.time() - t0
    print(f"unit {lun}: read {mib} MiB in {dt:.2f} s = {mib / dt:.2f} MiB/s")


def cmd_log(d):
    out, off = b"", 0
    while True:
        st, chunk = d.scsi(0, struct.pack(">BBIH", 0xFF, 0xE1, off, 0), 4096)
        out += chunk
        off += len(chunk)
        if len(chunk) < 4096:
            break
    print(out.decode("ascii", "replace"))


def main():
    a = sys.argv[1:]
    if not a:
        print(__doc__)
        return
    if a[0] == "wait":
        t0, limit = time.time(), float(a[1]) if len(a) > 1 else 30
        while time.time() - t0 < limit:
            if present():
                print(f"present after {time.time() - t0:.1f} s")
                return
            time.sleep(0.2)
        sys.exit("not there")
    d = Disk()
    try:
        if a[0] == "info":
            cmd_info(d)
        elif a[0] == "speed":
            cmd_speed(d, int(a[1]) if len(a) > 1 else 0, int(a[2]) if len(a) > 2 else 4)
        elif a[0] == "log":
            cmd_log(d)
        elif a[0] == "loader":
            st, _ = d.scsi(0, struct.pack(">BBIH", 0xFF, 0xE0, 0xFFFFFFFE, 1))
            print(f"asked for the loader: status {st}")
        else:
            print(__doc__)
    finally:
        try:
            d.close()
        except usb.core.USBError:
            pass


if __name__ == "__main__":
    main()
