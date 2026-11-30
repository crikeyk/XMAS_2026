# Debug tools

Nothing in this folder is copied onto a cane. The program a cane runs is `Firmware/rp2350/`. The CircuitPython bring-up image, if you need it, is `Firmware/archive/circuitpython/`.

`capture_code.py` is a v6 recorder from the earlier 16-LED board. It is not a drop-in for the cane. `make_capture_html.py` reads a serial log from that recorder and writes `capture/capture.csv` and `capture/view.html`. The files already in `capture/` are the 27 second recording from 14 Oct 2026.
