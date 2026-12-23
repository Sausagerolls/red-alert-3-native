#!/bin/bash
# Checks tools, then builds and installs Red Alert 3 from your own copy of the game. Red Alert 3 Launcher runs this script; it
# works the same from a terminal.
#
# It works on one game at a time: RA3_TITLE=redalert3 (default) or RA3_TITLE=uprising.
#
#   ra3.sh doctor  mac|ios|android     what a build needs, one per line: STATE|id|name|detail|fix (fix: auto, settings or a web address)
#   ra3.sh fix     <id>                install one missing item
#   ra3.sh files                       check your game folder; same format as doctor
#   ra3.sh devices ios|android         connected devices: id|name
#   ra3.sh teams                       Apple teams that can sign on this Mac: id|name
#   ra3.sh build   mac|ios|android
#   ra3.sh install mac <folder>        make a self-contained app with your game files inside
#   ra3.sh install ios|android <device>
#   ra3.sh export  ios <folder>        save the built app as an .ipa, without your game files
#   ra3.sh copy    ios|android <device>   copy your game files to the device; files already there are skipped
#   ra3.sh log     ios|android <device>   print the last log from the device
#
# Settings:
#   RA3_TITLE      redalert3 or uprising
#   RA3_GAME       the folder of that game: the Steam version (Red Alert 3 needs patch 1.12)
#   RA3_DLL        d3dx9_35.dll, when it is not found next to your Steam copy
#   RA3_WORK       folder for builds and tools, about 6 GB   (default: ~/Red Alert 3 Launcher)
#   RA3_TEAM_ID, RA3_BUNDLE_ID    Apple team and app id; each game needs its own id   (ios)
#   RA3_DEVICE     iPhone or iPad to register with Apple      (ios)
#   RA3_ICLOUD_CONTAINER   iCloud.<id>: sync saved games (ios, mac; needs a paid developer account)
#   RA3_FILMS=0    leave the films out: about 4 GB less
#   RA3_RENEWAL=0  do not give Renewal a copy after installing; by default it gets one if it is installed   (ios)
#   RA3_ANDROID_SDK  an Android SDK you already have          (default: one in the work folder)
set -uo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"; SOURCE="$(cd "${HERE}/.." && pwd)"
WORK="${RA3_WORK:-${HOME}/Red Alert 3 Launcher}"; TOOLS="${WORK}/tools"; BUILD="${WORK}/build"; GAME="${RA3_GAME:-}"; GAME="${GAME%/}"
export RA3_TITLE="${RA3_TITLE:-redalert3}"; . "${HERE}/title.sh"; EXE="Data/${PROGRAM}"; NDK="27.2.12479018"
if [[ "${RA3_TITLE}" == uprising ]]; then BUILD="${WORK}/build-uprising"; SKU=RA3EP1_english_1.0.SkuDef; EXE_SUM=aba6a8825a744a78487837d78ad5992962257ce68404f639d600f11deea2580b
else SKU=RA3_english_1.12.SkuDef; EXE_SUM=dc54c54aa40d48bf2605cd5616f01e19fb1b3859b9dbe03dfa6dc28e6921e4b0; fi
DLL_SUM=2198022938156b790e9cfb0f7997494b66a11a1ad49b395be58251d635b66b26
CORES="$(sysctl -n hw.logicalcpu)"; export JOBS="${RA3_JOBS:-$(( CORES * 5 / 8 > 0 ? CORES * 5 / 8 : 1 ))}"

first_dir() { local d; for d in "$@"; do [[ -d "$d" ]] && { echo "$d"; return; }; done; echo "${!#}"; }
has_sdk() { [[ -f "$1/ndk/${NDK}/build/cmake/android.toolchain.cmake" && -x "$1/platform-tools/adb" ]] && ls "$1"/platforms/*/android.jar "$1"/build-tools/*/aapt2 >/dev/null 2>&1; }
find_sdk() { local d; for d in "${RA3_ANDROID_SDK:-}" "${ANDROID_HOME:-}" "${HOME}/Library/Android/sdk" "${TOOLS}/android-sdk"; do [[ -n "$d" ]] && has_sdk "$d" && { echo "$d"; return; }; done; echo "${TOOLS}/android-sdk"; }
java_version() { [[ -x "$1/bin/javac" ]] && "$1/bin/javac" -version 2>&1 | awk '{split($2, v, "."); print v[1]}'; }
find_java() { local d v; for d in "${JAVA_HOME:-}" "${TOOLS}"/jdk-*/Contents/Home /opt/homebrew/opt/openjdk@{17,21}/libexec/openjdk.jdk/Contents/Home /Library/Java/JavaVirtualMachines/*/Contents/Home; do [[ -d "$d" ]] || continue; v="$(java_version "$d")"; [[ "${v:-0}" -ge 17 && "${v:-0}" -le 25 ]] && { echo "$d"; return; }; done; }
SDK="$(find_sdk)"; ADB="${SDK}/platform-tools/adb"
[[ -x "${TOOLS}/cargo/bin/cargo" ]] && export CARGO_HOME="${TOOLS}/cargo" RUSTUP_HOME="${TOOLS}/rustup"
export PATH="${TOOLS}/cargo/bin:${HOME}/.cargo/bin:/opt/homebrew/bin:/usr/local/bin:${PATH}" COPYFILE_DISABLE=1

die() { echo "ERROR: $*" >&2; exit 1; }
step() { echo "==> $*"; }
sum() { shasum -a 256 "$1" 2>/dev/null | cut -d' ' -f1; }

# --- your game files ---------------------------------------------------------
report() { # id, name, detail when present, fix, then the test command
    local id="$1" name="$2" detail="$3" fix="$4"; shift 4
    if "$@" >/dev/null 2>&1; then echo "OK|${id}|${name}|${detail}|"; else echo "MISSING|${id}|${name}|Not found|${fix}"; fi
}
# Steam keeps Microsoft's DirectX files, with d3dx9_35.dll among them, in its main library: next to the game, or in a CrossOver bottle.
find_cab() {
    local d; for d in "${GAME}/../Steamworks Shared/_CommonRedist/DirectX" "${GAME}/_CommonRedist/DirectX" "${GAME}/DirectX" "${HOME}/Library/Application Support/CrossOver/Bottles"/*/drive_c/Program\ Files*/Steam/steamapps/common/Steamworks\ Shared/_CommonRedist/DirectX; do
        [[ -d "$d" ]] && find "$d" -iname '*d3dx9_35_x86.cab' ! -name '._*' 2>/dev/null; done | head -1
}
find_dll() { # prints the path of the right d3dx9_35.dll, taking it out of the DirectX package if needed
    local d kept="${BUILD}/redist/d3dx9_35.dll" cab
    for d in "${RA3_DLL:-}" "${kept}" "${GAME}/d3dx9_35.dll" "${GAME}/Data/d3dx9_35.dll"; do [[ -f "$d" && "$(sum "$d")" == "${DLL_SUM}" ]] && { echo "$d"; return; }; done
    cab="$(find_cab)"; [[ -n "${cab}" ]] || return 1
    mkdir -p "${BUILD}/redist" && bsdtar -xf "${cab}" -C "${BUILD}/redist" d3dx9_35.dll 2>/dev/null; [[ "$(sum "${kept}")" == "${DLL_SUM}" ]] && echo "${kept}"
}
files() {
    if [[ ! -f "${GAME}/${EXE}" ]]; then echo "MISSING|game|${NAME}, ${PATCH}|Not found|"
    elif [[ "$(sum "${GAME}/${EXE}")" != "${EXE_SUM}" ]]; then echo "MISSING|game|${NAME}, ${PATCH}|Not the Steam version|"
    else echo "OK|game|${NAME}, ${PATCH}|Steam version|"; fi
    if [[ -f "${GAME}/Data/StaticStream.big" && -f "${GAME}/Data/EnglishAudio.big" && -f "${GAME}/${SKU}" ]]; then echo "OK|data|Game data|English|"; else echo "MISSING|data|Game data|Not found|"; fi
    report dll "d3dx9_35.dll" "From your DirectX files" auto find_dll
}
need_game() { [[ -n "${GAME}" ]] || die "Choose your game folder first"; local bad; bad="$(files | awk -F'|' '$1 == "MISSING" {printf "%s%s (%s)", s, $3, $4; s = ", "}')"; [[ -z "${bad}" ]] || die "Your game folder is not complete: ${bad}"; }
# What a device needs, as paths inside the game folder: no Windows programs, no level editor, no other patches' programs. Missions do read WBData.big, despite its name.
game_list() {
    ( cd "${GAME}" && ls | grep -iE "^${SKU%%_*}_.*\\.skudef\$"
      find Data -type f ! -name '._*' ! -name .DS_Store ! -iname '*.exe' ! -iname '*.dll' ! -iname 'worldbuilder*' ! -iname 'ra3*_wb*' ! -iname 'WBStatic.big' ! -iname 'WBTerrain.big' ! -iname 'WBStringHashes.big' \( ! -iname '*.game' -o -iname "${PROGRAM}" \) ) | { if [[ "${RA3_FILMS:-1}" == 0 ]]; then grep -viE '^data/movies/'; else cat; fi; }
}

# --- doctor and fix ----------------------------------------------------------
have_signing() { [[ -n "${RA3_TEAM_ID:-}" && -n "${RA3_BUNDLE_ID:-}" ]]; }
have_cargo() { cargo --version; }
doctor() {
    if [[ "$1" == ios ]]; then
        report xcode "Xcode with the iOS SDK" "$(xcodebuild -version 2>/dev/null | head -1)" "https://apps.apple.com/app/xcode/id497799835" xcrun --sdk iphoneos --show-sdk-path
    else report clt "Apple command line tools" "Installed" auto xcrun --find clang; fi
    report rust "Rust" "$(cargo --version 2>/dev/null | awk '{print $2}')" auto have_cargo
    case "$1" in
        ios) report team "Apple team and app ID" "${RA3_TEAM_ID:-}" settings have_signing ;;
        android) report java "Java (JDK 17 or later)" "Version $(java_version "$(find_java)")" auto test -n "$(find_java)"
            report android-sdk "Android SDK and NDK" "${SDK}" auto has_sdk "${SDK}" ;;
    esac
}
fetch() { curl -fsSL --retry 3 -o "$2" "$1" || die "Download failed: $1"; }
fix() {
    mkdir -p "${TOOLS}/dl" || die "Cannot write to ${WORK}"
    case "$1" in
        clt) xcode-select --install; echo "NOTE: Finish the installer window that opened, then press Check Again." ;;
        dll) step "Downloading DirectX (June 2010) from Microsoft, 96 MB"; mkdir -p "${BUILD}/redist"; fetch https://download.microsoft.com/download/8/4/A/84A35BF1-DAFE-4AE8-82AF-AD2AE20B6B14/directx_Jun2010_redist.exe "${TOOLS}/dl/directx.exe"
            bsdtar -xf "${TOOLS}/dl/directx.exe" -C "${TOOLS}/dl" '*d3dx9_35_x86.cab' && bsdtar -xf "${TOOLS}"/dl/*d3dx9_35_x86.cab -C "${BUILD}/redist" d3dx9_35.dll; rm -f "${TOOLS}"/dl/directx.exe "${TOOLS}"/dl/*d3dx9_35_x86.cab; find_dll >/dev/null || die "d3dx9_35.dll could not be taken out of the download" ;;
        rust) step "Downloading Rust (rustup)"; fetch https://sh.rustup.rs "${TOOLS}/dl/rustup.sh"
            CARGO_HOME="${TOOLS}/cargo" RUSTUP_HOME="${TOOLS}/rustup" RUSTUP_INIT_SKIP_PATH_CHECK=yes sh "${TOOLS}/dl/rustup.sh" -y --no-modify-path --profile minimal || die "Rust could not be installed" ;;
        java) step "Downloading Java 17 (Eclipse Temurin)"; local a; a="$(uname -m)"; [[ "$a" == arm64 ]] && a=aarch64 || a=x64
            fetch "https://api.adoptium.net/v3/binary/latest/17/ga/mac/${a}/jdk/hotspot/normal/eclipse" "${TOOLS}/dl/jdk.tar.gz"; tar -xzf "${TOOLS}/dl/jdk.tar.gz" -C "${TOOLS}" || die "Damaged download"; rm -f "${TOOLS}/dl/jdk.tar.gz"; [[ -n "$(find_java)" ]] || die "Java did not start" ;;
        android-sdk) local java sdk="${TOOLS}/android-sdk" url; java="$(find_java)"; [[ -n "${java}" ]] || die "Install Java first"
            if [[ ! -x "${TOOLS}/cmdline-tools/bin/sdkmanager" ]]; then step "Downloading the Android command line tools (Google)"
                url="$(curl -fsSL https://dl.google.com/android/repository/repository2-3.xml | grep -oE "commandlinetools-mac_$([[ "$(uname -m)" == arm64 ]] && echo arm64 || echo x86_64)-[0-9]+_latest.zip" | tail -1)"; [[ -n "${url}" ]] || die "Google's list of downloads could not be read"
                fetch "https://dl.google.com/android/repository/${url}" "${TOOLS}/dl/android.zip"; unzip -qo "${TOOLS}/dl/android.zip" -d "${TOOLS}" || die "Damaged download"; rm -f "${TOOLS}/dl/android.zip"; fi
            step "Installing the Android SDK and NDK, about 3 GB. This accepts Google's Android SDK licence."
            yes 2>/dev/null | JAVA_HOME="${java}" "${TOOLS}/cmdline-tools/bin/sdkmanager" --sdk_root="${sdk}" platform-tools "platforms;android-35" "build-tools;35.0.0" "ndk;${NDK}" | tr '\r' '\n' | grep -v '^\['; has_sdk "${sdk}" || die "The Android SDK is not complete" ;;
        *) die "'$1' cannot be installed automatically" ;;
    esac
    step "Done"
}

# --- Apple signing -----------------------------------------------------------
teams() {
    local dir pem; dir="$(mktemp -d)"
    security find-certificate -a -c "Apple Development" -p 2>/dev/null | awk -v d="${dir}" '/BEGIN/ {n++} {print > (d "/" n ".pem")}'
    for pem in "${dir}"/*.pem; do
        [[ -f "${pem}" ]] && openssl x509 -in "${pem}" -noout -checkend 0 >/dev/null 2>&1 && openssl x509 -in "${pem}" -noout -subject -nameopt multiline,utf8 2>/dev/null | awk -F' = ' '/organizationalUnitName/ {ou = $2} /organizationName/ {o = $2} END {if (ou) print ou "|" o}'
    done | sort -u; rm -rf "${dir}"
}
# Prints "profile file|certificate" for a profile on this Mac that allows the app id, the device and a certificate in the keychain.
find_profile() {
    local ids; ids="$(security find-identity -v -p codesigning 2>/dev/null | awk '{print $2}')"
    python3 -I - "${RA3_TEAM_ID}" "${RA3_BUNDLE_ID}" "${RA3_DEVICE:-}" "${ids}" "${RA3_ICLOUD_CONTAINER:-}" <<'PY'
import datetime, fnmatch, glob, hashlib, os, plistlib, subprocess, sys
team, app, device, ids, cloud = sys.argv[1:]; best = None
for folder in ("Library/Developer/Xcode/UserData/Provisioning Profiles", "Library/MobileDevice/Provisioning Profiles"):
    for f in glob.glob(os.path.join(os.path.expanduser("~"), folder, "*.mobileprovision")):
        try: p = plistlib.loads(subprocess.run(["security", "cms", "-D", "-i", f], capture_output=True).stdout)
        except Exception: continue
        e = p.get("Entitlements", {}); allowed = e.get("application-identifier", "")
        if team not in p.get("TeamIdentifier", []) or not e.get("get-task-allow") or not fnmatch.fnmatchcase(team + "." + app, allowed): continue
        if cloud and cloud not in e.get("com.apple.developer.ubiquity-container-identifiers", []): continue
        if "iOS" not in p.get("Platform", ["iOS"]) or p["ExpirationDate"] < datetime.datetime.now(datetime.timezone.utc).replace(tzinfo=None) + datetime.timedelta(hours=6): continue
        if device and device not in p.get("ProvisionedDevices", []): continue
        for c in p.get("DeveloperCertificates", []):
            s = hashlib.sha1(c).hexdigest().upper()
            if s in ids.split() and (best is None or ("*" not in allowed, p["ExpirationDate"]) > best[0]): best = (("*" not in allowed, p["ExpirationDate"]), f, s)
if best: print(best[1] + "|" + best[2])
PY
}
# Lets Xcode make a profile by building an empty app with the same id. This registers the app id and the device with the user's Apple account.
make_profile() {
    local dir="${BUILD}/signing" dest="generic/platform=iOS"; [[ -n "${RA3_DEVICE:-}" ]] && dest="id=${RA3_DEVICE}"
    rm -rf "${dir}"; mkdir -p "${dir}/Empty.xcodeproj"; echo 'int main(void) { return 0; }' > "${dir}/main.c"
    # Xcode registers an iCloud container only for entitlements named in the project.
    { echo '<?xml version="1.0" encoding="UTF-8"?><!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd"><plist version="1.0"><dict>'
      [[ -z "${RA3_ICLOUD_CONTAINER:-}" ]] || echo "<key>com.apple.developer.icloud-container-identifiers</key><array><string>${RA3_ICLOUD_CONTAINER}</string></array><key>com.apple.developer.ubiquity-container-identifiers</key><array><string>${RA3_ICLOUD_CONTAINER}</string></array><key>com.apple.developer.icloud-services</key><array><string>CloudDocuments</string></array>"
      echo '</dict></plist>'; } > "${dir}/app.entitlements"
    cat > "${dir}/Empty.xcodeproj/project.pbxproj" <<P
// !\$*UTF8*\$!
{ archiveVersion = 1; classes = {}; objectVersion = 56; rootObject = A0; objects = {
A0 = {isa = PBXProject; buildConfigurationList = A1; compatibilityVersion = "Xcode 14.0"; mainGroup = A2; productRefGroup = A2; projectDirPath = ""; projectRoot = ""; targets = (A3); };
A1 = {isa = XCConfigurationList; buildConfigurations = (A4); defaultConfigurationName = Release; };
A2 = {isa = PBXGroup; children = (A5, A6); sourceTree = "<group>"; };
A3 = {isa = PBXNativeTarget; buildConfigurationList = A7; buildPhases = (A8); buildRules = (); dependencies = (); name = Empty; productName = Empty; productReference = A6; productType = "com.apple.product-type.application"; };
A4 = {isa = XCBuildConfiguration; name = Release; buildSettings = {SDKROOT = iphoneos; }; };
A5 = {isa = PBXFileReference; lastKnownFileType = sourcecode.c.c; path = main.c; sourceTree = "<group>"; };
A6 = {isa = PBXFileReference; explicitFileType = wrapper.application; path = Empty.app; sourceTree = BUILT_PRODUCTS_DIR; };
A7 = {isa = XCConfigurationList; buildConfigurations = (A9); defaultConfigurationName = Release; };
A8 = {isa = PBXSourcesBuildPhase; files = (AA); };
A9 = {isa = XCBuildConfiguration; name = Release; buildSettings = {CODE_SIGN_ENTITLEMENTS = app.entitlements; CODE_SIGN_STYLE = Automatic; DEVELOPMENT_TEAM = "${RA3_TEAM_ID}"; GENERATE_INFOPLIST_FILE = YES; IPHONEOS_DEPLOYMENT_TARGET = 17.0; PRODUCT_BUNDLE_IDENTIFIER = "${RA3_BUNDLE_ID}"; PRODUCT_NAME = Empty; TARGETED_DEVICE_FAMILY = "1,2"; }; };
AA = {isa = PBXBuildFile; fileRef = A5; };
}; }
P
    xcodebuild -project "${dir}/Empty.xcodeproj" -target Empty -configuration Release -allowProvisioningUpdates -allowProvisioningDeviceRegistration SYMROOT="${dir}/out" OBJROOT="${dir}/obj" ${RA3_TEST_SIGNING:+CODE_SIGNING_ALLOWED=NO} build > "${dir}/log.txt" 2>&1 && return
    grep -E 'error:' "${dir}/log.txt" | sort -u >&2
    if [[ -n "${RA3_ICLOUD_CONTAINER:-}" ]] && grep 'error:' "${dir}/log.txt" | grep -qiE 'icloud|ubiquity'; then
        echo "NOTE: Apple did not allow iCloud for ${RA3_BUNDLE_ID}, so the app was built without save syncing. It needs a paid developer account."
        RA3_ICLOUD_CONTAINER=""; [[ -n "$(find_profile)" ]] || make_profile; return
    fi
    die "Apple did not provide a signing profile. Sign in to your Apple account in Xcode > Settings > Accounts, and check the team and app ID."
}

# --- build -------------------------------------------------------------------
build() {
    local missing dll pair; [[ "$1" =~ ^(mac|ios|android)$ ]] || die "Unknown target '$1'"; need_game
    missing="$(doctor "$1" | awk -F'|' '$1 == "MISSING" {printf "%s%s", s, $3; s = ", "}')"; [[ -z "${missing}" ]] || die "Install these first: ${missing}"; mkdir -p "${BUILD}" || die "Cannot write to ${WORK}"
    dll="$(find_dll)"; step "Translating your copy of the game"; "${HERE}/translate.sh" "${GAME}/${EXE}" "${dll}" "${BUILD}" || die "Translation failed"
    case "$1" in
        mac) step "Building for this Mac. The first build takes a while."; "${HERE}/build-mac.sh" "${GAME}/${EXE}" "${dll}" "${BUILD}" || die "Build failed" ;;
        ios) step "Building for iPhone and iPad. The first build takes a while."; "${HERE}/build-ios.sh" "${BUILD}" || die "Build failed"
            pair="$(find_profile)"; [[ -n "${pair}" ]] || { step "Asking Apple for a signing profile"; make_profile; pair="$(find_profile)"; }; [[ -n "${pair}" ]] || die "No signing profile fits this app ID and device"
            step "Packing the app"; CLOUD="${RA3_ICLOUD_CONTAINER:-}" BUNDLE_ID="${RA3_BUNDLE_ID}" IDENTITY="${pair##*|}" PROFILE="${pair%|*}" "${HERE}/link-ios.sh" "${BUILD}" > "${BUILD}/ios/link.txt" 2>&1 || { tail -20 "${BUILD}/ios/link.txt"; die "Packing failed"; } ;;
        android) step "Building for Android. The first build takes a while."; export ANDROID_HOME="${SDK}" ANDROID_NDK_HOME="${SDK}/ndk/${NDK}" JAVA_HOME; JAVA_HOME="$(find_java)"
            "${HERE}/build-android.sh" "${BUILD}" && ANDROID_KEY="${WORK}/android.keystore" "${HERE}/link-android.sh" "${BUILD}" || die "Build failed" ;;
    esac
    step "Build finished"; echo "NOTE: The app holds code made from your copy of the game. Keep it to yourself: do not share it."
}

# --- devices -----------------------------------------------------------------
devices() {
    if [[ "$1" == android ]]; then [[ -x "${ADB}" ]] && "${ADB}" devices -l 2>/dev/null | awk 'NR > 1 && $2 == "device" {m = $1; for (i = 3; i <= NF; i++) if ($i ~ /^model:/) m = substr($i, 7); gsub("_", " ", m); print $1 "|" m} NR > 1 && $2 == "unauthorized" {print "|Allow USB debugging on the device"}' | grep -v '^|'; return 0; fi
    local json; json="$(mktemp)"; xcrun devicectl list devices --json-output "${json}" >/dev/null 2>&1
    python3 -I - "${json}" <<'PY'
import json, sys
try: found = json.load(open(sys.argv[1]))["result"]["devices"]
except Exception: found = []
for d in found:
    h, c = d["hardwareProperties"], d["connectionProperties"]
    if h.get("platform") == "iOS" and c.get("pairingState") == "paired" and c.get("tunnelState") != "unavailable": print(f'{h["udid"]}|{d["deviceProperties"].get("name", "Device")} ({h.get("marketingName", h.get("deviceType", ""))})')
PY
    rm -f "${json}"
}

# --- install -----------------------------------------------------------------
install_mac() {
    local folder="$1" target="$1/${NAME}.app" stage="$1/.${NAME}.installing.app" id="${PACKAGE}" res from need free f; need_game; [[ -x "${BUILD}/ra3-native" ]] || die "Build for this Mac first"; mkdir -p "${folder}" || die "Cannot write to ${folder}"
    [[ ! -e "${target}" || "$(plutil -extract CFBundleIdentifier raw "${target}/Contents/Info.plist" 2>/dev/null)" == "${id}" ]] || die "${target} is a different app. Move it first."
    pgrep -qf "${target}/Contents/MacOS/" && die "Quit ${NAME} first"
    # Files that the installed app already has are cloned from it, which takes no space.
    from="${target}/Contents/Resources/GameData"; need="$(cd "${GAME}" && game_list | while IFS= read -r f; do [[ -f "${from}/$f" && "$(stat -f %z "${from}/$f")" == "$(stat -f %z "$f")" ]] || stat -f %z "$f"; done | awk '{s += $1} END {printf "%d", s / 1024 + 300000}')"
    free="$(df -k "${folder}" | awk 'END {print $4}')"; (( free > need )) || die "Not enough space in ${folder}: needs $(( need / 1024 )) MB, has $(( free / 1024 )) MB. Leaving out the films saves about 4 GB."
    step "Preparing ${NAME}"; rm -rf "${stage}"; STAGE="${stage}"; trap 'rm -rf "${STAGE}"' EXIT; res="${stage}/Contents/Resources"; mkdir -p "${stage}/Contents/MacOS" "${res}/GameData"
    step "Copying your game files"
    game_list | while IFS= read -r f; do mkdir -p "$(dirname "${res}/GameData/$f")"; if [[ -f "${from}/$f" && "$(stat -f %z "${from}/$f")" == "$(stat -f %z "${GAME}/$f")" ]]; then cp -c "${from}/$f" "${res}/GameData/$f"; else cp "${GAME}/$f" "${res}/GameData/$f"; fi || exit 1; case "$f" in *.big) echo "    $(basename "$f")" ;; esac; done || die "Could not copy your game files"
    cp "$(find_dll)" "${res}/d3dx9_35.dll" && cp "${BUILD}/ra3-native" "${stage}/Contents/MacOS/RedAlert3" && sed -e "s/@NAME@/${NAME}/" -e "s/@PROGRAM@/${PROGRAM}/" "${HERE}/play-mac.sh" > "${stage}/Contents/MacOS/play" && chmod +x "${stage}/Contents/MacOS/play" && "${HERE}/icon-mac.sh" "${SOURCE}/assets/icons/${ICON}.png" "${res}/AppIcon.icns" || die "Copy failed"
    cat > "${stage}/Contents/Info.plist" <<P
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleName</key><string>${NAME}</string><key>CFBundleDisplayName</key><string>${NAME}</string><key>CFBundleIdentifier</key><string>${id}</string><key>CFBundleExecutable</key><string>play</string><key>CFBundleIconFile</key><string>AppIcon</string>
<key>CFBundlePackageType</key><string>APPL</string><key>CFBundleVersion</key><string>0.1</string><key>CFBundleShortVersionString</key><string>0.1</string><key>LSMinimumSystemVersion</key><string>14.0</string><key>LSApplicationCategoryType</key><string>public.app-category.strategy-games</string><key>NSHighResolutionCapable</key><true/>
</dict></plist>
P
    [[ -z "${RA3_ICLOUD_CONTAINER:-}" ]] || plutil -insert RA3CloudContainer -string "${RA3_ICLOUD_CONTAINER}" "${stage}/Contents/Info.plist"
    step "Signing ${NAME}"; xattr -cr "${stage}" 2>/dev/null; chmod -R u+rw,go+r "${stage}"; codesign --force --sign - "${stage}/Contents/MacOS/RedAlert3" && codesign --force --sign - "${stage}" || die "Signing failed"
    rm -rf "${target}"; mv "${stage}" "${target}" || die "Could not install to ${target}"; touch "${target}"; step "Installed: ${target}"
}
# Renewal (github.com/Sausagerolls/renewal) keeps a copy of the app and installs it again before it expires.
renewal_add() {
    local tool="${HOME}/Library/Application Support/Renewal/renewal.py"
    [[ "${RA3_RENEWAL:-1}" == 1 ]] || return 0
    [[ -x "${tool}" ]] || { [[ -z "${RA3_RENEWAL:-}" ]] || echo "NOTE: Renewal is not installed, so it did not get a copy of this app."; return 0; }
    step "Giving Renewal a copy"; "${tool}" add "$1" || echo "NOTE: The app is installed, but Renewal did not get a copy. Its message is in the log."
}

# The game files too, so that Renewal can install both again if this Mac loses them. It does not take a file twice.
renewal_files() { # reads lines of: source, tab, path in the app's Documents folder
    local tool="${HOME}/Library/Application Support/Renewal/renewal.py"
    [[ "${RA3_RENEWAL:-1}" == 1 && -x "${tool}" ]] || { cat >/dev/null; return 0; }
    step "Giving Renewal your game files"; "${tool}" files "$1" --list || echo "NOTE: The game files are on the device, but Renewal did not get a copy. Its message is in the log."
}
# Packs a built app as an .ipa. It is signed for the devices in its profile, and replaces a file with the same name.
save_ipa() { # app, folder, name
    local tmp part="$2/.$3.ipa.part"; [[ -d "$2" ]] || die "The folder $2 does not exist"; step "Saving $3.ipa"
    tmp="$(mktemp -d)" && mkdir "${tmp}/Payload" && ditto --norsrc --noextattr "$1" "${tmp}/Payload/$(basename "$1")" &&
        ( cd "${tmp}" && ditto -c -k --norsrc --keepParent Payload app.ipa ) && cp "${tmp}/app.ipa" "${part}" && mv -f "${part}" "$2/$3.ipa" ||
        { rm -rf "${tmp}" "${part}"; die "Could not save $3.ipa. Check that the folder can be written to and has space."; }
    rm -rf "${tmp}"; step "Saved: $2/$3.ipa"
}
export_app() {
    local app; [[ "$1" == ios ]] || die "Only the iPhone and iPad app can be saved as an .ipa"
    app="$(sed -n 's/^Built //p' "${BUILD}/ios/link.txt" 2>/dev/null)"; [[ -d "${app}" ]] || die "Build for iPhone and iPad first"; save_ipa "${app}" "$2" "${NAME}"
}
install_app() {
    case "$1" in
        mac) install_mac "$2" ;;
        ios) local app; app="$(sed -n 's/^Built //p' "${BUILD}/ios/link.txt" 2>/dev/null)"; [[ -d "${app}" ]] || die "Build for iPhone and iPad first"; step "Installing ${NAME}"; xcrun devicectl device install app --device "$2" "${app}" || die "Install failed. Unlock the device and try again."; renewal_add "${app}" ;;
        android) [[ -f "${BUILD}/android/${NAME}.apk" ]] || die "Build for Android first"; step "Installing ${NAME}"; "${ADB}" -s "$2" install -r "${BUILD}/android/${NAME}.apk" || die "Install failed. Unlock the device and try again." ;;
        *) die "Unknown target '$1'" ;;
    esac
}

# --- copy your game files ----------------------------------------------------
copy_data() {
    local target="$1" device="$2" have want todo f dll big; need_game; dll="$(find_dll)"; have="$(mktemp)"; want="$(mktemp)"; todo="$(mktemp)"; step "Comparing files"
    game_list | while IFS= read -r f; do echo "$(stat -f %z "${GAME}/$f") $f"; done | sort > "${want}"
    if [[ "${target}" == ios ]]; then
        xcrun devicectl device info files --device "${device}" --domain-type appDataContainer --domain-identifier "${RA3_BUNDLE_ID}" --subdirectory Documents --json-output "${have}.json" >/dev/null 2>&1
        python3 -I -c 'import json, sys
for f in json.load(open(sys.argv[1]))["result"]["files"]:
    if f["relativePath"].startswith("RedAlert3/"): print(f["metadata"].get("size"), f["relativePath"][10:])' "${have}.json" 2>/dev/null | sort > "${have}"; rm -f "${have}.json"
        send() { local try; for try in 1 2 3 4; do xcrun devicectl device copy to --device "${device}" --source "$1" --destination "Documents/$2" --domain-type appDataContainer --domain-identifier "${RA3_BUNDLE_ID}" >/dev/null && return; (( try < 4 )) && { echo "Connection lost, trying again"; sleep $(( try * 3 )); }; done; die "Could not copy $(basename "$1"). Keep the device unlocked and connected by cable, then try again; finished files are not copied twice."; }
    else
        inside() { "${ADB}" -s "${device}" shell "run-as ${PACKAGE} sh -c '$1'"; }
        on_device() { inside 'cd files/RedAlert3 && find . -type f -exec stat -c "%s %n" {} +' | tr -d '\r' | sed 's|^\([0-9]*\) \./|\1 |' | sort > "${have}"; }
        inside 'mkdir -p files/RedAlert3' || die "Install the app on this device first"; on_device
    fi
    grep -q " ${EXE}\$" "${want}" && grep -q ' Data/StaticStream.big$' "${want}" || die "Your game folder could not be read"
    comm -23 "${want}" "${have}" > "${todo}"
    if [[ "${target}" == ios ]]; then
        # Large files one by one; the many small ones by folder, which the device tool copies much faster.
        local dirs="" d; while read -r _ f; do case "$f" in Data/*/*) d="$(echo "$f" | cut -d/ -f1-2)"; [[ "|${dirs}" == *"|$d|"* ]] || dirs+="$d|" ;; *) step "Copying $(basename "$f")"; send "${GAME}/$f" "RedAlert3/$f" < /dev/null ;; esac; done < "${todo}"
        while [[ -n "${dirs}" ]]; do d="${dirs%%|*}"; dirs="${dirs#*|}"; step "Copying the folder $(basename "$d")"; send "${GAME}/$d" "RedAlert3/$d"; done; send "${dll}" d3dx9_35.dll
    else
        local need free; need="$(awk '{s += $1} END {printf "%d", s / 1024 + 100000}' "${todo}")"; free="$("${ADB}" -s "${device}" shell df -k /data | awk 'END {print $4}')"; [[ -z "${free}" ]] || (( free > need )) || die "Not enough space on the device: needs $(( need / 1024 )) MB, has $(( free / 1024 )) MB"
        put() { tar -cf - -C "$1" -T "$2" | "${ADB}" -s "${device}" shell -T run-as "${PACKAGE}" tar -xf - -C "$3" || die "Copying stopped. Keep the device connected, then try again; finished files are not copied twice."; }
        big="$(mktemp)"; while read -r size f; do (( size > 8000000 )) && { step "Copying $(basename "$f")"; echo "$f" > "${big}"; put "${GAME}" "${big}" files/RedAlert3 < /dev/null; }; done < "${todo}"
        awk '$1 <= 8000000 {sub(/^[0-9]+ /, ""); print}' "${todo}" > "${big}"; [[ -s "${big}" ]] && { step "Copying $(wc -l < "${big}" | tr -d ' ') smaller files"; put "${GAME}" "${big}" files/RedAlert3; }; echo d3dx9_35.dll > "${big}"; put "$(dirname "${dll}")" "${big}" files
local try left=1; for try in {1..20}; do on_device; left="$(comm -23 "${want}" "${have}" | wc -l)"; (( left )) || break; sleep 1; done; (( left == 0 )) || die "Some files did not arrive. Try again."   # adb returns a little before the device has written everything
    fi
    rm -f "${have}" "${want}" "${todo}" "${big:-}"; step "Game files copied"
    [[ "${target}" == ios ]] || return 0
    { game_list | while IFS= read -r f; do printf '%s\t%s\n' "${GAME}/$f" "RedAlert3/$f"; done; printf '%s\t%s\n' "${dll}" d3dx9_35.dll; } | renewal_files "${RA3_BUNDLE_ID}"
}
log() {
    if [[ "$1" == android ]]; then "${ADB}" -s "$2" shell run-as "${PACKAGE}" cat files/log.txt; return; fi
    local f; f="$(mktemp)"; rm -f "$f"; xcrun devicectl device copy from --device "$2" --domain-type appDataContainer --domain-identifier "${RA3_BUNDLE_ID}" --source Documents/log.txt --destination "$f" >/dev/null 2>&1 && cat "$f" || die "No log on the device"; rm -f "$f"
}

target() { [[ "${1:-}" =~ ^(mac|ios|android)$ ]] || die "mac, ios or android?"; }
case "${1:-}" in
    doctor)  target "${2:-}"; doctor "$2" ;;
    fix)     fix "${2:?which item?}" ;;
    files)   files ;;
    devices) devices "${2:?ios or android?}" ;;
    teams)   teams ;;
    build)   target "${2:-}"; build "$2" ;;
    install) target "${2:-}"; install_app "$2" "${3:?device or folder?}" ;;
    export)  target "${2:-}"; export_app "$2" "${3:?folder?}" ;;
    copy)    target "${2:-}"; copy_data "$2" "${3:?device?}" ;;
    log)     target "${2:-}"; log "$2" "${3:?device?}" ;;
    *) awk 'NR > 1 && !/^#/ {exit} NR > 1 {sub(/^# ?/, ""); print}' "$0"; exit 1 ;;
esac
