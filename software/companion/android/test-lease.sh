#!/usr/bin/env bash
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
javac="${JAVA_HOME:+$JAVA_HOME/bin/}javac"
java="${JAVA_HOME:+$JAVA_HOME/bin/}java"
"$javac" -d "$out" "$here/app/src/main/java/org/rios/companion/PhoneLease.java" "$here/app/src/main/java/org/rios/companion/WatchRelayPolicy.java" "$here/tests/PhoneLeaseTest.java" "$here/tests/WatchRelayPolicyTest.java" "$here/app/src/main/java/org/rios/companion/TransportFailure.java" "$here/app/src/main/java/org/rios/companion/ReconnectPolicy.java" "$here/tests/ReconnectPolicyTest.java"
"$java" -cp "$out" org.rios.companion.PhoneLeaseTest
"$java" -cp "$out" org.rios.companion.WatchRelayPolicyTest

"$java" -cp "$out" org.rios.companion.ReconnectPolicyTest

"$javac" -d "$out" "$here/app/src/main/java/org/rios/companion/BleFrames.java" "$here/tests/BleFramesTest.java"
"$java" -cp "$out" org.rios.companion.BleFramesTest
