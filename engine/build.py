"""Build only Sailframe JNI + the selected Android MiniRTC SDK. No Android app is built here."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

import prepare_android

ENGINE = Path(__file__).resolve().parent
ABI = "arm64-v8a"
NAME = "libsailframe.so"

# The pinned xmake package profiles match the arm64 MiniRTC archive (other
# profiles in the same cache can target a different ICE/TLS configuration).
# Each entry is (package, version, profile prefix, static library names).
PACKAGES = [
    ("openfec", "1.4.2", "e622e30c", "openfec"),
    ("libopus", "1.5.1", "a0fa9080", "opus"),
    ("openh264", "v2.6.0", "2336caea", "openh264"),
    ("dav1d", "1.4.3", "6fca214e", "dav1d"),
    ("libyuv", "2025.8.14", "5c87c066", "yuv"),
    ("svt-av1", "v3.0.2", "674c593b", "SvtAv1Enc"),
    ("kcp", "1.7", "18284b8d", "kcp"),
    ("libdatachannel", "v0.24.5", "d03f0824", "datachannel"),
    ("usrsctp", "0.9.5+0", "d3bce9ac", "usrsctp"),
    ("libnice", "0.1.24", "3b2f2007", "nice"),
    ("glib", "2.84.1", "90a2f2e7", "gio-2.0 gobject-2.0 gthread-2.0 gmodule-2.0 glib-2.0 intl"),
    ("libffi", "3.4.8", "2a27e6a0", "ffi"),
    ("zlib", "v1.4", "eb3c0902", "z"),
    ("libiconv", "1.18", "5acdd5cf", "charset iconv"),
    ("pcre2", "10.47", "12ff5a22", "pcre2-posix pcre2-8"),
    ("libsrtp", "v2.7.0", "ff9e90f7", "srtp2"),
    ("openssl3", "3.3.2", "71c26287", "ssl crypto"),
]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", type=Path, default=ENGINE.parent / "third_party" / "minirtc-sdk")
    parser.add_argument("--ndk", type=Path, default=Path(os.getenv("ANDROID_HOME", "")) /
                        "ndk" / "28.2.13676358")
    args = parser.parse_args()
    tools = args.ndk.resolve() / "toolchains/llvm/prebuilt/windows-x86_64/bin"
    sdk = args.sdk.resolve()
    native = sdk / "apps/android/.native"
    archives = [native / "build/android" / ABI / "release/libminirtc.a"]
    includes = [sdk / "deps/submodules/minirtc/src/api"]
    extra_packages = [
        ("spdlog", "v1.14.1", "405202a0", ["include"]),
        ("glib", "2.84.1", "90a2f2e7", ["include/glib-2.0", "lib/glib-2.0/include", "include/gio-unix-2.0"]),
        ("libnice", "0.1.24", "3b2f2007", ["include"]),
        ("dav1d", "1.4.3", "6fca214e", ["include"]),
        ("nlohmann_json", "v3.11.3", "0fcf5437", ["include"]),
        ("asio", "1.32.0", "2e056798", ["include"]),
        ("websocketpp", "0.8.2", "f2842a8e", ["include"]),
    ]
    override_includes = [
        sdk / "deps/submodules/minirtc/src/api",
        sdk / "deps/submodules/minirtc/src/log",
        sdk / "deps/submodules/minirtc/src/common",
        sdk / "deps/submodules/minirtc/src/frame",
        sdk / "deps/submodules/minirtc/src/rtp/rtp_packet",
        sdk / "deps/submodules/minirtc/src/shared",
        sdk / "deps/submodules/minirtc/src/media",
        sdk / "deps/submodules/minirtc/src/media/mediacodec",
        sdk / "deps/submodules/minirtc/src/media/video/decode",
        sdk / "deps/submodules/minirtc/src/media/video/encode",
        sdk / "deps/submodules/minirtc/src/ice",
        sdk / "deps/submodules/minirtc/src/ws",
    ]
    for package, version, profile, libs in PACKAGES:
        root = native / "packages" / package[0] / package / version
        candidates = list(root.glob(profile + "*"))
        if len(candidates) != 1:
            sys.exit(f"Expected one {package} {profile}* build under {root}")
        folder = candidates[0]
        if package == "libyuv":
            includes.append(folder / "include")
            override_includes.append(folder / "include")
        elif package == "openssl3":
            override_includes.append(folder / "include")
        archives += [folder / "lib" / f"lib{lib}.a" for lib in libs.split()]
    for package, version, profile, rel_includes in extra_packages:
        root = native / "packages" / package[0] / package / version
        candidates = list(root.glob(profile + "*"))
        if len(candidates) != 1:
            sys.exit(f"Expected one {package} {profile}* build under {root}")
        folder = candidates[0]
        for rel in rel_includes:
            override_includes.append(folder / rel)

    for file in [tools / "clang++.exe", tools / "llvm-ar.exe", includes[0] / "minirtc.h", *archives]:
        if not file.is_file():
            sys.exit(f"Missing native SDK input: {file}")

    overrides_dir = ENGINE / "build" / ABI / "overrides"
    minirtc_src = sdk / "deps/submodules/minirtc"
    prepare_android.prepare(minirtc_src, overrides_dir)

    override_objs = []
    strip_members = []
    for src_name in ["android_media_codec.cpp", "ice_agent.cpp"]:
        obj_path = overrides_dir / f"{src_name}.o"
        subprocess.run([
            tools / "clang++.exe", "--target=aarch64-linux-android26", "-std=c++17",
            "-O2", "-DNDEBUG", "-D__ANDROID__", "-DSPDLOG_ACTIVE_LEVEL=SPDLOG_LEVEL_INFO",
            "-fPIC", "-fvisibility=hidden", "-ffunction-sections", "-fdata-sections",
            *[f"-I{path}" for path in override_includes],
            "-c", str(overrides_dir / src_name), "-o", str(obj_path),
        ], check=True, cwd=ENGINE)
        override_objs.append(obj_path)
        strip_members.append(f"{src_name}.o")

    patched_minirtc = ENGINE / "build" / ABI / "libminirtc_patched.a"
    shutil.copy2(archives[0], patched_minirtc)
    subprocess.run([tools / "llvm-ar.exe", "d", str(patched_minirtc), *strip_members],
                   check=True, cwd=ENGINE)
    link_archives = [patched_minirtc, *archives[1:]]

    stage = ENGINE / "build" / ABI / NAME
    stage.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run([
        tools / "clang++.exe", "--target=aarch64-linux-android26", "-std=c++17",
        "-O2", "-DNDEBUG", "-fPIC", "-fvisibility=hidden", "-ffunction-sections",
        "-fdata-sections", "-Wall", "-Wextra", "-Werror", "-shared", "-static-libstdc++",
        "-Wl,--exclude-libs,ALL,--gc-sections,--no-undefined,-z,max-page-size=16384",
        "-Wl,-z,common-page-size=16384,-z,relro,-z,now,-soname," + NAME, "-s",
        *[f"-I{path}" for path in includes], "bridge.cpp", "video.cpp",
        *[str(obj) for obj in override_objs],
        "-Wl,--start-group", *link_archives, "-Wl,--end-group",
        "-laaudio", "-landroid", "-lmediandk", "-llog", "-ldl", "-lc++abi",
        "-o", stage,
    ], check=True, cwd=ENGINE)
    destination = ENGINE / "jniLibs" / ABI / NAME
    destination.parent.mkdir(parents=True, exist_ok=True)
    stage.replace(destination)
    print(f"Built {destination} ({destination.stat().st_size:,} bytes)")


if __name__ == "__main__":
    main()
