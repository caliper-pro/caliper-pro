"""Native-friendly Caliper-Pro Python plugin example.

The Win32 host understands the small stdout protocol:
  action=<menu title> during --caliper-load
  status=<message> or navigate=<address> during --caliper-action
"""

import argparse
import os


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--caliper-load", action="store_true")
    parser.add_argument("--caliper-action")
    parser.add_argument("--binary", default="")
    parser.add_argument("--address", default="0x0")
    args = parser.parse_args()

    if args.caliper_load:
        print("action=Binary Summary")
        return

    if args.caliper_action == "Binary Summary":
        if not args.binary:
            print("status=No binary is loaded.")
            return
        try:
            size = os.path.getsize(args.binary)
            print(f"status={os.path.basename(args.binary)} | {size:,} bytes | current {args.address}")
        except OSError as exc:
            print(f"status=Could not read binary: {exc}")


if __name__ == "__main__":
    main()
