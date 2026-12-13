#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Pack skills/ as flow-rabbitears, a package of skills for Flow's assistant
# (Flow, the terminal: arcanii/Flow-Terminal), which flowapp installs and
# Flow lists under Settings > Skills as flow-rabbitears:rabbitears, off until
# it's turned on. It's made with Flow's own tools, from a checkout of Flow
# beside this repository, as Flow's other packages of skills are
# (flow-skills, flow-filmcraft): examples/skill_package.rs packs it and reads
# it back as Flow does, the tarball is unpacked and checked, signed with
# Flow's update key, and its entry written into flowapp's catalog (apps.json)
# by examples/app_catalog.rs.
#
#   scripts/skills-package.sh [options]
#
# The skill itself is skills/rabbitears/SKILL.md, which stays in step with
# common/mcp/McpTools.cpp. skills/ holds skills alone: anything else there
# (a README) would be packed and read as a skill, and refused.
#
# Options:
#   --flow <dir>        a checkout of Flow, for its tools (default ../Flow-Terminal
#                       beside this repository, or $FLOW_TERMINAL)
#   --version <ver>     the package's version (default $VERSION below; it goes
#                       up with each change to skills/ that's published)
#   --unsigned          stop once the tarball is made and checked: nothing signed
#                       with Flow's key, no catalog written
#   --catalog <file>    the catalog to write into (default build-skills/apps.json,
#                       begun from the one published in Flow-releases)
#
# Environment: SIGN_UPDATE, Sparkle's sign_update (else the one Flow's
# macos/scripts/release.sh fetched into its target/sparkle-*), which signs
# with the Keychain's Flow key; so it's signed on the Mac.
#
# Then, as it prints: the tarball and its .sig go on a release
# flow-rabbitears-v<version> in arcanii/Flow-releases (--latest=false), and
# the catalog to that repo's main as apps.json. Publish only when asked:
# flowapp update reads it from there, and every Flow then offers it.

set -euo pipefail

VERSION="0.1.0"
APP=flow-rabbitears
# The assistant's MCP servers were finished in Flow 0.1.43; an older Flow's
# flowapp holds the package back.
NEEDS_FLOW=0.1.43
RELEASES="arcanii/Flow-releases"
CATALOG_URL="https://raw.githubusercontent.com/$RELEASES/main/apps.json"
SUMMARY="Skills for Flow's assistant to drive RabbitEars, the IPTV player, on the Mac and Windows through its MCP server: finding and playing channels, the TV guide, split screen and picture-in-picture, and recordings"
die() { echo "error: $*" >&2; exit 1; }

repo="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
flow="${FLOW_TERMINAL:-$repo/../Flow-Terminal}"
version="$VERSION"; catalog=""; unsigned=""
while [[ $# -gt 0 ]]; do
  case "$1" in
    --flow) flow="${2:-}"; shift 2 ;;
    --version) version="${2:-}"; shift 2 ;;
    --unsigned) unsigned=1; shift ;;
    --catalog) catalog="${2:-}"; shift 2 ;;
    *) die "unknown option $1 (see the top of $0)" ;;
  esac
done
[[ -n "$version" ]] || die "--version needs a value"
[[ -f "$flow/examples/skill_package.rs" ]] || die "no checkout of Flow at $flow (pass --flow)"
flow="$(CDPATH= cd -- "$flow" && pwd)"

out="$repo/build-skills"
mkdir -p "$out"
[[ -n "$catalog" ]] || catalog="$out/apps.json"
echo "$APP $version, from $repo/skills"

# Packed and read back as Flow reads a package: a skill that wouldn't read
# (no front matter with a name and a description) stops it here.
cargo run --quiet --locked --manifest-path "$flow/Cargo.toml" --example skill_package -- \
  --version "$version" --name "$APP" --from "$repo/skills" --out "$out"
file="$APP-$version.tar.gz"
tarball="$out/$file"
[[ -f "$tarball" ]] || die "skill_package made no $tarball"

# Unpacked as flowapp unpacks it, and checked, before anyone signs it.
tried="$(mktemp -d "${TMPDIR:-/tmp}/$APP.XXXXXX")"
trap 'rm -rf "$tried"' EXIT
/usr/bin/tar -xzf "$tarball" -C "$tried"
python3 -I - "$tried/skills.json" "$APP" "$version" <<'PY' || die "skills.json doesn't name $APP $version"
import json, sys
m = json.load(open(sys.argv[1]))
sys.exit(0 if (m.get("package"), m.get("version")) == (sys.argv[2], sys.argv[3]) else 1)
PY
diff -r "$repo/skills" "$tried/skills" >/dev/null || die "the packed skills/ differs from $repo/skills"
echo "  skills.json names $APP $version, and skills/ is as written here"
owners="$(/usr/bin/tar -tvzf "$tarball" | awk '{print $3, $4}' | sort -u)"
[[ "$owners" = "0 0" || "$owners" = "root wheel" ]] || echo "warning: entries owned by: $owners" >&2

if [[ -n "$unsigned" ]]; then
  echo
  echo "Made $tarball ($(du -h "$tarball" | cut -f1 | tr -d ' ')), unsigned: nothing more done."
  /usr/bin/tar -tzf "$tarball" | sed 's|^\./||' | grep -v '^$' | sort | sed 's/^/  /'
  exit 0
fi

# Signed with Flow's key, as every download in flowapp's catalog is.
tool="${SIGN_UPDATE:-}"
if [[ -z "$tool" ]]; then
  for c in "$flow"/target/sparkle-*/bin/sign_update; do [[ -x "$c" ]] && { tool="$c"; break; }; done
fi
[[ -n "$tool" ]] || die "sign_update not found. Run Flow's macos/scripts/release.sh once (it fetches Sparkle), or set SIGN_UPDATE."
signed="$("$tool" --account Flow "$tarball")"
sig="$(printf '%s\n' "$signed" | sed -n 's/.*sparkle:edSignature="\([^"]*\)".*/\1/p')"
[[ -n "$sig" ]] || die "could not read the signature from sign_update: $signed"

# Its entry, into the catalog, begun from the published one: a catalog
# begun empty would drop every other app when it's published.
if [[ ! -f "$catalog" ]]; then
  curl -fsSL "$CATALOG_URL" -o "$catalog" || { rm -f "$catalog"; die "couldn't read the published catalog ($CATALOG_URL); pass --catalog with a copy of it"; }
fi
url="https://github.com/$RELEASES/releases/download/$APP-v$version/$file"
cargo run --quiet --locked --manifest-path "$flow/Cargo.toml" --example app_catalog -- --catalog "$catalog" --skills \
  --app "$APP" --version "$version" --summary "$SUMMARY" --platform any --url "$url" \
  --file "$tarball" --signature "$sig" --flow "$NEEDS_FLOW"

echo
echo "Made $tarball ($(du -h "$tarball" | cut -f1 | tr -d ' ')) and $tarball.sig."
echo "Next, when asked to publish:"
echo "  1. gh release create $APP-v$version --repo $RELEASES --title \"$APP $version\" --latest=false \\"
echo "        --notes \"…\" $tarball $tarball.sig"
echo "  2. Commit $catalog as apps.json on main in $RELEASES."
