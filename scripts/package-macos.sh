#!/usr/bin/env bash

set -euo pipefail

if [[ "$(uname -s)" != "Darwin" ]]; then
    echo "error: macOS packaging must run on a macOS host" >&2
    exit 1
fi

for command in brew cmake ctest hdiutil otool codesign file; do
    if ! command -v "${command}" >/dev/null 2>&1; then
        echo "error: required command not found: ${command}" >&2
        exit 1
    fi
done

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-${PROJECT_ROOT}/build/macos-package}"
DIST_DIR="${DIST_DIR:-${PROJECT_ROOT}/dist}"

BREW_PREFIX="$(brew --prefix)"
QT_PREFIX="$(brew --prefix qt)"
QT_PLUGIN_DIR="${QT_PREFIX}/share/qt/plugins"
MACDEPLOYQT="${QT_PREFIX}/bin/macdeployqt"

if [[ ! -x "${MACDEPLOYQT}" ]]; then
    echo "error: macdeployqt was not found at ${MACDEPLOYQT}" >&2
    exit 1
fi

if [[ ! -f "${QT_PLUGIN_DIR}/platforms/libqcocoa.dylib" ]]; then
    echo "error: Qt Cocoa platform plugin was not found" >&2
    exit 1
fi

if [[ -n "${PACKAGE_VERSION:-}" ]]; then
    VERSION="${PACKAGE_VERSION}"
elif [[ -n "${CI_COMMIT_TAG:-}" ]]; then
    VERSION="${CI_COMMIT_TAG#v}"
else
    PIPELINE_VERSION="${CI_PIPELINE_IID:-0}"
    GIT_VERSION="${CI_COMMIT_SHORT_SHA:-$(git -C "${PROJECT_ROOT}" rev-parse --short HEAD)}"
    VERSION="0.0.${PIPELINE_VERSION}+git${GIT_VERSION}"
fi
VERSION="${VERSION//\//-}"
VERSION="${VERSION// /-}"

if [[ -n "${JOBS:-}" ]]; then
    BUILD_JOBS="${JOBS}"
elif ! BUILD_JOBS="$(sysctl -n hw.logicalcpu 2>/dev/null)"; then
    BUILD_JOBS=2
fi

echo "Configuring inspectrum-mc ${VERSION}"
cmake -S "${PROJECT_ROOT}" -B "${BUILD_DIR}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH="${QT_PREFIX}"

echo "Building with ${BUILD_JOBS} parallel jobs"
cmake --build "${BUILD_DIR}" --parallel "${BUILD_JOBS}"

echo "Running unit tests"
ctest --test-dir "${BUILD_DIR}" --output-on-failure

BUILD_APP="${BUILD_DIR}/src/inspectrum-mc.app"
if [[ ! -d "${BUILD_APP}" ]]; then
    echo "error: expected application bundle was not produced: ${BUILD_APP}" >&2
    exit 1
fi

mkdir -p "${BUILD_DIR}" "${DIST_DIR}"
STAGING_DIR="$(mktemp -d "${BUILD_DIR}/macos-staging.XXXXXX")"
cleanup() {
    rm -rf "${STAGING_DIR}"
}
trap cleanup EXIT

PACKAGE_APP="${STAGING_DIR}/inspectrum-mc.app"
ditto "${BUILD_APP}" "${PACKAGE_APP}"
mkdir -p "${PACKAGE_APP}/Contents/PlugIns/platforms"
cp "${QT_PLUGIN_DIR}/platforms/libqcocoa.dylib" \
    "${PACKAGE_APP}/Contents/PlugIns/platforms/"

echo "Bundling Qt, FFTW, liquid-dsp, and transitive libraries"
"${MACDEPLOYQT}" "${PACKAGE_APP}" \
    -always-overwrite \
    -no-plugins \
    -libpath="${BREW_PREFIX}/lib" \
    -executable="${PACKAGE_APP}/Contents/PlugIns/platforms/libqcocoa.dylib"

# macdeployqt ad-hoc signs deployed files. Re-sign the complete bundle so its
# final nested-code seals are consistent after every copied dependency.
CODESIGN_IDENTITY="${CODESIGN_IDENTITY:--}"
codesign --force --deep --sign "${CODESIGN_IDENTITY}" "${PACKAGE_APP}"
codesign --verify --deep --strict --verbose=2 "${PACKAGE_APP}"

echo "Checking that the bundle has no runner-local library dependencies"
DEPENDENCY_FAILURE=0
while IFS= read -r -d '' BUNDLE_FILE; do
    if ! file "${BUNDLE_FILE}" | grep -q 'Mach-O'; then
        continue
    fi

    while IFS= read -r DEPENDENCY; do
        case "${DEPENDENCY}" in
            @*|/System/*|/usr/lib/*)
                ;;
            *)
                echo "error: ${BUNDLE_FILE} depends on ${DEPENDENCY}" >&2
                DEPENDENCY_FAILURE=1
                ;;
        esac
    done < <(
        otool -l "${BUNDLE_FILE}" |
            awk '/cmd LC_(LOAD|LOAD_WEAK|REEXPORT|LOAD_UPWARD)_DYLIB/ { getline; getline; print $2 }'
    )
done < <(find "${PACKAGE_APP}" -type f -print0)

if [[ "${DEPENDENCY_FAILURE}" -ne 0 ]]; then
    exit 1
fi

ln -s /Applications "${STAGING_DIR}/Applications"

ARCH="$(uname -m)"
DMG_NAME="inspectrum-mc-${VERSION}-macos-${ARCH}.dmg"
DMG_PATH="${DIST_DIR}/${DMG_NAME}"

echo "Creating ${DMG_PATH}"
hdiutil create \
    -volname "inspectrum-mc" \
    -srcfolder "${STAGING_DIR}" \
    -ov \
    -format UDZO \
    "${DMG_PATH}"
hdiutil verify "${DMG_PATH}"

(
    cd "${DIST_DIR}"
    shasum -a 256 "${DMG_NAME}" > SHA256SUMS
)

echo "Created ${DMG_PATH}"
echo "SHA-256: $(cat "${DIST_DIR}/SHA256SUMS")"
