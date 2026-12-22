#!/usr/bin/env python3
"""Run global and local superpixel benchmarks for the SH method only."""
from __future__ import annotations

import csv
import subprocess
import sys
import time
from pathlib import Path

import lpips
import numpy as np
import torch
from PIL import Image
from skimage.metrics import peak_signal_noise_ratio, structural_similarity

# Benchmark setup.
ROOT = Path(__file__).resolve().parents[1]
INPUT_DIR = ROOT / "assets" / "INPUT"
GT_DIR = ROOT / "assets" / "ground_truth_mask"
SALIENCY_DIR = ROOT / "assets" / "SALIENCY"  # used only to compute the local crop box
OUTPUT_DIR = ROOT / "assets" / "benchmark_SH"    # dedicated SH folder
METRICS_DIR = ROOT / "metrics" / "benchmark_SH"  # dedicated SH folder

SUPERPIXELS = (500, 2000, 4000)
METHOD = "SH"
CONFIGURATION = "default"
SCENARIO = "none"
SCOPES = ("global", "local")
SAVE_MEAN_LIMIT = 30

SICLE_BIN = ROOT / "segmentation" / "SICLE" / "bin"  # RunMeanLabel / RunSuperspelMetrics
SH_MODULE_DIR = ROOT / "segmentation" / "SH" / "pybuild"
IMAGE_SUFFIXES = {".png", ".jpg", ".jpeg", ".bmp", ".tif", ".tiff"}

FIELDS = [
    "image", "method", "configuration", "scenario", "scope", "superpixels",
    "status", "processing_time_s", "mse", "psnr", "ssim", "lpips", "ue",
    "br", "saved_mean_img", "error",
]
SCORES = ("processing_time_s", "mse", "psnr", "ssim", "lpips", "ue", "br")


def show_progress(done, total, count):
    width = 28
    filled = int(width * done / total)
    bar = "#" * filled + "-" * (width - filled)
    percent = 100 * done / total
    message = f"\r[{bar}] {percent:6.2f}% ({done}/{total}) {METHOD} | {count}"
    sys.stdout.write(message[:120].ljust(120))
    sys.stdout.flush()


def run(command: list[str]) -> str:
    result = subprocess.run(command, text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT)
    if result.returncode:
        raise RuntimeError(result.stdout[-2000:] or f"Comando falhou: {command[0]}")
    return result.stdout.strip()


def segment_sh(image, label, count):
    label.parent.mkdir(parents=True, exist_ok=True)
    label.unlink(missing_ok=True)
    if str(SH_MODULE_DIR) not in sys.path:
        sys.path.insert(0, str(SH_MODULE_DIR))
    import boruvka_superpixel

    with Image.open(image) as source:
        array = np.array(source.convert("RGB"), dtype=np.uint8, copy=True, order="C")
    segmenter = boruvka_superpixel.BoruvkaSuperpixel()
    segmenter.build_2d(array, np.zeros(array.shape[:2], dtype=np.uint8))
    labels = segmenter.label(count)
    Image.fromarray(np.asarray(labels).astype(np.uint16)).save(label)
    if not label.is_file():
        raise RuntimeError(f"O método não gerou o label: {label}")


def object_box(saliency):
    with Image.open(saliency) as source:
        values = np.asarray(source.convert("L"), dtype=np.uint8)
    height, width = values.shape
    if values.max() == 0:
        raise ValueError(f"Mapa de saliência vazio: {saliency}")
    ys, xs = np.nonzero(values >= values.max() * 0.5)
    left, right, top, bottom = int(xs.min()), int(xs.max()) + 1, int(ys.min()), int(ys.max()) + 1
    min_width, min_height = min(64, width), min(64, height)
    if right - left < min_width:
        left = max(0, min(left - (min_width - right + left) // 2, width - min_width))
        right = left + min_width
    if bottom - top < min_height:
        top = max(0, min(top - (min_height - bottom + top) // 2, height - min_height))
        bottom = top + min_height
    return left, top, right, bottom


def calculate_metrics(image, label, gt, mean_file, lpips_model, device):
    mean_file.unlink(missing_ok=True)
    run([str(SICLE_BIN / "RunMeanLabel"), "--img", str(image),
         "--labels", str(label), "--out", str(mean_file)])
    with Image.open(image) as source, Image.open(mean_file) as mean:
        reference = np.asarray(source.convert("RGB"), dtype=np.float32) / 255.0
        result = np.asarray(mean.convert("RGB"), dtype=np.float32) / 255.0
    if reference.shape != result.shape:
        raise ValueError(f"Imagem e média têm dimensões diferentes: {image}")
    mse = float(np.mean((reference - result) ** 2))
    psnr = float(peak_signal_noise_ratio(reference, result, data_range=1.0))
    ssim = float(structural_similarity(reference, result, channel_axis=2, data_range=1.0))
    tensors = [torch.from_numpy(array).permute(2, 0, 1).unsqueeze(0).float().mul(2).sub(1)
               .to(device) for array in (reference, result)]
    with torch.inference_mode():
        lpips_score = float(lpips_model(*tensors).item())
    output = run([str(SICLE_BIN / "RunSuperspelMetrics"), "--labels", str(label),
                  "--gt", str(gt), "--br", "--ue", "--csv"])
    values = output.split(",")
    if len(values) < 3:
        raise RuntimeError(f"Saída inválida de BR/UE: {output}")
    br, ue = float(values[1]), float(values[2])
    return {"mse": mse, "psnr": psnr, "ssim": ssim, "lpips": lpips_score,
            "ue": ue, "br": br}


def write_summaries(rows):
    fields = ["scenario", "configuration", "scope", "method", "superpixels", "n_images", *SCORES]
    summary_dir = METRICS_DIR / "summaries"
    summary_dir.mkdir(parents=True, exist_ok=True)
    rows = sorted(rows, key=lambda r: (r["scope"], int(r["superpixels"])))
    with (summary_dir / "resumo_SH.csv").open("w", newline="", encoding="utf-8") as file:
        writer = csv.DictWriter(file, fieldnames=fields)
        writer.writeheader()
        writer.writerows(rows)
    for scope in SCOPES:
        with (summary_dir / f"resumo_{scope}.csv").open("w", newline="", encoding="utf-8") as file:
            writer = csv.DictWriter(file, fieldnames=fields)
            writer.writeheader()
            writer.writerows(r for r in rows if r["scope"] == scope)


def main():
    images = sorted(p for p in INPUT_DIR.iterdir()
                    if p.is_file() and p.suffix.lower() in IMAGE_SUFFIXES)
    if not images:
        raise SystemExit(f"Nenhuma imagem encontrada em {INPUT_DIR}")

    records = []
    crop_dir = OUTPUT_DIR / "local" / "crops"
    for image in images:
        gt_matches = sorted(GT_DIR.glob(f"{image.stem}.*"))
        saliency = SALIENCY_DIR / f"{image.stem}_{image.suffix[1:].lower()}.png"
        if not gt_matches or not saliency.is_file():
            raise FileNotFoundError(f"Falta GT ou saliência para {image.name}")
        gt = gt_matches[0]
        box = object_box(saliency)
        crop_image = crop_dir / "images" / f"{image.stem}{image.suffix.lower()}"
        crop_gt = crop_dir / "ground_truth" / f"{image.stem}.png"
        crop_image.parent.mkdir(parents=True, exist_ok=True)
        crop_gt.parent.mkdir(parents=True, exist_ok=True)
        with Image.open(image) as source, Image.open(gt) as gt_source, Image.open(saliency) as map_source:
            if source.size != gt_source.size or source.size != map_source.size:
                raise ValueError(f"Imagem, GT e saliência precisam ter o mesmo tamanho: {image.name}")
            source.crop(box).save(crop_image)
        with Image.open(gt) as source:
            source.crop(box).save(crop_gt)
        records.append((image, gt, box, crop_image, crop_gt))

    torch.set_grad_enabled(False)
    device = torch.device("cuda" if torch.cuda.is_available() else "cpu")
    lpips_model = lpips.LPIPS(net="alex").to(device).eval()
    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)
    METRICS_DIR.mkdir(parents=True, exist_ok=True)

    summary_rows = []
    total_jobs = len(records) * len(SUPERPIXELS)
    completed_jobs = 0

    for count in SUPERPIXELS:
        files = {}
        writers = {}
        means = {scope: {field: [] for field in SCORES} for scope in SCOPES}
        saved = dict.fromkeys(SCOPES, 0)
        for scope in SCOPES:
            csv_path = (METRICS_DIR / scope / SCENARIO / CONFIGURATION / f"{METHOD}_{count}.csv")
            csv_path.parent.mkdir(parents=True, exist_ok=True)
            files[scope] = csv_path.open("w", newline="", encoding="utf-8")
            writers[scope] = csv.DictWriter(files[scope], fieldnames=FIELDS)
            writers[scope].writeheader()

        try:
            for image, gt, box, crop_image_path, crop_gt_path in records:
                label = (OUTPUT_DIR / "global" / "segmentations" / SCENARIO /
                         CONFIGURATION / METHOD / str(count) / f"{image.stem}.pgm")
                started = time.perf_counter()
                error = ""
                try:
                    segment_sh(image, label, count)
                except Exception as exc:
                    error = str(exc).replace("\n", " ")[:2000]
                processing_time = time.perf_counter() - started

                for scope in SCOPES:
                    evaluation_image, evaluation_gt = (
                        (image, gt) if scope == "global" else (crop_image_path, crop_gt_path)
                    )
                    evaluation_label = label
                    if scope == "local":
                        evaluation_label = (OUTPUT_DIR / "local" / "segmentations" / SCENARIO /
                                            CONFIGURATION / METHOD / str(count) / f"{image.stem}.pgm")
                    row = {
                        "image": image.name, "method": METHOD, "configuration": CONFIGURATION,
                        "scenario": SCENARIO, "scope": scope, "superpixels": count,
                        "status": "error", "processing_time_s": f"{processing_time:.6f}",
                        "mse": "", "psnr": "", "ssim": "", "lpips": "", "ue": "", "br": "",
                        "saved_mean_img": "false", "error": error,
                    }
                    mean_file = (OUTPUT_DIR / ".tmp" / scope / SCENARIO / CONFIGURATION /
                                 METHOD / str(count) / f"{image.stem}.png")
                    mean_file.parent.mkdir(parents=True, exist_ok=True)
                    try:
                        if error:
                            raise RuntimeError(error)
                        if scope == "local":
                            with Image.open(label) as source:
                                evaluation_label.parent.mkdir(parents=True, exist_ok=True)
                                source.crop(box).save(evaluation_label)
                        with Image.open(evaluation_label) as label_image, Image.open(evaluation_image) as source:
                            if label_image.size != source.size:
                                raise ValueError(f"Label e imagem têm dimensões diferentes: {image.name}")
                        row.update(calculate_metrics(evaluation_image, evaluation_label,
                                                     evaluation_gt, mean_file, lpips_model, device))
                        row["status"] = "ok"
                        if saved[scope] < SAVE_MEAN_LIMIT:
                            preview = (OUTPUT_DIR / scope / "mean_images" / SCENARIO /
                                       CONFIGURATION / METHOD / str(count) / f"{image.stem}.png")
                            preview.parent.mkdir(parents=True, exist_ok=True)
                            preview.write_bytes(mean_file.read_bytes())
                            row["saved_mean_img"] = "true"
                            saved[scope] += 1
                        for field in SCORES:
                            means[scope][field].append(float(row[field]))
                    except Exception as exc:
                        row["error"] = str(exc).replace("\n", " ")[:2000]
                    finally:
                        mean_file.unlink(missing_ok=True)
                    writers[scope].writerow(row)

                completed_jobs += 1
                show_progress(completed_jobs, total_jobs, count)
        finally:
            for file in files.values():
                file.close()

        for scope in SCOPES:
            row = {
                "image": "__mean__", "method": METHOD, "configuration": CONFIGURATION,
                "scenario": SCENARIO, "scope": scope, "superpixels": count,
                "status": "summary", "processing_time_s": "", "mse": "", "psnr": "",
                "ssim": "", "lpips": "", "ue": "", "br": "",
                "saved_mean_img": "", "error": "",
            }
            for field, values in means[scope].items():
                row[field] = sum(values) / len(values) if values else ""
            with (METRICS_DIR / scope / SCENARIO / CONFIGURATION /
                  f"{METHOD}_{count}.csv").open("a", newline="", encoding="utf-8") as file:
                csv.DictWriter(file, fieldnames=FIELDS).writerow(row)
            summary_rows.append({
                "scenario": SCENARIO, "configuration": CONFIGURATION, "scope": scope,
                "method": METHOD, "superpixels": count,
                "n_images": len(means[scope]["mse"]),
                **{field: row[field] for field in SCORES},
            })
        sys.stdout.write("\n")
        print(f"{METHOD} | {count} concluído", flush=True)

    write_summaries(summary_rows)
    print(f"Resultados: {OUTPUT_DIR}")
    print(f"Métricas e resumos: {METRICS_DIR}")


if __name__ == "__main__":
    main()
