# SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
# SPDX-License-Identifier: MIT
#
# The P4's console from the first boot line: start this, then start the app.
# The tty goes away and comes back when an app starts; this opens it again
# each time. It only reads, and it does not reset the chip.
# Read-only capture of the P4 console across re-enumerations. usage: cap.py <tty> <out> <seconds>
import os, sys, time, termios
tty, out, secs = sys.argv[1], sys.argv[2], float(sys.argv[3])
end = time.time() + secs
with open(out, 'wb') as f:
    while time.time() < end:
        try:
            fd = os.open(tty, os.O_RDONLY | os.O_NOCTTY | os.O_NONBLOCK)
        except OSError:
            time.sleep(0.01); continue
        try:
            try:
                a = termios.tcgetattr(fd); a[0] = 0; a[1] = 0; a[3] = 0
                a[2] = (a[2] | termios.CLOCAL | termios.CREAD) & ~termios.HUPCL
                termios.tcsetattr(fd, termios.TCSANOW, a)
            except termios.error:
                pass
            while time.time() < end:
                try:
                    d = os.read(fd, 4096)
                except BlockingIOError:
                    time.sleep(0.005); continue
                except OSError:
                    break
                if d:
                    f.write(d); f.flush()
                else:
                    time.sleep(0.005)
                    if not os.path.exists(tty): break
        finally:
            os.close(fd)
