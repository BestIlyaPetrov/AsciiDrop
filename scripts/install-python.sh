#!/bin/sh
set -eu
cd "$(dirname "$0")/.."

if [ ! -d .venv ]; then
    python=${PYTHON:-python3}
    if ! "$python" -c 'import sys, tkinter; sys.exit(sys.version_info < (3, 10))'; then
        echo 'Choose Python 3.10+ with Tkinter. See the Python setup in README.md.' >&2
        exit 1
    fi
    "$python" -m venv .venv
fi

if ! .venv/bin/python -c 'import sys, tkinter; sys.exit(sys.prefix == sys.base_prefix or sys.version_info < (3, 10))'; then
    echo 'Check .venv. Move it aside and rerun with Python 3.10+ and Tkinter.' >&2
    exit 1
fi
.venv/bin/python -m pip install -r sender/requirements.txt
.venv/bin/python -m unittest discover -s tests
printf 'Launch from the repository root with .venv/bin/python sender/sender.py\n'
