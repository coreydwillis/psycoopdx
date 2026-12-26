"""Verify the Windows UI capture set and PNG dimensions."""
import argparse
from pathlib import Path
import struct

PAGES = ['display', 'graphics', 'controls', 'gameplay', 'fixes', 'launch', 'hosting', 'cut-content']

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("folder", type=Path)
    folder = parser.parse_args().folder
    for page in PAGES:
        for theme in ("light", "dark"):
            path = folder / f"launcher-{page}-{theme}.png"
            data = path.read_bytes()
            if len(data) < 33 or data[:8] != b"\x89PNG\r\n\x1a\n" or data[12:16] != b"IHDR":
                raise SystemExit(f"Invalid PNG: {path}")
            width, height = struct.unpack(">II", data[16:24])
            if width < 700 or height < 500:
                raise SystemExit(f"Unexpected size {width}x{height}: {path}")
    print(f"Verified {len(PAGES) * 2} native UI captures")


if __name__ == "__main__":
    main()
