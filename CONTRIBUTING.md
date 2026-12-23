# Contributing to AsciiDrop

Bug reports, documentation fixes, and code changes are welcome. For a larger change, such as supporting a new board or keyboard layout, open an issue first so we can discuss the scope.

## Find your way around

| Directory | What lives there |
| --- | --- |
| [`swift-client/`](swift-client/) | Native macOS app |
| [`sender/`](sender/) | Python sender |
| [`firmware/`](firmware/) | Firmware for the Waveshare ESP32-S3-GEEK stick |

Follow the [README](README.md) to set up the part you want to work on. Documentation fixes and protocol tests are good places to start if you don’t have a stick.

## Report a bug

- Say which sender you used, your macOS version, and the firmware version or commit if you know it.
- For typing problems, include the destination OS and keyboard layout.
- Give the shortest steps that show the problem, what you expected, what happened, and the exact error if you saw one.
- Use sample text like `Test42!@#`. Remove passwords, pairing codes, owner tokens, and sensitive clipboard contents from screenshots, logs, and reports.

## Run the checks

Run the checks for the parts you changed. These commands start at the repository root.

| Part | Command |
| --- | --- |
| Python | `.venv/bin/python -m unittest discover -s tests` after [setting up the Python app](README.md#3b-run-the-python-app) |
| Swift | `sh swift-client/build.sh` builds the app and runs the protocol checks |
| Firmware | `idf.py -C firmware build` after [activating ESP-IDF 6.1 and setting the target to `esp32s3`](README.md#2-flash-the-stick-once) |

If you change pairing, reconnecting, typing, Repeat, Stop, or Secure Paste, test the affected behavior on a physical stick when you can. For typing, follow the [pairing and test steps](README.md#4-pair-and-test) and check that `Test42!@#` lands exactly as written on the destination computer. If you only ran software checks, say so in the pull request.

## Open a pull request

- Explain the problem, what you changed, and how you tested it. Link the issue if there is one.
- For protocol changes, keep the [Python](sender/protocol.py), [Swift](swift-client/Sources/AsciiDropMac/Protocol.swift), and [firmware](firmware/main/protocol.h) definitions in sync. Say whether older senders or firmware still work and whether users need to update both sides together.

## Report a security issue

Keep suspected issues with pairing, authentication, or how AsciiDrop handles secrets out of public issues and pull requests. If the repository’s Security tab offers **Report a vulnerability**, use it to send a private report. Otherwise, ask the maintainer for a private reporting channel and share the details there.
