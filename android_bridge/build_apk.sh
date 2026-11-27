#!/usr/bin/env bash
set -e

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SDK_DIR="${ANDROID_SDK_ROOT:-${ANDROID_HOME:-$HOME/Android/Sdk}}"
BUILD_TOOLS="${ANDROID_BUILD_TOOLS:-$SDK_DIR/build-tools/36.0.0}"
PLATFORM="${ANDROID_PLATFORM_JAR:-$SDK_DIR/platforms/android-36/android.jar}"

cd "$DIR"
rm -rf bin build *.apk *.zip

mkdir -p bin build

echo "Step 1: Compiling resources with aapt2..."
"$BUILD_TOOLS/aapt2" compile --dir res -o build/compiled_res.zip

echo "Step 2: Linking resources and generating R.java..."
"$BUILD_TOOLS/aapt2" link --manifest AndroidManifest.xml \
    -I "$PLATFORM" \
    -o build/unaligned.apk \
    --java src \
    build/compiled_res.zip

echo "Step 3: Compiling Java source files with --release 17..."
javac --release 17 \
    -Xlint:all \
    -cp "$PLATFORM" \
    -d bin \
    $(find src -name "*.java")

echo "Step 4: Compiling DEX with d8..."
"$BUILD_TOOLS/d8" --lib "$PLATFORM" --output bin $(find bin -name "*.class")

echo "Step 5: Adding classes.dex to APK..."
cd bin
zip -u ../build/unaligned.apk classes.dex
cd "$DIR"

echo "Step 6: Zipalign..."
"$BUILD_TOOLS/zipalign" -f 4 build/unaligned.apk build/aligned.apk

echo "Step 7: Signing APK..."
if [ ! -f debug.keystore ]; then
    keytool -genkey -v -keystore debug.keystore -alias debug -keyalg RSA -keysize 2048 -validity 10000 -storepass android -keypass android -dname "CN=Android,O=Android,C=US"
fi

"$BUILD_TOOLS/apksigner" sign --ks debug.keystore --ks-pass pass:android --key-pass pass:android --out HealthBridge.apk build/aligned.apk

echo "SUCCESS! HealthBridge.apk built at $DIR/HealthBridge.apk"
ls -la HealthBridge.apk
