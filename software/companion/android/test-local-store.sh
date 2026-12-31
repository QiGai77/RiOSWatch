#!/usr/bin/env bash
# Build the isolated instrumentation APK against, and sign with the same key as,
# build-sdk-fixture.sh's output. No installation/physical device action by default.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
sdk="${ANDROID_SDK_ROOT:-${ANDROID_HOME:-}}"
fixture="${1:?Usage: test-local-store.sh <SDK fixture run directory>}"
bt="$sdk/build-tools/35.0.0"
jar="$sdk/platforms/android-35/android.jar"
[[ -d "$fixture/classes" && -f "$fixture/fixture-only.jks" && -f "$jar" ]]
if [[ -n "${JAVA_HOME:-}" ]]; then export PATH="$JAVA_HOME/bin:$PATH"; fi
out="$(mktemp -d "$fixture/local-test.XXXXXXXX")"
mkdir -p "$out/classes" "$out/dex"
cat > "$out/AndroidManifest.xml" <<'XML'
<manifest xmlns:android="http://schemas.android.com/apk/res/android" package="org.rios.companion.localtest">
    <uses-sdk android:minSdkVersion="33" android:targetSdkVersion="35"/>
    <application android:testOnly="true" android:hasCode="true"/>
    <instrumentation android:name="org.rios.companion.LocalStoreInstrumentation" android:targetPackage="org.rios.companion" android:label="RiOS isolated local store tests"/>
</manifest>
XML
"$bt/aapt2" link -I "$jar" --manifest "$out/AndroidManifest.xml" -o "$out/resource.apk"
javac -encoding UTF-8 --release 17 -cp "$jar:$fixture/classes" -d "$out/classes" "$here/app/src/androidTest/java/org/rios/companion/LocalStoreInstrumentation.java"
mapfile -d '' cls < <(find "$out/classes" -name '*.class' -print0)
"$bt/d8" --min-api 33 --lib "$jar" --classpath "$fixture/classes" --output "$out/dex" "${cls[@]}"
cp "$out/resource.apk" "$out/unsigned.apk"
(cd "$out/dex"; zip -q -j "$out/unsigned.apk" classes*.dex)
"$bt/zipalign" -f 4 "$out/unsigned.apk" "$out/aligned.apk"
"$bt/apksigner" sign --ks "$fixture/fixture-only.jks" --ks-pass pass:android --key-pass pass:android --out "$out/RiOS-LocalStore-Test.apk" "$out/aligned.apk"
"$bt/apksigner" verify --verbose "$out/RiOS-LocalStore-Test.apk"
echo "Test APK: $out/RiOS-LocalStore-Test.apk"
echo 'Install target fixture and test APK only on a selected disposable Android emulator.'
echo 'adb -s emulator-<port> shell am instrument -w org.rios.companion.localtest/org.rios.companion.LocalStoreInstrumentation'
