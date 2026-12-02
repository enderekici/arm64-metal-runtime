#!/usr/bin/env python3
"""Run a verification command with exact stream and exit-status receipts."""

import os
from pathlib import Path
import signal
import subprocess
import sys


def signal_group(process, signum):
    try:
        os.killpg(process.pid, signum)
    except ProcessLookupError:
        pass


def stop_process(process):
    signal_group(process, signal.SIGTERM)
    try:
        process.wait(timeout=1)
    except subprocess.TimeoutExpired:
        pass
    signal_group(process, signal.SIGKILL)
    process.wait()


def interrupted(signum, _frame):
    raise SystemExit(128 + signum)


def main():
    timeout = int(sys.argv[1])
    receipt = sys.argv[2]
    command = sys.argv[3:]
    if timeout <= 0:
        raise SystemExit("Verification timeout must be positive")

    signal.signal(signal.SIGTERM, interrupted)
    signal.signal(signal.SIGHUP, interrupted)
    # Keep the command's streams separate from the runner and preserve
    # ordinary exit codes, including 124.
    with Path(f"{receipt}.stdout").open("wb") as stdout, \
            Path(f"{receipt}.stderr").open("wb") as stderr:
        process = subprocess.Popen(command, stdout=stdout, stderr=stderr,
                                   start_new_session=True)
        try:
            returncode = process.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            stop_process(process)
            Path(f"{receipt}.timed-out").touch()
            Path(f"{receipt}.status").write_text(f"TIMEOUT ({timeout}s)\n")
            print(f"{Path(receipt).name} timed out after {timeout}s", file=sys.stderr)
            return 1
        except (KeyboardInterrupt, SystemExit):
            stop_process(process)
            raise
    status = returncode if returncode >= 0 else 128 - returncode
    Path(f"{receipt}.status").write_text(f"{status}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
