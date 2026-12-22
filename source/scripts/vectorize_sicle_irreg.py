#!/usr/bin/env python3
from __future__ import annotations

import subprocess
from pathlib import Path
image_n = "0010"

ROOT = Path(__file__).resolve().parents[1]
INPUT_IMAGE = ROOT / "assets" / "INPUT" / (image_n + ".jpg")
OUTPUT_DIR = ROOT / "assets" / "crack_svg"

NF = 2000
N0 = 2*NF
NI: str | None = None

OUTPUT_STEM = image_n + "_sicle_" + str(NF) + "_irreg"

SICLE_BIN = ROOT / "segmentation" / "SICLE" / "bin" / "RunSICLEIRREG"
CRACK_BIN = ROOT / "segmentation" / "SICLE" / "bin" / "RunCrack"


def run(command: list[str]) -> None:
    print("+", " ".join(command))
    subprocess.run(command, check=True)


def main() -> None:
    for required in (INPUT_IMAGE, SICLE_BIN, CRACK_BIN):
        if not required.is_file():
            raise FileNotFoundError(f"Arquivo não encontrado: {required}")

    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)
    labels = OUTPUT_DIR / f"{OUTPUT_STEM}_labels.png"
    svg_prefix = OUTPUT_DIR / OUTPUT_STEM
    svg = svg_prefix.with_suffix(".svg")

    sicle_command = [
        str(SICLE_BIN), "--img", str(INPUT_IMAGE), "--out", str(labels),
        "--n0", str(N0), "--nf", str(NF),
    ]
    if NI is not None:
        sicle_command.extend(["--ni", NI])
    run(sicle_command)

    run([
        str(CRACK_BIN), "--img", str(INPUT_IMAGE),
        "--labels", str(labels), "--out", str(svg_prefix),
    ])

    print(f"Rótulos: {labels}")
    print(f"SVG: {svg}")


if __name__ == "__main__":
    main()
