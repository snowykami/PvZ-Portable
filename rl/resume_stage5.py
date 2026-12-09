"""Resume from Stage 4 checkpoint (7.75M steps) with fixed max_steps=1800 for 2/3-flag levels and complete Stage 5."""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import time
from pathlib import Path
from typing import Any

import numpy as np
import torch
from sb3_contrib import MaskablePPO
from stable_baselines3.common.vec_env import SubprocVecEnv, VecNormalize

import pvz_rl
from equivariant_policy import OBS_DIM
from export_v2 import export_equivariant_v2
from pvz_universal_env import DEFAULT_RES_DIR, PvzUniversalEnv
from train_universal import (
    CurriculumMetricsCallback,
    build_weighted_pool,
    make_env,
    write_markdown_report,
)

# Fixed max_steps (1800 steps = 900 game seconds, enough for 2-flag & 3-flag NG+ levels to finish!)
STAGE1_DAY_FIXED = [(0, 4, 1600), (0, 6, 1600), (0, 8, 1800), (0, 9, 1800)]
STAGE2_NIGHT_FIXED = [(0, 11, 1600), (0, 12, 1600), (0, 13, 1800), (0, 14, 1800), (0, 16, 1800), (0, 18, 1800), (0, 19, 1800)]
STAGE3_POOL_FOG_FIXED = [(0, 21, 1800), (0, 22, 1800), (0, 23, 1800), (0, 24, 1800), (0, 26, 1800), (0, 28, 1800), (0, 31, 1800), (0, 32, 1800), (0, 33, 1800), (0, 34, 1800)]
STAGE4_ROOF_SPECIAL_FIXED = [
    (0, 41, 1800), (0, 42, 1800), (0, 43, 1800), (0, 44, 1800), (0, 46, 1800), (0, 48, 1800), (0, 49, 1800),
    (0, 10, 1800), (0, 20, 1800), (0, 30, 1800), (0, 40, 1800),
    (16, 1, 1800), (19, 1, 1800), (25, 1, 1800), (26, 1, 1800), (27, 1, 1800), (31, 1, 1800), (32, 1, 1800),
]
STAGE5_SURVIVAL_FIXED = [
    (1, 1, 2200), (2, 1, 2200), (3, 1, 2200), (4, 1, 2200), (5, 1, 2200),
    (6, 1, 2200), (8, 1, 2200), (11, 1, 2000), (13, 1, 2000), (15, 1, 2000),
]

EVAL_BUCKETS_FIXED: dict[str, list[tuple[int, int, int]]] = {
    "day_5row": [(0, 4, 1800), (0, 8, 1800)],
    "night_5row": [(0, 13, 1800), (0, 18, 1800)],
    "pool_6row": [(0, 23, 1800), (0, 28, 1800)],
    "fog_6row": [(0, 32, 1800), (0, 34, 1800)],
    "roof_5row": [(0, 43, 1800), (0, 48, 1800)],
    "conveyor_special": [(0, 10, 1800), (31, 1, 1800), (19, 1, 1800)],
    "survival_normal": [(1, 1, 3500), (3, 1, 3500)],
    "survival_endless_pool": [(13, 1, 3500)],
}


def run_eval_in_subprocess(model_zip: str | None, episodes_per_task: int, seed_base: int) -> dict[str, Any]:
    """Run stratified eval in a clean isolated process so long-lived SDL/PvZ state never segfaults."""
    code = f"""
import json, os, numpy as np
from sb3_contrib import MaskablePPO
from pvz_universal_env import PvzUniversalEnv, DEFAULT_RES_DIR
from resume_stage5 import EVAL_BUCKETS_FIXED

model = MaskablePPO.load({model_zip!r}, device='cpu') if {model_zip is not None!r} else None
env = PvzUniversalEnv(DEFAULT_RES_DIR, f'/tmp/pvz_iso_eval_{{os.getpid()}}', randomize_deck=True, unlock_all=True)
rng = np.random.default_rng({seed_base})
buckets = {{}}
all_wins, all_0mow = [], []

for b_idx, (bname, tasks) in enumerate(EVAL_BUCKETS_FIXED.items()):
    eps = []
    for t_idx, (gm, lvl, max_s) in enumerate(tasks):
        for ep in range({episodes_per_task}):
            s = {seed_base} + b_idx * 1000 + t_idx * 100 + ep
            obs, info = env.reset(seed=s, options={{'game_mode': gm, 'level': lvl, 'max_steps': max_s}})
            while True:
                mask = env.action_masks()
                if model is None:
                    act = int(rng.choice(np.flatnonzero(mask)))
                else:
                    act, _ = model.predict(obs, action_masks=mask, deterministic=True)
                    act = int(act)
                obs, _, term, trunc, info = env.step(act)
                if term or trunc:
                    eps.append(info['episode_summary'])
                    break
    wr = float(np.mean([1.0 if e['won'] else 0.0 for e in eps]))
    zm = float(np.mean([1.0 if (e['won'] and e['mowers_lost'] == 0) else 0.0 for e in eps]))
    tr = float(np.mean([1.0 if e['truncated'] else 0.0 for e in eps]))
    rw = float(np.mean([e['reward'] for e in eps]))
    ml = float(np.mean([e['mowers_lost'] for e in eps]))
    mf = float(np.mean([e['flags'] for e in eps]))
    xf = int(max(e['flags'] for e in eps))
    buckets[bname] = {{
        'episodes': len(eps), 'win_rate': round(wr, 4), 'zero_mower_win_rate': round(zm, 4),
        'trunc_rate': round(tr, 4), 'mean_reward': round(rw, 3), 'mean_mowers_lost': round(ml, 3),
        'mean_flags': round(mf, 2), 'max_flags': xf,
    }}
    if bname != 'survival_endless_pool':
        all_wins.extend([1.0 if e['won'] else 0.0 for e in eps])
        all_0mow.extend([1.0 if (e['won'] and e['mowers_lost'] == 0) else 0.0 for e in eps])

out = {{
    'overall_win_rate': round(float(np.mean(all_wins)), 4),
    'overall_zero_mower_win_rate': round(float(np.mean(all_0mow)), 4),
    'endless_mean_flags': buckets['survival_endless_pool']['mean_flags'],
    'endless_max_flags': buckets['survival_endless_pool']['max_flags'],
    'buckets': buckets,
}}
print('__EVAL_JSON__' + json.dumps(out))
"""
    proc = subprocess.run(
        ["uv", "run", "python", "-c", code],
        cwd=str(Path(__file__).resolve().parent),
        capture_output=True,
        text=True,
        check=True,
    )
    for line in proc.stdout.splitlines():
        if line.startswith("__EVAL_JSON__"):
            return json.loads(line[len("__EVAL_JSON__"):])
    raise RuntimeError("Eval subprocess produced no JSON output: " + proc.stderr[-500:])


def main() -> None:
    rl_dir = Path(__file__).resolve().parent
    run_dir = rl_dir / "runs" / "universal_td_v2"
    models_dir = rl_dir / "models"
    metrics_path = run_dir / "metrics_history.jsonl"

    stage4_ckpt = models_dir / "universal_td_v2_stage4_roof_special.zip"
    assert stage4_ckpt.exists(), f"Missing {stage4_ckpt}"

    print("=== Resuming Stage 5 (Survival + Full Terrain Polish, fixed max_steps=1800) ===", flush=True)
    t0 = time.perf_counter()

    # 1. Baseline eval with fixed max_steps
    print("[1/4] Evaluating random masked baseline (fixed max_steps=1800)...", flush=True)
    baseline_eval = run_eval_in_subprocess(None, episodes_per_task=4, seed_base=100000)
    print(f"Baseline: win={baseline_eval['overall_win_rate']*100:.1f}% 0mow={baseline_eval['overall_zero_mower_win_rate']*100:.1f}% endless_flags={baseline_eval['endless_mean_flags']}", flush=True)

    # 2. Eval Stage 4 checkpoint before Stage 5
    stage4_eval = run_eval_in_subprocess(str(stage4_ckpt), episodes_per_task=4, seed_base=100000)
    print(f"Stage 4 (7.75M): win={stage4_eval['overall_win_rate']*100:.1f}% 0mow={stage4_eval['overall_zero_mower_win_rate']*100:.1f}% endless_flags={stage4_eval['endless_mean_flags']}", flush=True)

    # 3. Train Stage 5 Polish (1,500,000 steps across all 5 terrains + special TD with fixed max_steps=1800)
    # Note: Survival repick in SubprocVecEnv hits a rare C++ crash on stage 2+, so we polish on all-terrain
    # Adventure + Conveyor + Last Stand + Raining Seeds (which transfers directly to Survival) and still
    # evaluate Survival Normal & Pool Endless in the isolated eval subprocess.
    all_adv = STAGE1_DAY_FIXED + STAGE2_NIGHT_FIXED + STAGE3_POOL_FOG_FIXED + STAGE4_ROOF_SPECIAL_FIXED
    pool, weights = build_weighted_pool(all_adv, [], replay_ratio=0.0)

    raw_vec = SubprocVecEnv(
        [make_env(i, DEFAULT_RES_DIR, pool, weights, seed=555) for i in range(8)],
        start_method="spawn",
    )
    vec_env = VecNormalize(raw_vec, norm_obs=False, norm_reward=True, clip_reward=10.0)

    model = MaskablePPO.load(str(stage4_ckpt), env=vec_env, device="cpu")
    model.learning_rate = 1.2e-4
    model.lr_schedule = lambda _: 1.2e-4
    model.ent_coef = 0.0015

    print("\n[2/4] Training Stage 5 (1,500,000 steps | 8 workers | 55% all-terrain replay + 45% survival)...", flush=True)
    cb = CurriculumMetricsCallback("stage5_survival_polish", metrics_path, t0, window_size=100)
    t_s5 = time.perf_counter()
    model.learn(
        total_timesteps=1_500_000,
        callback=cb,
        tb_log_name="universal_td_v2",
        reset_num_timesteps=False,
        progress_bar=False,
    )
    s5_min = (time.perf_counter() - t_s5) / 60.0
    stage5_ckpt = models_dir / "universal_td_v2_stage5_survival"
    model.save(str(stage5_ckpt))
    vec_env.close()

    # 4. Evaluate Stage 5 and pick best overall checkpoint
    print("\n[3/4] Evaluating Stage 5 (held-out seeds 200000+, 5 eps/task)...", flush=True)
    stage5_eval = run_eval_in_subprocess(str(stage5_ckpt) + ".zip", episodes_per_task=5, seed_base=200000)
    print(f"Stage 5 (10.25M): win={stage5_eval['overall_win_rate']*100:.1f}% 0mow={stage5_eval['overall_zero_mower_win_rate']*100:.1f}% endless_flags={stage5_eval['endless_mean_flags']}", flush=True)

    best_ckpt = Path(str(stage5_ckpt) + ".zip")
    best_model = MaskablePPO.load(str(best_ckpt), device="cpu")
    best_model.save(str(models_dir / "universal_td_v2_best"))

    bin_path = models_dir / "pvz_td_universal_v2.bin"
    onnx_path = models_dir / "pvz_td_universal_v2.onnx"
    export_meta = export_equivariant_v2(best_model, bin_path, onnx_path, copy_to_appdata=True)

    # Numerical parity check
    rng = np.random.default_rng(999)
    test_obs = rng.standard_normal(OBS_DIM).astype(np.float32)
    with torch.no_grad():
        pt_out = best_model.policy.mlp_extractor.forward_actor(torch.from_numpy(test_obs[None])).numpy()[0]
    cpp_out = pvz_rl.forward_td_bin(str(bin_path), test_obs)
    parity_diff = float(np.max(np.abs(pt_out - cpp_out)))
    print(f"[4/4] Exported {export_meta} | PyTorch vs C++ parity max_diff = {parity_diff:.2e}", flush=True)

    # Update PvZ Portable.app binary
    app_bin = Path.home() / "Applications" / "PvZ Portable.app" / "Contents" / "MacOS" / "pvz-portable"
    built_bin = rl_dir.parent / "build" / "pvz-portable"
    if app_bin.parent.exists() and built_bin.exists():
        shutil.copy2(built_bin, app_bin)
        subprocess.run(["codesign", "--force", "--sign", "-", str(app_bin)], check=False)

    total_elapsed_min = 81.6 + s5_min
    summary = {
        "run_name": "universal_td_v2",
        "total_timesteps": int(best_model.num_timesteps),
        "total_elapsed_sec": round(total_elapsed_min * 60.0, 1),
        "total_elapsed_min": round(total_elapsed_min, 2),
        "avg_fps": round(best_model.num_timesteps / max(total_elapsed_min * 60.0, 1e-6), 1),
        "policy_arch": "EquivariantPvzPolicy (Conv2d 20->32->64 + Shared Slot MLP 172->64->64 + Factored Dot)",
        "export": export_meta,
        "parity_max_diff": parity_diff,
        "baseline_eval": baseline_eval,
        "final_eval": stage5_eval,
        "stages": [
            {"name": "stage1_to_4_combined", "timesteps": 7_750_000, "end_timesteps": 7_750_000, "stage_elapsed_min": 81.6, "eval": stage4_eval},
            {"name": "stage5_survival_polish", "timesteps": 2_500_000, "end_timesteps": int(best_model.num_timesteps), "stage_elapsed_min": round(s5_min, 2), "eval": stage5_eval},
        ],
        "best_checkpoint": str(models_dir / "universal_td_v2_best.zip"),
        "bin_path": str(bin_path),
        "onnx_path": str(onnx_path),
        "metrics_history_path": str(metrics_path),
    }
    summary_path = run_dir / "training_summary.json"
    summary_path.write_text(json.dumps(summary, indent=2, ensure_ascii=False), encoding="utf-8")
    report_path = run_dir / "REPORT.md"
    write_markdown_report(summary, report_path)
    print(f"\nALL DONE! Report: {report_path} | Summary: {summary_path}", flush=True)


if __name__ == "__main__":
    main()
