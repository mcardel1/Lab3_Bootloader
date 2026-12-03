import argparse
import sys
import time
from pathlib import Path

import serial


PORT = "COM3"
DEFAULT_IMAGE = (
    Path(__file__).resolve().parent.parent
    / "Lab3_Application"
    / "build"
    / "Debug"
    / "Lab3_Application.bin"
)
SYNC = b"\xa5\xa5\xa5\xa5"
ACK = b"\xac\x4b"
BLOCK_SIZE = 8
MAX_IMAGE_SIZE = 0xF0000


def wait_for_port(port, timeout):
    deadline = time.monotonic() + timeout
    while True:
        try:
            return serial.Serial(port=port, baudrate=115200, timeout=0.1, write_timeout=5)
        except serial.SerialException as exc:
            if time.monotonic() >= deadline:
                raise TimeoutError(f"Could not open {port}: {exc}") from exc
            time.sleep(0.05)


def send_bytes(connection, data, label):
    written = connection.write(data)
    if written:
        print(f"TX {label}: {data[:written].hex(' ').upper()}", flush=True)
    if written != len(data):
        raise IOError("Serial write did not send all bytes")


def expect_ack(connection, stage, timeout):
    deadline = time.monotonic() + timeout
    received = bytearray()
    while len(received) < len(ACK) and time.monotonic() < deadline:
        received.extend(connection.read(len(ACK) - len(received)))

    if bytes(received) != ACK:
        raise RuntimeError(
            f"{stage}: expected ACK {ACK.hex()}, received {received.hex() or 'nothing'}"
        )
    print(f"RX ACK ({stage}): {received.hex(' ').upper()}", flush=True)


def send_firmware(connection, image):
    send_bytes(connection, SYNC, "SYNC")
    expect_ack(connection, "SYNC", 2)

    send_bytes(connection, len(image).to_bytes(4, "little"), "SIZE")
    expect_ack(connection, "erase/READY", 120)

    for offset in range(0, len(image), BLOCK_SIZE):
        block = image[offset : offset + BLOCK_SIZE]
        send_bytes(connection, block, f"DATA (offset {offset})")
        expect_ack(connection, f"block at offset {offset}", 5)


def main():
    parser = argparse.ArgumentParser(description="Send application firmware to the USB bootloader.")
    parser.add_argument("--port", default=PORT, help=f"USB CDC port (default: {PORT})")
    parser.add_argument("--image", type=Path, default=DEFAULT_IMAGE, help="Application .bin file")
    args = parser.parse_args()

    try:
        image = args.image.read_bytes()
        if not 0 < len(image) <= MAX_IMAGE_SIZE:
            raise ValueError(f"Firmware size must be 1 to {MAX_IMAGE_SIZE} bytes")

        print(f"Waiting for {args.port}; reset the board now.", flush=True)
        with wait_for_port(args.port, 60) as connection:
            print(f"Sending {len(image)} bytes from {args.image}.", flush=True)
            send_firmware(connection, image)
        print("Firmware transfer acknowledged.")
    except (OSError, ValueError, RuntimeError, serial.SerialException) as exc:
        print(f"Firmware transfer failed: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
