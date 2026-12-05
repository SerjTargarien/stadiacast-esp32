#!/usr/bin/env python3
"""Test tool for the dongle's USB control channel (protocol v1).

Protocol layout: main/usb_ctrl.c. Run as root on the PC the dongle is plugged
into (no Wi-Fi needed):
  sudo python3 tools/usbctl.py                 show every dongle's INFO and STATUS
  sudo python3 tools/usbctl.py watch           STATUS once a second (Ctrl+C stops)
  sudo python3 tools/usbctl.py selftest        requests that must be refused + harmless valid ones
  sudo python3 tools/usbctl.py poll 60         20 requests/s for 60 s (play meanwhile)
  sudo python3 tools/usbctl.py set ID VALUE    e.g. set 5 1310  (deadzone 4%)
  sudo python3 tools/usbctl.py action ID [ARG] e.g. action 1 0  (rumble player 1)
With several devices, --dongle N picks one (default: the first that answers).
"""
import ctypes
import errno
import fcntl
import glob
import os
import struct
import sys
import time

VIDPIDS = {(0x18D1, 0x9400), (0x1209, 0x9401), (0x054C, 0x09CC), (0x057E, 0x2009), (0x054C, 0x0268)}
MARKER = 0x5344
GET_INFO, GET_STATUS, SET, ACTION = 0xA0, 0xA1, 0xA2, 0xA3
MODES = ["Stadia HID", "XInput", "DS4", "Switch Pro", "PS3"]
CHARGE = ["?", "battery", "charging", "full"]


class CtrlTransfer(ctypes.Structure):
    _fields_ = [("bRequestType", ctypes.c_uint8), ("bRequest", ctypes.c_uint8),
                ("wValue", ctypes.c_uint16), ("wIndex", ctypes.c_uint16),
                ("wLength", ctypes.c_uint16), ("timeout", ctypes.c_uint32),
                ("data", ctypes.c_void_p)]


# _IOWR('U', 0, struct usbdevfs_ctrltransfer)
USBDEVFS_CONTROL = (3 << 30) | (ctypes.sizeof(CtrlTransfer) << 16) | (ord("U") << 8) | 0


def control(fd, rtype, req, value, index, data_or_len):
    if isinstance(data_or_len, int):
        buf = ctypes.create_string_buffer(data_or_len)
        length = data_or_len
    else:
        buf = ctypes.create_string_buffer(bytes(data_or_len), len(data_or_len))
        length = len(data_or_len)
    xfer = CtrlTransfer(rtype, req, value, index, length, 1000, ctypes.cast(buf, ctypes.c_void_p))
    n = fcntl.ioctl(fd, USBDEVFS_CONTROL, xfer)
    return buf.raw[:n]


def get(fd, req):
    return control(fd, 0xC0, req, MARKER, 0, 255)


def send(fd, req, ident, value):
    control(fd, 0x40, req, MARKER, ident, struct.pack("<H", value))


def candidates():
    out = []
    for d in sorted(glob.glob("/sys/bus/usb/devices/*")):
        try:
            vid = int(open(d + "/idVendor").read(), 16)
            pid = int(open(d + "/idProduct").read(), 16)
            bus = int(open(d + "/busnum").read())
            dev = int(open(d + "/devnum").read())
        except (OSError, ValueError):
            continue
        if (vid, pid) in VIDPIDS:
            out.append(("/dev/bus/usb/%03d/%03d" % (bus, dev), "%04x:%04x" % (vid, pid)))
    return out


def parse_info(b):
    if len(b) < 36 or b[:4] != b"SDNG":
        raise ValueError("bad INFO: %r" % b)
    return {"proto": b[4], "len": b[5], "id": b[6:12].hex(":"),
            "version": b[12:36].split(b"\0")[0].decode(errors="replace"),
            "ssid": b[40:72].split(b"\0")[0].decode(errors="replace") if len(b) >= 72 else ""}


def parse_status(b):
    if len(b) < 28 or b[0] < 28:
        raise ValueError("bad STATUS: %r" % b)
    gain, dz = struct.unpack_from("<HH", b, 4)
    st = {"mode": b[1], "players": b[2], "flags": b[3], "gain": gain, "dz": dz,
          "tx": b[8], "channel": b[9], "p": []}
    for i in range(4):
        f, batt, rssi, chg = struct.unpack_from("<BbbB", b, 12 + 4 * i)
        st["p"].append({"on": bool(f & 1), "batt": batt, "rssi": rssi, "charge": chg})
    return st


def fmt_status(st):
    fl = st["flags"]
    mode = MODES[st["mode"]] if st["mode"] < len(MODES) else str(st["mode"])
    head = ("%s, %dP | mic %s gain %.1fx | dz %d | tx %+d dBm ch %d | auto-pair %s | headset %s | home Wi-Fi %s" % (
        mode, st["players"], "muted" if fl & 1 else "on", st["gain"] / 256, st["dz"],
        st["tx"] // 4, st["channel"], "on" if fl & 2 else "off", "yes" if fl & 4 else "no",
        "saved" if fl & 8 else "not saved"))
    rows = []
    for i, p in enumerate(st["p"][:st["players"]]):
        if p["on"]:
            chg = CHARGE[p["charge"]] if p["charge"] < len(CHARGE) else str(p["charge"])
            rows.append("  P%d: %s%%  %s dBm  %s" % (i + 1, p["batt"], p["rssi"] if p["rssi"] != -127 else "?", chg))
        else:
            rows.append("  P%d: waiting" % (i + 1))
    return head + "\n" + "\n".join(rows)


def answers(path):
    fd = os.open(path, os.O_RDWR)
    try:
        get(fd, GET_INFO)
        return True
    except OSError:
        return False
    finally:
        os.close(fd)


def refused(fn):
    try:
        fn()
    except OSError as e:
        return e.errno == errno.EPIPE
    return False


def selftest(fd):
    ok = True

    def check(name, good):
        nonlocal ok
        ok &= good
        print("%-52s %s" % (name, "OK" if good else "FAIL"))

    info = parse_info(get(fd, GET_INFO))
    check("INFO answers", info["proto"] == 1)
    check("INFO has the Wi-Fi name (%s)" % (info["ssid"] or "missing"), info["len"] >= 72 and info["ssid"] != "")
    st = parse_status(get(fd, GET_STATUS))
    check("STATUS answers", True)
    check("GET without marker is refused", refused(lambda: control(fd, 0xC0, GET_STATUS, 0, 0, 64)))
    check("GET to interface recipient is refused", refused(lambda: control(fd, 0xC1, GET_STATUS, MARKER, 0, 64)))
    check("unknown request 0xA4 is refused", refused(lambda: control(fd, 0xC0, 0xA4, MARKER, 0, 64)))
    check("SET without marker is refused", refused(lambda: control(fd, 0x40, SET, 0, 5, b"\0\0")))
    check("SET unknown setting 99 is refused", refused(lambda: send(fd, SET, 99, 0)))
    check("SET deadzone 1234 (not offered) is refused", refused(lambda: send(fd, SET, 5, 1234)))
    check("SET mode 7 is refused", refused(lambda: send(fd, SET, 1, 7)))
    check("SET players 0 is refused", refused(lambda: send(fd, SET, 2, 0)))
    check("SET with 1 data byte is refused", refused(lambda: control(fd, 0x40, SET, MARKER, 5, b"\0")))
    check("ACTION unknown 9 is refused", refused(lambda: send(fd, ACTION, 9, 0)))
    check("ACTION identify player %d (not configured) refused" % (st["players"] + 1),
          st["players"] >= 4 or refused(lambda: send(fd, ACTION, 1, st["players"])))
    if not st["flags"] & 8:
        check("ACTION update without home Wi-Fi is refused", refused(lambda: send(fd, ACTION, 3, 0)))
    # Harmless valid requests: write back the current deadzone, rumble P1.
    send(fd, SET, 5, st["dz"])
    check("SET deadzone to its current value accepted", True)
    send(fd, ACTION, 1, 0)
    check("ACTION identify P1 accepted (P1 rumbles if connected)", True)
    time.sleep(0.5)
    check("STATUS still answers", parse_status(get(fd, GET_STATUS))["dz"] == st["dz"])
    print("\nALL OK" if ok else "\nSOME CHECKS FAILED")


def poll(fd, seconds):
    n = errs = 0
    worst = 0.0
    end = time.monotonic() + seconds
    print("Polling STATUS 20x/s for %d s. Play meanwhile and watch for input lag." % seconds)
    while time.monotonic() < end:
        t = time.monotonic()
        try:
            parse_status(get(fd, GET_STATUS))
        except (OSError, ValueError) as e:
            errs += 1
            print("error:", e)
        worst = max(worst, time.monotonic() - t)
        n += 1
        time.sleep(max(0, 0.05 - (time.monotonic() - t)))
    print("%d requests, %d errors, slowest %.1f ms" % (n, errs, worst * 1000))


def main():
    args = sys.argv[1:]
    idx = None
    if "--dongle" in args:
        i = args.index("--dongle")
        idx = int(args[i + 1])
        del args[i:i + 2]
    cmd = args[0] if args else "show"

    devs = candidates()
    if not devs:
        print("No device with a dongle VID:PID found.")
        return 1
    if cmd == "show":
        for path, vp in devs:
            fd = os.open(path, os.O_RDWR)
            try:
                info = parse_info(get(fd, GET_INFO))
                print("%s %s  dongle %s (%s)  v%s  protocol %d" % (
                    path, vp, info["ssid"] or "?", info["id"], info["version"], info["proto"]))
                print(fmt_status(parse_status(get(fd, GET_STATUS))))
            except OSError as e:
                print("%s %s  no answer (%s): firmware without the protocol, or a real controller" % (path, vp, e.strerror))
            finally:
                os.close(fd)
        return 0

    if idx is None:
        idx = next((i for i, (path, _) in enumerate(devs) if answers(path)), 0)
    path, vp = devs[idx]
    fd = os.open(path, os.O_RDWR)
    try:
        if cmd == "watch":
            while True:
                print(time.strftime("%H:%M:%S"), fmt_status(parse_status(get(fd, GET_STATUS))), flush=True)
                time.sleep(1)
        elif cmd == "selftest":
            selftest(fd)
        elif cmd == "poll":
            poll(fd, int(args[1]) if len(args) > 1 else 60)
        elif cmd == "set":
            send(fd, SET, int(args[1]), int(args[2]))
            print("accepted")
        elif cmd == "action":
            send(fd, ACTION, int(args[1]), int(args[2]) if len(args) > 2 else 0)
            print("accepted")
        else:
            print(__doc__)
            return 2
    except KeyboardInterrupt:
        pass
    except OSError as e:
        print("refused" if e.errno == errno.EPIPE else "error: %s" % e)
        return 1
    finally:
        os.close(fd)
    return 0


if __name__ == "__main__":
    sys.exit(main())
