"""Build Sailframe's Windows x64 MiniRTC SDK without editing the upstream checkout."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys


HERE = Path(__file__).resolve().parent
DEFAULT_CUDA = HERE / "build/cuda/nvidia/cuda_runtime"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", type=Path, default=HERE.parent.parent / "third_party" / "minirtc-sdk")
    parser.add_argument("--xmake", type=Path, default=Path(shutil.which("xmake") or "xmake"))
    parser.add_argument("--global-dir", type=Path,
                        default=Path(os.getenv("XMAKE_GLOBALDIR", str(Path.home() / ".xmake"))))
    parser.add_argument("--build-dir", type=Path, default=HERE / "build")
    parser.add_argument("--cuda", type=Path, default=Path(os.getenv("CUDA_PATH", DEFAULT_CUDA)))
    parser.add_argument("--jobs", type=int, default=8)
    args = parser.parse_args()

    source = args.sdk.resolve() / "deps/submodules/minirtc"
    cuda = args.cuda.resolve()
    build = args.build_dir.resolve()
    if not (source / "src/api/minirtc.h").is_file():
        parser.error(f"Missing MiniRTC source under {source}")
    if not (cuda / "include/cuda.h").is_file():
        parser.error("Missing CUDA headers. See sdk/README.md or pass --cuda DIR.")
    if build == source or source in build.parents:
        parser.error("Use a build directory outside the MiniRTC checkout.")

    build.mkdir(parents=True, exist_ok=True)
    shutil.copy2(HERE / "export.lua", build / "xmake.lua")
    subprocess.run([
        sys.executable, HERE.parent / "host/prepare_tls.py",
        source / "src/ws/ws_client.cpp", build / "ws_client.cpp",
    ], check=True)
    subprocess.run([
        sys.executable, HERE / "prepare_media.py",
        str(source), str(build),
    ], check=True)

    env = dict(os.environ, XMAKE_GLOBALDIR=str(args.global_dir.resolve()),
               XMAKE_CONFIGDIR=str(build), SAILFRAME_MINIRTC_SOURCE=source.as_posix())

    def xmake(action, *options):
        subprocess.run([args.xmake.resolve(), action, "-P", ".", "--confirm=no", *options],
                       cwd=build, env=env, check=True)

    xmake("f", "-p", "windows", "-a", "x64", "-m", "release", "--vs=2022",
          "--runtimes=MT", "--USE_CUDA=true", f"--CUDA_DIR={cuda.as_posix()}")
    xmake("build", "-j", str(args.jobs), "sailframe_sdk")
    print(f"MiniRTC SDK: {build / 'install'}")


if __name__ == "__main__":
    main()
