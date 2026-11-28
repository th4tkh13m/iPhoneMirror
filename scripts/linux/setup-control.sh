#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
#
# Installs the Python packages the control bridge needs into a private
# environment under the user's data directory. Needs uv (https://docs.astral.sh/uv/).
set -eu

here=$(cd -- "$(dirname -- "$0")" && pwd)
venv=${XDG_DATA_HOME:-$HOME/.local/share}/iphonemirror/venv

command -v uv >/dev/null || { echo "uv is required" >&2; exit 1; }
# Python 3.13 is what the pinned packages are maintained against.
[ -x "$venv/bin/python" ] || uv venv --python 3.13 "$venv"
uv pip install --python "$venv/bin/python" -r "$here/../../tools/bridge/requirements.txt"
echo "Control helper environment ready: $venv"
