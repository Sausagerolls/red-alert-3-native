#!/bin/sh
# Links the Android app from parts compiled by scripts/build-android.sh and packs a signed APK.
# RA3_TITLE is redalert3 (default) or uprising.
# usage: ANDROID_NDK_HOME=... ANDROID_HOME=... JAVA_HOME=... scripts/link-android.sh <work folder>
set -eu
[ $# -eq 1 ] && [ -n "${ANDROID_NDK_HOME:-}" ] && [ -n "${ANDROID_HOME:-}" ] || { sed -n '3,4p' "$0"; exit 2; }
root=$(cd "$(dirname "$0")/.." && pwd); work=$(cd "$1" && pwd); out=$work/android; pack=$out/pack; . "$root/scripts/title.sh"; cd "$root/recomp"; [ -n "${JAVA_HOME:-}" ] && PATH=$JAVA_HOME/bin:$PATH
bin=$(ls -d "$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin | head -1); cc="$bin/clang --target=aarch64-linux-android29 -fPIC -fvisibility=hidden"; tools=$(ls -d "$ANDROID_HOME"/build-tools/* | sort -V | tail -1); jar=$(ls "$ANDROID_HOME"/platforms/*/android.jar | sort -V | tail -1)
for f in runtime/*.c gfx/*.c android/*.c; do
  def=; [ "$f" = runtime/main.c ] && def=-Dmain=ra3_main
  o="$out/rt_$(basename "${f%.*}").o"; [ "$o" -nt "$f" ] && [ -z "$(find runtime gfx -name '*.h' -newer "$o")" ] || $cc $def -O2 -g -w -Iruntime -Igfx -c "$f" -o "$o"
done
rm -rf "$pack"; mkdir -p "$pack/lib/arm64-v8a" "$pack/classes" "$pack/res"
$cc -shared -Wl,-z,max-page-size=16384 -Wl,--no-undefined -Wl,-soname,libredalert3.so "$out"/gen/*.o "$out"/gen-d3dx/*.o "$out"/rt_*.o -llog -landroid -lEGL -lGLESv3 -laaudio -lm -o "$out/libredalert3.so"
"$bin/llvm-strip" "$out/libredalert3.so" -o "$pack/lib/arm64-v8a/libredalert3.so"
cp -R android/res/. "$pack/res"; mkdir -p "$pack/res/mipmap-xxxhdpi"; cp "$root/assets/icons/$ICON_FRONT.png" "$pack/res/mipmap-xxxhdpi/icon_front.png"; sed -i "" -e "s/>Red Alert 3</>$SHORT</" -e "s/@full@/$NAME/" -e "s/#A3180F/$ICON_COLOUR/" -e "s/PROGRAM/$PROGRAM/" -e "s/PATCH/$PATCH/" "$pack/res/values/values.xml"; find "$pack" -name '._*' -delete
"$tools/aapt2" compile --dir "$pack/res" -o "$pack/res.zip"; "$tools/aapt2" link -o "$pack/base.apk" -I "$jar" --manifest android/AndroidManifest.xml --rename-manifest-package "$PACKAGE" "$pack/res.zip"
javac --release 11 -nowarn -classpath "$jar" -d "$pack/classes" $(find android/java -name '*.java')
(cd "$pack/classes" && find . -name '*.class' -print0 | xargs -0 "$tools/d8" --min-api 29 --lib "$jar" --output "$pack")
(cd "$pack" && jar -u0f base.apk classes.dex lib/arm64-v8a/libredalert3.so)
"$tools/zipalign" -f -P 16 4 "$pack/base.apk" "$pack/aligned.apk"
key=${ANDROID_KEY:-$HOME/.android/debug.keystore}; [ -f "$key" ] || { mkdir -p "$(dirname "$key")"; keytool -genkeypair -keystore "$key" -storepass android -keypass android -alias androiddebugkey -dname "CN=Android Debug" -keyalg RSA -validity 10000 >/dev/null 2>&1; }
"$tools/apksigner" sign --ks "$key" --ks-pass pass:android --key-pass pass:android --out "$out/$NAME.apk" "$pack/aligned.apk"; rm -rf "$pack"
echo "Built $out/$NAME.apk"
