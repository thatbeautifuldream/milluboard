#!/bin/sh
# Regenerate the self-hosted UI SDK assets when changing components or versions.
set -eu
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
version=0.1.0-beta.26
npm install --prefix "$work" --no-audit --no-fund --ignore-scripts \
  "@ui-sdk/core@$version" "@ui-sdk/web@$version" esbuild@0.25.12
cat > "$work/dashboard.js" <<'JS'
import "@ui-sdk/core/layer.css";
import "@ui-sdk/web/button";
import "@ui-sdk/web/input";
import "@ui-sdk/web/segmented-control";
import "@ui-sdk/web/switch";
JS
"$work/node_modules/.bin/esbuild" "$work/dashboard.js" --bundle --minify --outdir="$work/dist"
mkdir -p data/ui
for ext in js css; do
  gzip -nc "$work/dist/dashboard.$ext" > "data/ui/dashboard.$ext.gz"
done
cp "$work/node_modules/@ui-sdk/web/LICENSE" data/ui/LICENSE
