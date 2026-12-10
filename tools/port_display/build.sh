#!/usr/bin/env bash
# Build "PORT Display.app", the macOS stand-in for the DISPLAY driver, into
# build-mac/. With --install, replace ~/Applications/PORT Display.app and start
# it (macOS then asks once for Screen Recording, and for Accessibility on the
# first touch).
# Needs Homebrew libusb (linked statically, so the app runs without it).
#
# macOS keeps those permissions for a signing certificate, not for an ad-hoc
# signature, which changes with every build. So the app is signed with a
# self-signed certificate made on first use in a keychain of its own
# ($SIGN_DIR); the login keychain is not touched, and the private keychain is in
# the search list only while codesign runs.
set -euo pipefail
cd "$(dirname "$0")"
OUT=${OUT:-../../build-mac}
APP="$OUT/PORT Display.app"
SIGN_DIR=${SIGN_DIR:-"$HOME/Library/Application Support/esp-mosaico/port-display-signing"}
KC="$SIGN_DIR/signing.keychain-db"
USB=$(brew --prefix libusb 2>/dev/null || echo /opt/homebrew)
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS"
clang -fobjc-arc -O2 -Wall -Werror -mmacosx-version-min=11.0 -I"$USB/include/libusb-1.0" PortDisplay.m \
    "$USB/lib/libusb-1.0.a" -framework Cocoa -framework IOSurface -framework IOKit -framework Security \
    -framework ApplicationServices -Wl,-w -o "$APP/Contents/MacOS/PORT Display"
cp Info.plist "$APP/Contents/Info.plist"

make_identity() {
    local tmp
    tmp=$(mktemp -d)
    mkdir -p "$SIGN_DIR"
    chmod 700 "$SIGN_DIR"
    openssl rand -hex 16 > "$SIGN_DIR/password"
    chmod 600 "$SIGN_DIR/password"
    local pw
    pw=$(cat "$SIGN_DIR/password")
    printf '%s\n' '[req]' 'distinguished_name = dn' 'x509_extensions = ext' 'prompt = no' \
        '[dn]' 'CN = PORT Display Local Signing' \
        '[ext]' 'basicConstraints = critical,CA:false' 'keyUsage = critical,digitalSignature' \
        'extendedKeyUsage = critical,codeSigning' > "$tmp/cert.cnf"
    openssl req -x509 -newkey rsa:2048 -nodes -keyout "$tmp/key.pem" -out "$tmp/cert.pem" -days 7300 \
        -config "$tmp/cert.cnf" 2>/dev/null
    openssl pkcs12 -export -legacy -inkey "$tmp/key.pem" -in "$tmp/cert.pem" -out "$tmp/id.p12" \
        -passout "pass:$pw" 2>/dev/null
    rm -f "$KC"
    security create-keychain -p "$pw" "$KC"
    security set-keychain-settings "$KC"
    security import "$tmp/id.p12" -k "$KC" -P "$pw" -T /usr/bin/codesign >/dev/null
    security set-key-partition-list -S apple-tool:,apple:,codesign: -s -k "$pw" "$KC" >/dev/null
    rm -rf "$tmp"
}

identity() {
    security find-identity -p codesigning "$KC" 2>/dev/null |
        awk '/"PORT Display Local Signing"/ {print $2; exit}'
}

[[ -f "$KC" && -n $(identity) ]] || make_identity
security unlock-keychain -p "$(cat "$SIGN_DIR/password")" "$KC"
ID=$(identity)
ORIG=()
while IFS= read -r k; do
    k=${k#*\"}
    ORIG+=("${k%\"*}")
done < <(security list-keychains -d user)
restore() { security list-keychains -d user -s "${ORIG[@]}"; }
trap restore EXIT
security list-keychains -d user -s "${ORIG[@]}" "$KC"
codesign --force -s "$ID" "$APP" 2>/dev/null
restore
trap - EXIT
echo "built $APP ($(codesign -dr - "$APP" 2>/dev/null | sed -n 's/.*certificate leaf = H"\(.\{8\}\).*/certificate \1/p'))"

if [[ ${1:-} == --install ]]; then
    osascript -e 'tell application id "com.espressif.mosaico.port-display" to quit' 2>/dev/null || true
    sleep 1
    mkdir -p ~/Applications
    rm -rf ~/Applications/"PORT Display.app"
    cp -R "$APP" ~/Applications/
    open ~/Applications/"PORT Display.app"
    echo "installed ~/Applications/PORT Display.app"
fi
