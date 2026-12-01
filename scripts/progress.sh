#!/bin/sh
# Read-only, offline viewer. Optional path supports reviewing another inventory.
set -eu
script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec python3 "$script_dir/progress.py" "${1:-$script_dir/../docs/progress.json}"
