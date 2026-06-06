#!/usr/bin/env bash

set -euo pipefail

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
source_dir="$(cd -- "$script_dir/.." && pwd)"
build_dir="${1:-build}"
config="${2:-Release}"

if [[ "$build_dir" != /* ]]; then
    build_dir="$source_dir/$build_dir"
fi

cmake -S "$source_dir" -B "$build_dir" -DCMAKE_BUILD_TYPE="$config"
cmake --build "$build_dir" --config "$config" --parallel

app="$build_dir/Transsampler_artefacts/$config/Standalone/Transsampler.app"
if [[ ! -d "$app" ]]; then
    echo "Standalone app was not found at: $app" >&2
    exit 1
fi

pkill -x Transsampler 2>/dev/null || true
open -n "$app"
