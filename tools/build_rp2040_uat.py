#!/usr/bin/env python3
"""Build the RP2040 bring-up UAT matrix; never flash a connected board."""
import argparse
from pathlib import Path
import shlex
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
PREFIX = {"M1P1": "m1p1", "M2P1": "m2p1", "PCP1": "PCp1", "Z0P1": "z0p1"}


def variants(board):
    yield "hello", "hello", []
    yield "flash", "flash", []
    yield "video-hdmi", "video", ["-DFRANK_VIDEO_OUT=hdmi", "-DFRANK_HDMI_BACKEND=pio", "-DFRANK_HDMI_DVI=OFF"]
    yield "video-dvi", "video", ["-DFRANK_VIDEO_OUT=hdmi", "-DFRANK_HDMI_BACKEND=pio", "-DFRANK_HDMI_DVI=ON"]
    yield "video-murm", "video", ["-DFRANK_VIDEO_OUT=hdmi", "-DFRANK_HDMI_BACKEND=murm"]
    if board != "Z0P1":
        yield "video-vga", "video", ["-DFRANK_VIDEO_OUT=vga", "-DFRANK_VGA_BACKEND=pio"]
    if board in ("M1P1", "M2P1"):
        yield "video-ntsc", "video", ["-DFRANK_VIDEO_OUT=composite", "-DFRANK_TEST_COMPOSITE_PAL=OFF"]
        yield "video-pal", "video", ["-DFRANK_VIDEO_OUT=composite", "-DFRANK_TEST_COMPOSITE_PAL=ON"]


def boot_variants():
    for mode in ("baseline", "no-safe-mode", "no-ctor", "no-guard", "no-clocks",
                 "no-stall", "all-off", "sdk-only"):
        yield f"boot-{mode}", "hello", [f"-DFRANK_BOOT_DIAG={mode}"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--board", action="append", type=str.upper, choices=PREFIX,
                        help="repeat to select boards; default: all four")
    parser.add_argument("--build-dir", type=Path, default=ROOT / "build-rp2040-uat")
    parser.add_argument("--output-dir", type=Path, default=ROOT / "uat-rp2040")
    parser.add_argument("--cmake-arg", action="append", default=[],
                        help="extra configure argument, e.g. --cmake-arg=-DPICO_SDK_PATH=...")
    parser.add_argument("--bootdiag", action="store_true",
                        help="build only the RP2040 restart-isolation hello variants")
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()
    build_root = args.build_dir.resolve()
    output = args.output_dir.resolve()
    count = 0
    for board in dict.fromkeys(args.board or PREFIX):
        prefix = PREFIX[board]
        matrix = boot_variants() if args.bootdiag else variants(board)
        for name, example, options in matrix:
            build = build_root / f"{prefix}-{name}"
            target = output / f"{prefix}-{name}.uf2"
            configure = ["cmake", "-S", str(ROOT / "examples" / example), "-B", str(build),
                         "-G", "Ninja", *args.cmake_arg, f"-DFRANK_BOARD={board}",
                         "-DFRANK_CONSOLE=usb", *options]
            compile_cmd = ["cmake", "--build", str(build)]
            print(f"\n--- {target.name} ---", flush=True)
            for cmd in (configure, compile_cmd):
                print(shlex.join(cmd), flush=True)
                if not args.dry_run:
                    subprocess.run(cmd, check=True)
            if not args.dry_run:
                source = build / f"{prefix}-{example}.uf2"
                output.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(source, target)
            count += 1
    print(f"{count} {'planned' if args.dry_run else 'built'} UF2 images in {output}")


if __name__ == "__main__":
    main()
