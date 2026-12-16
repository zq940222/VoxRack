#!/usr/bin/env bash
# Run from website/. Fetch published bits, never a local development build.
set -euo pipefail
export VITE_SITE_ORIGIN=https://voxrack.qzai.org
release_dir=$(mktemp -d)
trap 'rm -rf "$release_dir"' EXIT
fetch_release() {
  gh api repos/zq940222/VoxRack/releases/latest > "$release_dir/release.json"
}

retry() {
  local delay
  for delay in 1 2 4; do
    if "$@"; then return 0; fi
    sleep "$delay"
  done
  "$@"
}

retry fetch_release
tag=$(node -p 'require(process.argv[1]).tag_name' "$release_dir/release.json")
[[ "$tag" =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]] || exit 1
retry gh release download "$tag" --clobber -R zq940222/VoxRack -D "$release_dir" \
  -p VoxRack-macOS.dmg -p VoxRack-Windows-x64.zip -p VoxRack-Setup.exe -p SHA256SUMS.txt
npm run build
node scripts/mirror.mjs "$release_dir" --pages
npm run test:browser
