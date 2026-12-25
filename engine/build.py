"""Build only Sailframe JNI + the selected Android MiniRTC SDK. No Android app is built here."""
import argparse
import os
from pathlib import Path
import re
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
        sdk / "deps/submodules/minirtc/src",
        sdk / "deps/submodules/minirtc/src/api",
        sdk / "deps/submodules/minirtc/src/log",
        sdk / "deps/submodules/minirtc/src/common",
        sdk / "deps/submodules/minirtc/src/common/api",
        sdk / "deps/submodules/minirtc/src/common/api/clock",
        sdk / "deps/submodules/minirtc/src/common/api/ntp",
        sdk / "deps/submodules/minirtc/src/common/api/video",
        sdk / "deps/submodules/minirtc/src/common/clock",
        sdk / "deps/submodules/minirtc/src/common/rtc_base",
        sdk / "deps/submodules/minirtc/src/common/rtc_base/network",
        sdk / "deps/submodules/minirtc/src/common/rtc_base/numerics",
        sdk / "deps/submodules/minirtc/src/common/rtc_base/system",
        sdk / "deps/submodules/minirtc/src/common/api/rtp_rtcp",
        sdk / "deps/submodules/minirtc/src/common/api/transport",
        sdk / "deps/submodules/minirtc/src/common/api/units",
        sdk / "deps/submodules/minirtc/src/frame",
        sdk / "deps/submodules/minirtc/src/inih",
        sdk / "deps/submodules/minirtc/src/pc",
        sdk / "deps/submodules/minirtc/src/qos",
        sdk / "deps/submodules/minirtc/src/rtc",
        sdk / "deps/submodules/minirtc/src/rtcp",
        sdk / "deps/submodules/minirtc/src/rtcp/rtcp_packet",
        sdk / "deps/submodules/minirtc/src/rtcp/rtcp_sender",
        sdk / "deps/submodules/minirtc/src/rtcp/rtp_feedback",
        sdk / "deps/submodules/minirtc/src/rtp",
        sdk / "deps/submodules/minirtc/src/rtp/rtp_packet",
        sdk / "deps/submodules/minirtc/src/rtp/rtp_depacketizer",
        sdk / "deps/submodules/minirtc/src/rtp/rtp_packetizer",
        sdk / "deps/submodules/minirtc/src/fec",
        sdk / "deps/submodules/minirtc/src/srtp",
        sdk / "deps/submodules/minirtc/src/statistics",
        sdk / "deps/submodules/minirtc/src/ringbuffer",
        sdk / "deps/submodules/minirtc/src/shared",
        sdk / "deps/submodules/minirtc/src/thread",
        sdk / "deps/submodules/minirtc/src/media",
        sdk / "deps/submodules/minirtc/src/media/mediacodec",
        sdk / "deps/submodules/minirtc/src/media/video/assemble_frame",
        sdk / "deps/submodules/minirtc/src/media/video/decode",
        sdk / "deps/submodules/minirtc/src/media/video/encode",
        sdk / "deps/submodules/minirtc/src/ice",
        sdk / "deps/submodules/minirtc/src/transport",
        sdk / "deps/submodules/minirtc/src/transport/channel",
        sdk / "deps/submodules/minirtc/src/transport/paced_sender",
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
        elif package in ("openssl3", "openfec"):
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
    for src_name in ["android_media_codec.cpp", "ice_agent.cpp", "rtp_video_receiver.cpp", "nack_requester.cc"]:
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
    raw_archive = patched_minirtc.read_bytes()
    scrubbed_archive = re.sub(
        rb"([A-Za-z]:[/\\]Users[/\\])([^/\\\x00]{1,32})([/\\]AppData[/\\])",
        lambda m: m.group(1) + (b"x" * len(m.group(2))) + m.group(3),
        raw_archive,
    )
    if scrubbed_archive != raw_archive:
        patched_minirtc.write_bytes(scrubbed_archive)
        print("Scrubbed embedded host user paths in patched archive")
    link_archives = [patched_minirtc, *archives[1:]]

    stage = ENGINE / "build" / ABI / NAME
    stage.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run([
        tools / "clang++.exe", "--target=aarch64-linux-android26", "-std=c++17",
        "-O2", "-DNDEBUG", "-fPIC", "-fvisibility=hidden", "-ffunction-sections",
        "-fdata-sections", "-Wall", "-Wextra", "-Werror", "-shared", "-static-libstdc++",
        "-Wl,--exclude-libs,ALL,--gc-sections,--icf=safe,--no-undefined,-z,max-page-size=16384",
        "-Wl,-z,common-page-size=16384,-z,relro,-z,now,-soname," + NAME, "-s",
        *[f"-I{path}" for path in includes], "bridge.cpp", "video.cpp", "audio.cpp",
        *[str(obj) for obj in override_objs],
        "-Wl,--start-group", *link_archives, "-Wl,--end-group",
        "-laaudio", "-landroid", "-lmediandk", "-llog", "-ldl", "-lc++abi",
        "-o", stage,
    ], check=True, cwd=ENGINE)
    raw_so = stage.read_bytes()
    scrubbed_so = re.sub(
        rb"([A-Za-z]:[/\\]Users[/\\])([^/\\\x00]{1,32})([/\\]AppData[/\\])",
        lambda m: m.group(1) + (b"x" * len(m.group(2))) + m.group(3),
        raw_so,
    )
    if scrubbed_so != raw_so:
        stage.write_bytes(scrubbed_so)
        print("Scrubbed embedded host user paths in staged shared library")
    destination = ENGINE / "jniLibs" / ABI / NAME
    destination.parent.mkdir(parents=True, exist_ok=True)
    stage.replace(destination)
    print(f"Built {destination} ({destination.stat().st_size:,} bytes)")


if __name__ == "__main__":
    main()
