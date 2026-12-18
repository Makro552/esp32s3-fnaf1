"""Read ESP32-S3 serial log output for a fixed duration (no blocking monitor)."""
import sys
import time
import serial

def main():
    port = sys.argv[1] if len(sys.argv) > 1 else "COM3"
    seconds = float(sys.argv[2]) if len(sys.argv) > 2 else 6.0
    baud = int(sys.argv[3]) if len(sys.argv) > 3 else 115200

    with serial.Serial(port, baud, timeout=0.2) as ser:
        deadline = time.time() + seconds
        while time.time() < deadline:
            line = ser.readline()
            if line:
                print(line.decode("utf-8", errors="replace"), end="")

if __name__ == "__main__":
    main()
