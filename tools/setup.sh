#!/usr/bin/env bash
# Install the pinned toolchain into ./.toolchain (nothing outside the repo).
# Runs on the Pi (Linux arm64/armv7) and on the Mac (macOS arm64/x86_64).
#
#   tools/setup.sh            # first time, or after changing a version below
#
set -euo pipefail

CLI_VERSION=1.5.1           # arduino-cli
ADAFRUIT_AVR=1.4.15         # adafruit:avr  (Feather 32u4; uses arduino:avr's core files)
ADAFRUIT_SAMD=1.7.17        # adafruit:samd (Feather M0)
ARDUINO_AVR=1.8.8           # arduino:avr, needed by adafruit:avr

ROOT=$(cd "$(dirname "$0")/.." && pwd)
TC="$ROOT/.toolchain"
mkdir -p "$TC/bin" "$TC/data" "$TC/downloads" "$TC/user"

case "$(uname -s)/$(uname -m)" in
  Linux/aarch64)  ASSET=Linux_ARM64 ;;
  Linux/armv7l)   ASSET=Linux_ARMv7 ;;
  Linux/x86_64)   ASSET=Linux_64bit ;;
  Darwin/arm64)   ASSET=macOS_ARM64 ;;
  Darwin/x86_64)  ASSET=macOS_64bit ;;
  *) echo "unsupported host $(uname -s)/$(uname -m)"; exit 1 ;;
esac

CLI="$TC/bin/arduino-cli"
if ! "$CLI" version 2>/dev/null | grep -q "Version: $CLI_VERSION"; then
  BASE=https://github.com/arduino/arduino-cli/releases/download/v$CLI_VERSION
  TGZ=arduino-cli_${CLI_VERSION}_$ASSET.tar.gz
  echo "== downloading $TGZ"
  curl -fL -o "$TC/downloads/$TGZ" "$BASE/$TGZ"
  if curl -fsL -o "$TC/downloads/checksums.txt" "$BASE/${CLI_VERSION}-checksums.txt" ||
     curl -fsL -o "$TC/downloads/checksums.txt" "$BASE/arduino-cli_${CLI_VERSION}_checksums.txt"; then
    WANT=$(grep " $TGZ\$" "$TC/downloads/checksums.txt" | cut -d' ' -f1)
    GOT=$( (sha256sum "$TC/downloads/$TGZ" 2>/dev/null || shasum -a 256 "$TC/downloads/$TGZ") | cut -d' ' -f1)
    [ -n "$WANT" ] && [ "$WANT" = "$GOT" ] && echo "== sha256 ok" || { echo "sha256 mismatch"; exit 1; }
  else
    echo "== (no checksum file found; skipping verification)"
  fi
  tar -xzf "$TC/downloads/$TGZ" -C "$TC/bin" arduino-cli
fi

cat > "$TC/arduino-cli.yaml" <<YAML
board_manager:
  additional_urls:
    - https://adafruit.github.io/arduino-board-index/package_adafruit_index.json
directories:
  data: $TC/data
  downloads: $TC/downloads
  user: $TC/user
updater:
  enable_notification: false
metrics:
  enabled: false
YAML

A="$CLI --config-file $TC/arduino-cli.yaml"
$A core update-index

install() {   # platform[@version]
  if ! $A core install "$1" 2>&1 | tee "$TC/install.log"; then :; fi
  if grep -qi "error" "$TC/install.log"; then
    echo "== installing $1 failed: $(grep -i error "$TC/install.log" | head -3)"
    if grep -qi "version.*not found" "$TC/install.log"; then
      echo "== versions the board index has (newest last):"
      $A core search "${1%@*}" --all | tail -5
    fi
    exit 1
  fi
}
install "arduino:avr${ARDUINO_AVR:+@$ARDUINO_AVR}"
install "adafruit:avr@$ADAFRUIT_AVR"
install "adafruit:samd@$ADAFRUIT_SAMD"

echo "== installed"
$A version
$A core list | tee "$TC/versions.txt"
