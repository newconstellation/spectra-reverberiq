#!/usr/bin/env bash
# Builds a macOS installer (.pkg) for SPECTRA VERBERIQ with the AU, VST3 and AAX.
#
#   packaging/build_installer.sh            # build universal Release + package
#   packaging/build_installer.sh --no-build # package what's already built
#
#   SH_BUILD_DIR=build   uses another build folder (default: build-release)
#   SH_AAX=0             leaves the AAX out
#
# Optional signing and notarization, through environment variables:
#   SH_SIGN_APP="Developer ID Application: Your Name (TEAMID)"   signs the plug-ins
#   SH_SIGN_INSTALLER="Developer ID Installer: Your Name (TEAMID)" signs the .pkg
#   SH_NOTARY_PROFILE=<keychain profile>   notarizes and staples the .pkg
#     (create the profile once with: xcrun notarytool store-credentials <name>)
# Without them you get an unsigned test installer: macOS blocks it the first
# time, then System Settings > Privacy & Security > Open Anyway.
#
# The AAX is not PACE-signed: it loads only in Pro Tools Developer. For a
# release, sign it with wraptool before packaging.
set -euo pipefail

cd "$(dirname "$0")/.."
ROOT="$(pwd)"
BUILD_DIR="$ROOT/${SH_BUILD_DIR:-build-release}"
OUT_DIR="$ROOT/dist"
NAME="SPECTRA VERBERIQ"
ID_BASE="com.spectra.verberiq"
AAX="${SH_AAX:-1}"
VERSION="$(sed -nE 's/^project\(SPECTRA_VERBERIQ VERSION ([0-9.]+).*/\1/p' CMakeLists.txt)"
[[ -n "$VERSION" ]] || { echo "no version in CMakeLists.txt"; exit 1; }

if [[ "${1:-}" != "--no-build" ]]; then
    CMAKE="$(command -v cmake || true)"
    [[ -z "$CMAKE" && -x /Applications/CMake.app/Contents/bin/cmake ]] && CMAKE=/Applications/CMake.app/Contents/bin/cmake
    [[ -z "$CMAKE" ]] && { echo "cmake not found (install it or CMake.app)"; exit 1; }
    GEN=(-G "Unix Makefiles")
    command -v ninja >/dev/null && GEN=(-G Ninja)
    TARGETS=(SpectraVerberiq_AU SpectraVerberiq_VST3)
    AAX_OPT=OFF
    [[ "$AAX" == 1 ]] && { TARGETS+=(SpectraVerberiq_AAX); AAX_OPT=ON; }
    # Universal (Apple silicon + Intel), no tests, no copying into your own plug-in folders.
    "$CMAKE" -S . -B "$BUILD_DIR" "${GEN[@]}" -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" \
        -DSH_BUILD_TESTS=OFF -DSH_COPY_PLUGIN=OFF -DSH_BUILD_AAX=$AAX_OPT
    "$CMAKE" --build "$BUILD_DIR" --config Release --parallel "$(sysctl -n hw.ncpu)" --target "${TARGETS[@]}"
fi

ART="$BUILD_DIR/SpectraVerberiq_artefacts/Release"
KINDS=(au vst3)
[[ "$AAX" == 1 ]] && KINDS+=(aax)
bundle_of() {
    case $1 in
        au) echo "AU/$NAME.component" ;;
        vst3) echo "VST3/$NAME.vst3" ;;
        aax) echo "AAX/$NAME.aaxplugin" ;;
    esac
}
location_of() {
    case $1 in
        au) echo "/Library/Audio/Plug-Ins/Components" ;;
        vst3) echo "/Library/Audio/Plug-Ins/VST3" ;;
        aax) echo "/Library/Application Support/Avid/Audio/Plug-Ins" ;;
    esac
}

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$WORK/pkgs" "$WORK/au-scripts" "$OUT_DIR"

# Refresh the Audio Unit cache after installing, so hosts see the new version.
cat > "$WORK/au-scripts/postinstall" <<'EOF'
#!/bin/sh
killall -9 AudioComponentRegistrar >/dev/null 2>&1 || true
exit 0
EOF
chmod +x "$WORK/au-scripts/postinstall"

for kind in "${KINDS[@]}"; do
    src="$ART/$(bundle_of "$kind")"
    [[ -d "$src" ]] || { echo "missing $src"; exit 1; }
    root="$WORK/$kind/root"
    mkdir -p "$root"
    cp -R "$src" "$root/"
    # Drop extended attributes, so the payload has no "._" AppleDouble files.
    xattr -cr "$root"
    bundle="$root/$(basename "$src")"
    archs="$(lipo -archs "$bundle/Contents/MacOS/$NAME")"
    for a in arm64 x86_64; do
        [[ " $archs " == *" $a "* ]] || { echo "$kind is not universal (has: $archs). Build with both architectures."; exit 1; }
    done
    if [[ -n "${SH_SIGN_APP:-}" ]]; then
        codesign --force --deep --options runtime --timestamp --sign "$SH_SIGN_APP" "$bundle"
    else
        codesign --force --deep --sign - "$bundle"   # ad hoc: arm64 will not load without one
    fi
    # Keep the bundles where we put them, even if an older copy sits elsewhere.
    pkgbuild --analyze --root "$root" "$WORK/$kind/components.plist" >/dev/null
    plutil -replace 0.BundleIsRelocatable -bool NO "$WORK/$kind/components.plist"
    extra=()
    [[ $kind == au ]] && extra=(--scripts "$WORK/au-scripts")
    pkgbuild --root "$root" --component-plist "$WORK/$kind/components.plist" \
        --identifier "$ID_BASE.$kind" --version "$VERSION" \
        --install-location "$(location_of "$kind")" ${extra[@]+"${extra[@]}"} \
        "$WORK/pkgs/$kind.pkg"
done

sed -e "s/@VERSION@/$VERSION/g" -e "s/@ID@/$ID_BASE/g" packaging/distribution.xml > "$WORK/distribution.xml"
[[ "$AAX" == 1 ]] || sed -i '' '/<!--aax-->/,/<!--\/aax-->/d' "$WORK/distribution.xml"

PKG="$OUT_DIR/SPECTRA-VERBERIQ-$VERSION-macOS.pkg"
SIGN_ARGS=()
[[ -n "${SH_SIGN_INSTALLER:-}" ]] && SIGN_ARGS=(--sign "$SH_SIGN_INSTALLER" --timestamp)
productbuild --distribution "$WORK/distribution.xml" \
    --package-path "$WORK/pkgs" \
    --resources packaging/resources \
    ${SIGN_ARGS[@]+"${SIGN_ARGS[@]}"} "$PKG"

if [[ -n "${SH_NOTARY_PROFILE:-}" ]]; then
    [[ -n "${SH_SIGN_INSTALLER:-}" ]] || { echo "notarizing needs SH_SIGN_INSTALLER"; exit 1; }
    xcrun notarytool submit "$PKG" --keychain-profile "$SH_NOTARY_PROFILE" --wait
    xcrun stapler staple "$PKG"
fi

echo "Built $PKG"
