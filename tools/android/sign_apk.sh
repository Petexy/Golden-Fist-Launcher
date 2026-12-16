#!/bin/bash
# Signs an APK with a key of one's own, an existing keystore: the app's own key, with which every release and
# hand-over is signed, so that each installs over the one before (Android keeps an app only with the same
# certificate). The signature schemes apksigner picks for the app's lowest Android (13: v3), as tools/android/
# apk.sh's; no v1 (never read there). An APK that is signed already (apk.sh's, with its debug key) is signed anew:
# apksigner replaces the signature. Then it is checked: the signature (v2 or v3, no v1), one signer, its
# certificate's SHA-256 when one is given, and the alignment (zipalign -P 16: libraries on 16 KB pages).
#
# usage: tools/android/sign_apk.sh IN OUT [CERT_SHA256]
#   IN           the APK (signed or not; zipaligned with -P 16 as tools/android/apk.sh makes it)
#   OUT          the signed APK (another file than IN)
#   CERT_SHA256  the certificate's SHA-256 (64 hex digits) the key must have: another key's is an error, and OUT is
#                removed (a release must install over the app players have)
# Environment, all three: APK_KEYSTORE (the keystore file, PKCS12 or JKS), APK_KEYSTORE_PASS_FILE (a file whose first
# line is the keystore's password; the key's is the same), APK_KEY_ALIAS (the key's alias in the keystore). The
# password is read by apksigner from that file: it is never on a command line, in the environment of a program or
# in what this script prints. ANDROID_HOME (the SDK, with tools/android/apk.sh's build-tools), JAVA_HOME (a JDK, 17
# or newer) or java on PATH.
set -euo pipefail

if [ $# -lt 2 ] || [ $# -gt 3 ] || [ "${1:-}" = --help ]; then
    sed -n '2,/^set -euo/p' "$0" | sed '$d; s/^# \{0,1\}//'
    exit 2
fi
in=$1 out=$2 want=${3:-}
repo=$(cd "$(dirname "$0")/../.." && pwd)
[ -f "$in" ] || { echo "error: no APK $in" >&2; exit 1; }
[ "$(realpath -m "$in")" != "$(realpath -m "$out")" ] || { echo "error: OUT must be another file than IN" >&2; exit 1; }
if [ -n "$want" ]; then
    want=$(tr 'A-F' 'a-f' <<<"$want")
    [[ $want =~ ^[0-9a-f]{64}$ ]] || { echo "error: CERT_SHA256 is 64 hex digits, not '$3'" >&2; exit 1; }
fi
for name in APK_KEYSTORE APK_KEYSTORE_PASS_FILE APK_KEY_ALIAS; do
    [ -n "${!name:-}" ] || { echo "error: set APK_KEYSTORE, APK_KEYSTORE_PASS_FILE and APK_KEY_ALIAS ($name is not)" >&2; exit 1; }
done
[ -f "$APK_KEYSTORE" ] || { echo "error: no keystore $APK_KEYSTORE (APK_KEYSTORE)" >&2; exit 1; }
[ -f "$APK_KEYSTORE_PASS_FILE" ] || { echo "error: no file $APK_KEYSTORE_PASS_FILE (APK_KEYSTORE_PASS_FILE)" >&2; exit 1; }

# (the build-tools tools/android/apk.sh pins)
build_tools_version=$(sed -n 's/^build_tools_version=\([0-9.]*\)$/\1/p' "$repo/tools/android/apk.sh")
tools=${ANDROID_HOME:?set ANDROID_HOME to the Android SDK}/build-tools/$build_tools_version
[ -x "$tools/apksigner" ] && [ -x "$tools/zipalign" ] ||
    { echo "error: no apksigner and zipalign in $tools (SDK build-tools $build_tools_version)" >&2; exit 1; }
[ -n "${JAVA_HOME:-}" ] && export PATH=$JAVA_HOME/bin:$PATH
# (apksigner's JDK warns about its own native code at length: those lines only are left out.)
apksigner() { "$tools/apksigner" "$@" 2> >(grep -v '^WARNING: \|^$' >&2); }

rm -f "$out" "$out.idsig"
# (No --key-pass: the key's password is the keystore's. stdin closed: a wrong password is an error, never a prompt.
# No v4: its .idsig file beside the APK is for adb's incremental installs, not for players.)
if ! apksigner sign --ks "$APK_KEYSTORE" --ks-pass "file:$APK_KEYSTORE_PASS_FILE" --ks-key-alias "$APK_KEY_ALIAS" \
    --v1-signing-enabled false --v4-signing-enabled false --out "$out" "$in" </dev/null; then
    rm -f "$out" "$out.idsig"
    echo "error: apksigner could not sign $in with the key $APK_KEY_ALIAS of $APK_KEYSTORE" >&2
    exit 1
fi
printed=$(apksigner verify --print-certs -v "$out") || { rm -f "$out"; echo "error: $out does not verify" >&2; exit 1; }
fail() { rm -f "$out" "$out.idsig"; echo "error: $*" >&2; exit 1; }
# ("Number of signers: 1", then for each scheme's signer "V3.0 Signer: certificate SHA-256 digest: ...", the same
# certificate in each)
signers=$(sed -n 's/^Number of signers: \([0-9]*\)$/\1/p' <<<"$printed")
[ "$signers" = 1 ] || fail "$out has ${signers:-no} signers, not one"
got=$(sed -n 's/^.*Signer[^:]*: certificate SHA-256 digest: \([0-9a-f]*\)$/\1/p' <<<"$printed" | sort -u)
[[ $got =~ ^[0-9a-f]{64}$ ]] || fail "$out's signer has not one certificate: '$got'"
grep -q '^Verified using v1 scheme (JAR signing): false$' <<<"$printed" || fail "$out has a v1 (JAR) signature"
grep -Eq '^Verified using v(2|3) scheme \(APK Signature Scheme v(2|3)\): true$' <<<"$printed" ||
    fail "$out has neither a v2 nor a v3 signature"
if [ -n "$want" ] && [ "$got" != "$want" ]; then
    fail "the key $APK_KEY_ALIAS of $APK_KEYSTORE is not the app's: its certificate's SHA-256 is $got, not $want"
fi
"$tools/zipalign" -c -P 16 4 "$out" || fail "$out is not aligned (zipalign -P 16 4: tools/android/apk.sh makes it so)"
echo "== $out signed: certificate SHA-256 $got${want:+ (the one asked for)}" >&2
