#!/usr/bin/env bash
# Run explicitly from the user's Terminal when the agent's LAN access fails.
set -euo pipefail
cd "$(dirname "$0")/.."
IDF_PY_ENV=$HOME/.espressif/python_env/idf6.2_py3.14_env/bin
if [ -d "$IDF_PY_ENV" ]; then DEFAULT_PYTHON=$IDF_PY_ENV/python; else DEFAULT_PYTHON=python3; fi
PYTHON="${PORT_TEST_PYTHON:-$DEFAULT_PYTHON}"
exec "$PYTHON" -u tools/device_regression.py "$@"
