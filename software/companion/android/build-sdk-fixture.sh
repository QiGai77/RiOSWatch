#!/usr/bin/env bash
# Independent SDK-only compile and locally signed APK fixture.
# Does not replace the canonical Gradle release build, install or publish.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
sdk="${ANDROID_SDK_ROOT:-${ANDROID_HOME:-}}"
[[ -n "$sdk" ]] || { echo "Android SDK 35 required"; exit 2; }
bt="$sdk/build-tools/35.0.0"
jar="$sdk/platforms/android-35/android.jar"
[[ -f "$jar" && -x "$bt/aapt2" && -x "$bt/d8" && -x "$bt/apksigner" ]] || { echo "Android SDK platform 35 + build-tools 35.0.0 required"; exit 2; }
if [[ -n "${JAVA_HOME:-}" ]]; then export PATH="$JAVA_HOME/bin:$PATH"; fi
build="$(mkdir -p "${1:-$here/build-sdk-fixture}" && cd "${1:-$here/build-sdk-fixture}" && pwd)"
out="$(mktemp -d "$build/run.XXXXXXXX")"
mkdir -p "$out/classes" "$out/dex" "$out/gen"
main="$here/app/src/main"
version="$(cat "$here/../../VERSION")"
# AGP normally injects the application ID from app/build.gradle into the manifest.
sed 's/<manifest /<manifest package="org.rios.companion" /' "$main/AndroidManifest.xml" > "$out/AndroidManifest.xml"
"$bt/aapt2" compile --dir "$main/res" -o "$out/resources.zip"
"$bt/aapt2" link -I "$jar" --manifest "$out/AndroidManifest.xml" --java "$out/gen" --min-sdk-version 33 --target-sdk-version 35 --version-code 1 --version-name "$version" -o "$out/resources.apk" "$out/resources.zip"
mapfile -d '' src < <(find "$main/java" "$out/gen" -name '*.java' -print0)
javac -encoding UTF-8 --release 17 -cp "$jar" -d "$out/classes" "${src[@]}"
mapfile -d '' cls < <(find "$out/classes" -name '*.class' -print0)
"$bt/d8" --release --min-api 33 --lib "$jar" --output "$out/dex" "${cls[@]}"
cp "$out/resources.apk" "$out/unsigned.apk"
(cd "$out/dex"; zip -q -j "$out/unsigned.apk" classes*.dex)
"$bt/zipalign" -f 4 "$out/unsigned.apk" "$out/aligned.apk"
# Ephemeral fixture certificate; not an update key or production signing key.
keytool -genkeypair -noprompt -keystore "$out/fixture-only.jks" -storepass android -alias androiddebugkey -keypass android -dname 'CN=RiOS Local Test,O=RiOS' -keyalg RSA -keysize 2048 -validity 3650
apk="$out/RiOS-Phone-Local-Fixture.apk"
"$bt/apksigner" sign --ks "$out/fixture-only.jks" --ks-pass pass:android --key-pass pass:android --out "$apk" "$out/aligned.apk"
"$bt/apksigner" verify --verbose "$apk"
sha256sum "$apk"
echo "Local compile fixture only (different signing key; do not use as an app update): $apk"
