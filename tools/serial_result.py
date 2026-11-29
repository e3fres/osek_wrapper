"""Reset an ESP32 board over its serial port and print its output until
"OSEK_TEST_RESULT: PASS|FAIL". Exit 0 on PASS, 1 on FAIL, 2 on timeout.

    serial_result.py <port> <timeout s> <log file>
"""
import re
import sys
import time

import serial

port, timeout_s, log_path = sys.argv[1], float(sys.argv[2]), sys.argv[3]
result_re = re.compile(rb"OSEK_TEST_RESULT: (PASS|FAIL)")

with serial.Serial(port, 115200, timeout=0.1) as ser, open(log_path, "wb") as log:
    # Hard reset as esptool does it (also for USB-Serial-JTAG): EN via RTS,
    # DTR released so the chip boots from flash rather than into download mode.
    ser.dtr = False
    ser.rts = True
    time.sleep(0.2)
    ser.rts = False
    ser.reset_input_buffer()

    buf = b""
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        chunk = ser.read(4096)
        if not chunk:
            continue
        log.write(chunk)
        sys.stdout.write(chunk.replace(b"\r", b"").decode("utf-8", "replace"))
        sys.stdout.flush()
        buf = (buf + chunk)[-256:]
        m = result_re.search(buf)
        if m:
            time.sleep(0.3)  # let the rest of the output arrive
            rest = ser.read(4096)
            log.write(rest)
            sys.stdout.write(rest.replace(b"\r", b"").decode("utf-8", "replace"))
            sys.exit(0 if m.group(1) == b"PASS" else 1)
print(f"\nno result within {timeout_s:.0f}s (log: {log_path})")
sys.exit(2)
