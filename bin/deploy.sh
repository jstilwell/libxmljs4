#!/usr/bin/env bash
set -euo pipefail

# Manual npm publish. Releases go through a pull request, since main accepts
# nothing else, and then a tag. The tag starts the builds workflow, which
# builds prebuilds for every platform, attaches them to the GitHub Release
# and, once npm trusted publishing is enabled, publishes with provenance.
#
#   ./bin/deploy.sh publish
#     Manual fallback for when CI publishing is not enabled. Run it from a
#     clean checkout of the release tag after the workflow's deploy job has
#     finished. It downloads that tag's prebuilds from the GitHub Release
#     and publishes only if every platform plus the musl build is present.
#
# Publishing from prebuilds/ as built locally ships this machine's platform
# only; v1.0.0 and v1.2.0 went out darwin-arm64-only that way.

REPO="jstilwell/libxmljs4"
WORKFLOW_URL="https://github.com/$REPO/actions/workflows/builds.yml"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

usage() {
  echo "Usage: ./bin/deploy.sh publish"
  exit 1
}

require_clean_tree() {
  if [[ -n "$(git status --porcelain)" ]]; then
    echo "Error: working tree is not clean. Commit or stash changes first."
    exit 1
  fi
}

publish_from_release() {
  require_clean_tree

  local version tag asset
  version="$(node -p "require('./package.json').version")"
  tag="v$version"
  asset="libxmljs4-prebuilds-$tag.tar.gz"

  echo "Prefer the tag-driven CI publish (the publish job in $WORKFLOW_URL)."
  echo "This publishes $tag from this machine instead."
  echo ""

  if ! git rev-parse -q --verify "refs/tags/$tag" >/dev/null; then
    echo "Error: tag $tag does not exist. Tag the merged release commit first."
    exit 1
  fi
  if [[ "$(git rev-parse HEAD)" != "$(git rev-parse "$tag^{commit}")" ]]; then
    echo "Error: HEAD is not $tag. Run: git checkout $tag"
    exit 1
  fi

  if [[ -n "$(npm view "libxmljs4@$version" version 2>/dev/null)" ]]; then
    echo "libxmljs4@$version is already on npm (the CI publish job may have"
    echo "published it). Nothing to do."
    exit 0
  fi

  if ! command -v gh >/dev/null 2>&1; then
    echo "Error: the GitHub CLI (gh) is needed to download $asset."
    exit 1
  fi

  # Start from an empty prebuilds/ so nothing stale from an earlier build or
  # release ends up in the package, then fill it from this tag's release.
  # Global, not local: the EXIT trap runs after this function returns.
  DOWNLOAD_DIR="$(mktemp -d)"
  trap 'rm -rf "$DOWNLOAD_DIR"' EXIT
  echo "Downloading $asset from the $tag GitHub Release..."
  gh release download "$tag" --repo "$REPO" --pattern "$asset" --dir "$DOWNLOAD_DIR"
  rm -rf prebuilds
  mkdir prebuilds
  tar -xzf "$DOWNLOAD_DIR/$asset" -C prebuilds
  find prebuilds -type f

  if ! bash "$SCRIPT_DIR/check-prebuilds.sh" prebuilds; then
    echo "Error: prebuilds/ is missing a platform. Not publishing."
    exit 1
  fi

  echo "Building TypeScript..."
  pnpm run build:ts

  echo "Publishing $tag to npm..."
  npm publish --access public

  echo ""
  echo "Published libxmljs4@$version: https://www.npmjs.com/package/libxmljs4"
}

case "${1:-}" in
  publish) publish_from_release ;;
  *) usage ;;
esac
