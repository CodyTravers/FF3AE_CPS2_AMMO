#!/usr/bin/env bash
# Export the built image as one file for `docker load`: dist/ff3ae-builder.tar.gz (docker-archive, gzip), with its
# SHA-256 and size printed (for the README and the release notes). dist/ is not tracked.
# usage: make_dist.sh [image (default ff3ae-builder; podman: e.g. localhost/ff3ae-builder:<commit>)]   (ENGINE: podman or docker; default the first found)
set -euo pipefail
B=$(cd "$(dirname "$0")" && pwd)
I=${1:-ff3ae-builder}
E=${ENGINE:-$(command -v podman || command -v docker)}
mkdir -p "$B/dist"; F=$B/dist/ff3ae-builder.tar.gz
case "$(basename "$E")" in
  podman) "$E" tag "$I" docker.io/library/ff3ae-builder:latest    # docker load then names it ff3ae-builder:latest
          "$E" save --format docker-archive docker.io/library/ff3ae-builder:latest | gzip -n -9 > "$F" ;;
  *) "$E" save "$I" | gzip -n -9 > "$F" ;;
esac
echo "$(sha256sum "$F" | cut -d' ' -f1)  $(stat -c %s "$F") bytes  dist/ff3ae-builder.tar.gz"
