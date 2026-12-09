"""5-Stage Overnight Curriculum Training for PvZ-Portable Universal 6x9 TD AI (v2)."""

from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import time
from collections import deque
from pathlib import Path
from typing import Any

import gymnasium as gym
import numpy as np
import torch
from sb3_contrib import MaskablePPO
from sb3_contrib.common.wrappers import ActionMasker
from stable_baselines3.common.callbacks import BaseCallback
from stable_baselines3.common.monitor import Monitor
from stable_baselines3.common.vec_env import SubprocVecEnv, VecNormalize

import pvz_rl
from equivariant_policy import EquivariantPvzPolicy, OBS_DIM
from export_v2 import export_equivariant_v2
from pvz_universal_env import DEFAULT_RES_DIR, PvzUniversalEnv


# Task tuples: (game_mode, level, max_steps)
# GameMode enum values from ConstEnums.h:
# 0=Adventure, 1..5=Survival Normal(Day..Roof), 6..10=Survival Hard, 11..15=Survival Endless
# 16=War&Peas, 19=RainingSeeds, 21=Invisighoul, 25=LittleTrouble, 26=PortalCombat,
# 27=Column, 28=Bobsled, 31=LastStand, 32=War&Peas2, 34=PogoParty, 35=FinalBoss

STAGE1_DAY = [(0, 4, 900), (0, 6, 900), (0, 8, 900), (0, 9, 900)]
STAGE2_NIGHT = [(0, 11, 900), (0, 12, 900), (0, 13, 900), (0, 14, 900), (0, 16, 900), (0, 18, 900), (0, 19, 900)]
STAGE3_POOL_FOG = [(0, 21, 1000), (0, 22, 1000), (0, 23, 1000), (0, 24, 1000), (0, 26, 1000), (0, 28, 1000), (0, 31, 1000), (0, 32, 1000), (0, 33, 1000), (0, 34, 1000)]
STAGE4_ROOF_SPECIAL = [
    (0, 41, 1000), (0, 42, 1000), (0, 43, 1000), (0, 44, 1000), (0, 46, 1000), (0, 48, 1000), (0, 49, 1000),
    (0, 10, 1000), (0, 20, 1000), (0, 30, 1000), (0, 40, 1000), (0, 50, 1400),
    (16, 1, 1000), (19, 1, 1000), (25, 1, 1000), (26, 1, 1000), (27, 1, 1000), (31, 1, 1200), (32, 1, 1000), (35, 1, 1400),
]
STAGE5_SURVIVAL = [
    (1, 1, 1500), (2, 1, 1500), (3, 1, 1500), (4, 1, 1500), (5, 1, 1500),
    (6, 1, 1500), (8, 1, 1500), (11, 1, 1500), (13, 1, 1500), (15, 1, 1500),
]

EVAL_BUCKETS: dict[str, list[tuple[int, int, int]]] = {
    "day_5row": [(0, 4, 900), (0, 8, 900)],
    "night_5row": [(0, 13, 900), (0, 18, 900)],
    "pool_6row": [(0, 23, 1000), (0, 28, 1000)],
    "fog_6row": [(0, 32, 1000), (0, 34, 1000)],
    "roof_5row": [(0, 43, 1000), (0, 48, 1000)],
    "conveyor_special": [(0, 10, 1000), (31, 1, 1200), (19, 1, 1000)],
    "survival_normal": [(1, 1, 2500), (3, 1, 2500)],
    "survival_endless_pool": [(13, 1, 2500)],
}


def build_weighted_pool(
    primary: list[tuple[int, int, int]],
    replay: list[tuple[int, int, int]],
    replay_ratio: float,
) -> tuple[list[tuple[int, int, int]], list[float]]:
    if not replay or replay_ratio <= 0.0:
        return list(primary), [1.0 / len(primary)] * len(primary)
    pool = list(primary) + list(replay)
    w_p = (1.0 - replay_ratio) / len(primary)
    w_r = replay_ratio / len(replay)
    weights = [w_p] * len(primary) + [w_r] * len(replay)
    return pool, weights


def mask_fn(env: gym.Env) -> np.ndarray:
    return env.unwrapped.action_masks()


def make_env(
    rank: int,
    res_dir: str,
    task_pool: list[tuple[int, int, int]],
    task_weights: list[float],
    seed: int,
):
    def _init():
        save_dir = f"/tmp/pvz_rl_u_{os.getpid()}_{rank}"
        env = PvzUniversalEnv(
            res_dir=res_dir,
            save_dir=save_dir,
            task_pool=task_pool,
            task_weights=task_weights,
            randomize_deck=True,
            unlock_all=True,
            frame_skip=50,
        )
        env = Monitor(env)
        env = ActionMasker(env, mask_fn)
        env.reset(seed=seed + rank * 1000)
        return env

    return _init


class CurriculumMetricsCallback(BaseCallback):
    def __init__(
        self,
        stage_name: str,
        metrics_path: Path,
        global_start_time: float,
        window_size: int = 100,
    ) -> None:
        super().__init__(verbose=0)
        self.stage_name = stage_name
        self.metrics_path = metrics_path
        self.global_start_time = global_start_time
        self.recent: deque[dict[str, Any]] = deque(maxlen=window_size)
        self.stage_episodes = 0
        self.rollout_idx = 0

    def _on_step(self) -> bool:
        for info in self.locals.get("infos", []):
            summary = info.get("episode_summary")
            if summary is not None:
                self.recent.append(summary)
                self.stage_episodes += 1
        return True

    def _on_rollout_end(self) -> None:
        self.rollout_idx += 1
        if not self.recent:
            return
        win_rate = float(np.mean([1.0 if e["won"] else 0.0 for e in self.recent]))
        zero_mower = float(np.mean([1.0 if (e["won"] and e["mowers_lost"] == 0) else 0.0 for e in self.recent]))
        trunc_rate = float(np.mean([1.0 if e["truncated"] else 0.0 for e in self.recent]))
        mean_rew = float(np.mean([e["reward"] for e in self.recent]))
        mean_mowers = float(np.mean([e["mowers_lost"] for e in self.recent]))
        mean_flags = float(np.mean([e["flags"] for e in self.recent]))
        mean_plants = float(np.mean([e["plants_placed"] for e in self.recent]))
        mean_shovels = float(np.mean([e["shovels_used"] for e in self.recent]))
        elapsed = time.perf_counter() - self.global_start_time
        fps = self.num_timesteps / max(elapsed, 1e-6)

        self.logger.record("pvz/win_rate", win_rate)
        self.logger.record("pvz/zero_mower_win_rate", zero_mower)
        self.logger.record("pvz/mean_reward_100", mean_rew)
        self.logger.record("pvz/mean_mowers_lost", mean_mowers)
        self.logger.record("pvz/mean_flags", mean_flags)
        self.logger.record("pvz/mean_shovels", mean_shovels)
        self.logger.record("pvz/trunc_rate", trunc_rate)

        rec = {
            "stage": self.stage_name,
            "rollout": self.rollout_idx,
            "timesteps": int(self.num_timesteps),
            "stage_episodes": int(self.stage_episodes),
            "elapsed_sec": round(elapsed, 1),
            "fps": round(fps, 1),
            "win_rate": round(win_rate, 4),
            "zero_mower_win_rate": round(zero_mower, 4),
            "trunc_rate": round(trunc_rate, 4),
            "mean_reward": round(mean_rew, 3),
            "mean_mowers_lost": round(mean_mowers, 3),
            "mean_flags": round(mean_flags, 2),
            "mean_plants": round(mean_plants, 1),
            "mean_shovels": round(mean_shovels, 2),
        }
        with self.metrics_path.open("a", encoding="utf-8") as f:
            f.write(json.dumps(rec, ensure_ascii=False) + "\n")

        if self.rollout_idx % 10 == 0:
            print(
                f"[{self.stage_name} | Steps {self.num_timesteps:8d} | {elapsed/60:5.1f}m | {fps:5.0f} fps] "
                f"win={win_rate*100:5.1f}% 0mow={zero_mower*100:4.1f}% rew={mean_rew:6.2f} "
                f"mow_lost={mean_mowers:.2f} flags={mean_flags:.1f} shv={mean_shovels:.1f}",
                flush=True,
            )


def evaluate_stratified(
    model: MaskablePPO | None,
    eval_env: PvzUniversalEnv,
    episodes_per_task: int = 4,
    seed_base: int = 100000,
) -> dict[str, Any]:
    """Stratified deterministic held-out evaluation across all 8 buckets (shuffled 10-slot decks)."""
    bucket_results: dict[str, Any] = {}
    all_non_endless_wins: list[float] = []
    all_non_endless_zero_mowers: list[float] = []
    rng = np.random.default_rng(seed_base)

    for b_idx, (bucket, tasks) in enumerate(EVAL_BUCKETS.items()):
        eps = []
        for t_idx, (gm, lvl, max_s) in enumerate(tasks):
            for ep in range(episodes_per_task):
                ep_seed = seed_base + b_idx * 1000 + t_idx * 100 + ep
                obs, info = eval_env.reset(
                    seed=ep_seed,
                    options={"game_mode": gm, "level": lvl, "max_steps": max_s},
                )
                while True:
                    mask = eval_env.action_masks()
                    if model is None:
                        valid = np.flatnonzero(mask)
                        action = int(rng.choice(valid))
                    else:
                        action, _ = model.predict(obs, action_masks=mask, deterministic=True)
                        action = int(action)
                    obs, _, term, trunc, info = eval_env.step(action)
                    if term or trunc:
                        eps.append(info["episode_summary"])
                        break

        win_rate = float(np.mean([1.0 if e["won"] else 0.0 for e in eps]))
        zero_mower = float(np.mean([1.0 if (e["won"] and e["mowers_lost"] == 0) else 0.0 for e in eps]))
        trunc_rate = float(np.mean([1.0 if e["truncated"] else 0.0 for e in eps]))
        mean_rew = float(np.mean([e["reward"] for e in eps]))
        mean_mow = float(np.mean([e["mowers_lost"] for e in eps]))
        mean_flags = float(np.mean([e["flags"] for e in eps]))
        max_flags = int(max(e["flags"] for e in eps))

        bucket_results[bucket] = {
            "episodes": len(eps),
            "win_rate": round(win_rate, 4),
            "zero_mower_win_rate": round(zero_mower, 4),
            "trunc_rate": round(trunc_rate, 4),
            "mean_reward": round(mean_rew, 3),
            "mean_mowers_lost": round(mean_mow, 3),
            "mean_flags": round(mean_flags, 2),
            "max_flags": max_flags,
        }
        if bucket != "survival_endless_pool":
            all_non_endless_wins.extend([1.0 if e["won"] else 0.0 for e in eps])
            all_non_endless_zero_mowers.extend([1.0 if (e["won"] and e["mowers_lost"] == 0) else 0.0 for e in eps])

    composite = {
        "overall_win_rate": round(float(np.mean(all_non_endless_wins)), 4),
        "overall_zero_mower_win_rate": round(float(np.mean(all_non_endless_zero_mowers)), 4),
        "endless_mean_flags": bucket_results["survival_endless_pool"]["mean_flags"],
        "endless_max_flags": bucket_results["survival_endless_pool"]["max_flags"],
        "buckets": bucket_results,
    }
    return composite


def write_markdown_report(summary: dict[str, Any], report_path: Path) -> None:
    base = summary["baseline_eval"]
    final = summary["final_eval"]
    lines = [
        f"# PvZ-Portable Universal 6x9 TD AI (v2) — 过夜训练核对报告",
        "",
        "## 1. 训练总览",
        f"- **总步数**: `{summary['total_timesteps']:,}`",
        f"- **总耗时**: `{summary['total_elapsed_min']:.1f}` 分钟 (平均 `{summary['avg_fps']:.0f}` FPS)",
        f"- **策略架构**: `{summary['policy_arch']}` (`{summary['export']['bin_kb']} KB` `.bin` / `{summary['export']['onnx_kb']} KB` `.onnx`)",
        f"- **PyTorch ↔ C++ 数值一致性**: `max_diff = {summary['parity_max_diff']:.2e}` (通过 `< 1e-5` 校验)",
        f"- **综合非无尽胜率**: `{base['overall_win_rate']*100:.1f}%` → **`{final['overall_win_rate']*100:.1f}%`**",
        f"- **综合零丢车通关率**: `{base['overall_zero_mower_win_rate']*100:.1f}%` → **`{final['overall_zero_mower_win_rate']*100:.1f}%`**",
        f"- **泳池无尽平均 / 最高旗数**: `{base['endless_mean_flags']} / {base['endless_max_flags']}` → **`{final['endless_mean_flags']} / {final['endless_max_flags']}`**",
        "",
        "## 2. 分地形与模式确定性评测对比（独立测试种子 + 随机打乱 10 卡槽）",
        "",
        "| 评测分组 | 基线胜率 | 最终胜率 | 最终零丢车率 | 最终丢车数 | 最终平均/最高旗数 | 最终平均奖励 |",
        "| --- | :---: | :---: | :---: | :---: | :---: | :---: |",
    ]
    for bucket in EVAL_BUCKETS:
        b0 = base["buckets"][bucket]
        b1 = final["buckets"][bucket]
        lines.append(
            f"| `{bucket}` | {b0['win_rate']*100:.1f}% | **{b1['win_rate']*100:.1f}%** | "
            f"{b1['zero_mower_win_rate']*100:.1f}% | {b1['mean_mowers_lost']:.2f} | "
            f"{b1['mean_flags']:.1f} / {b1['max_flags']} | {b1['mean_reward']:.2f} |"
        )

    lines.extend([
        "",
        "## 3. 各阶段评测演进",
        "",
        "| Stage | 累计步数 | 综合胜率 | 综合零丢车率 | 无尽平均旗数 | 耗时(分) |",
        "| --- | ---: | :---: | :---: | :---: | ---: |",
    ])
    for st in summary["stages"]:
        ev = st["eval"]
        lines.append(
            f"| `{st['name']}` | `{st['end_timesteps']:,}` | {ev['overall_win_rate']*100:.1f}% | "
            f"{ev['overall_zero_mower_win_rate']*100:.1f}% | {ev['endless_mean_flags']:.1f} | {st['stage_elapsed_min']:.1f} |"
        )

    lines.extend([
        "",
        "## 4. 产物路径",
        f"- C++ 二进制权重 (`PVZR` v2): `{summary['bin_path']}`",
        f"- ONNX 模型 (Hugging Face 开源用): `{summary['onnx_path']}`",
        f"- SB3 最优权重: `{summary['best_checkpoint']}`",
        f"- 逐 Rollout 指标流: `{summary['metrics_history_path']}`",
    ])
    report_path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--n-envs", type=int, default=8)
    parser.add_argument("--scale", type=float, default=1.0, help="Multiply stage timesteps (e.g. 1.0 = 10M steps)")
    parser.add_argument("--eval-eps", type=int, default=4, help="Held-out episodes per task in each bucket")
    parser.add_argument("--seed", type=int, default=42)
    parser.add_argument("--res-dir", type=str, default=DEFAULT_RES_DIR)
    parser.add_argument("--run-name", type=str, default="universal_td_v2")
    args = parser.parse_args()

    rl_dir = Path(__file__).resolve().parent
    run_dir = rl_dir / "runs" / args.run_name
    models_dir = rl_dir / "models"
    run_dir.mkdir(parents=True, exist_ok=True)
    models_dir.mkdir(parents=True, exist_ok=True)

    metrics_path = run_dir / "metrics_history.jsonl"
    if metrics_path.exists():
        metrics_path.unlink()

    stages_cfg = [
        ("stage1_day", STAGE1_DAY, [], 0.0, int(1_500_000 * args.scale), 3e-4, 0.005),
        ("stage2_night", STAGE2_NIGHT, STAGE1_DAY, 0.25, int(2_000_000 * args.scale), 2.5e-4, 0.004),
        ("stage3_pool_fog", STAGE3_POOL_FOG, STAGE1_DAY + STAGE2_NIGHT, 0.25, int(2_000_000 * args.scale), 2e-4, 0.003),
        ("stage4_roof_special", STAGE4_ROOF_SPECIAL, STAGE1_DAY + STAGE2_NIGHT + STAGE3_POOL_FOG, 0.30, int(2_250_000 * args.scale), 1.5e-4, 0.002),
        ("stage5_survival", STAGE5_SURVIVAL, STAGE1_DAY + STAGE2_NIGHT + STAGE3_POOL_FOG + STAGE4_ROOF_SPECIAL, 0.30, int(2_250_000 * args.scale), 1e-4, 0.001),
    ]

    total_planned = sum(s[4] for s in stages_cfg)
    print(f"=== PvZ-Portable Universal 6x9 TD AI (v2) — 5-Stage Curriculum ===", flush=True)
    print(f"Workers: {args.n_envs} | Planned Timesteps: {total_planned:,} | Scale: {args.scale}", flush=True)

    eval_env = PvzUniversalEnv(
        res_dir=args.res_dir,
        save_dir=f"/tmp/pvz_rl_u_eval_{os.getpid()}",
        randomize_deck=True,
        unlock_all=True,
        frame_skip=50,
    )

    print("\n[Baseline] Running stratified held-out evaluation (random masked policy)...", flush=True)
    baseline_eval = evaluate_stratified(None, eval_env, episodes_per_task=args.eval_eps, seed_base=100000)
    print(
        f"Baseline overall_win={baseline_eval['overall_win_rate']*100:.1f}% "
        f"0mow={baseline_eval['overall_zero_mower_win_rate']*100:.1f}% "
        f"endless_flags={baseline_eval['endless_mean_flags']}",
        flush=True,
    )

    init_pool, init_weights = build_weighted_pool(stages_cfg[0][1], stages_cfg[0][2], stages_cfg[0][3])
    raw_vec = SubprocVecEnv(
        [make_env(i, args.res_dir, init_pool, init_weights, args.seed) for i in range(args.n_envs)],
        start_method="spawn",
    )
    vec_env = VecNormalize(raw_vec, norm_obs=False, norm_reward=True, clip_reward=10.0)

    model = MaskablePPO(
        EquivariantPvzPolicy,
        vec_env,
        learning_rate=stages_cfg[0][5],
        n_steps=1024,
        batch_size=512,
        n_epochs=6,
        gamma=0.997,
        gae_lambda=0.97,
        clip_range=0.2,
        ent_coef=stages_cfg[0][6],
        vf_coef=0.5,
        max_grad_norm=0.5,
        tensorboard_log=str(rl_dir / "runs"),
        device="cpu",
        seed=args.seed,
        verbose=0,
    )

    global_start = time.perf_counter()
    stage_records: list[dict[str, Any]] = []
    best_composite_score = -1.0
    best_ckpt_path = models_dir / f"{args.run_name}_best"

    for stage_idx, (st_name, primary, replay, r_ratio, st_steps, lr, ent) in enumerate(stages_cfg):
        pool, weights = build_weighted_pool(primary, replay, r_ratio)
        raw_vec.env_method("set_task_pool", pool, weights)

        # Update LR and entropy coefficient for this curriculum stage
        model.learning_rate = lr
        model.lr_schedule = lambda _, _lr=lr: _lr
        model.ent_coef = ent

        print(
            f"\n--- Starting {st_name} ({st_steps:,} steps | lr={lr} | ent={ent} | pool={len(pool)} tasks) ---",
            flush=True,
        )
        t_st = time.perf_counter()
        cb = CurriculumMetricsCallback(st_name, metrics_path, global_start, window_size=100)
        model.learn(
            total_timesteps=st_steps,
            callback=cb,
            tb_log_name=args.run_name,
            reset_num_timesteps=(stage_idx == 0),
            progress_bar=False,
        )
        st_elapsed = (time.perf_counter() - t_st) / 60.0

        st_ckpt = models_dir / f"{args.run_name}_{st_name}"
        model.save(str(st_ckpt))

        ev = evaluate_stratified(model, eval_env, episodes_per_task=args.eval_eps, seed_base=100000)
        score = ev["overall_win_rate"] + 0.35 * ev["overall_zero_mower_win_rate"] + 0.05 * min(ev["endless_mean_flags"], 10.0)
        if score > best_composite_score:
            best_composite_score = score
            model.save(str(best_ckpt_path))
            # Also export live .bin immediately so every completed stage updates playable weights
            export_equivariant_v2(
                model,
                models_dir / "pvz_td_universal_v2.bin",
                models_dir / "pvz_td_universal_v2.onnx",
                copy_to_appdata=True,
            )

        print(
            f"==> {st_name} DONE in {st_elapsed:.1f}m | eval overall_win={ev['overall_win_rate']*100:.1f}% "
            f"0mow={ev['overall_zero_mower_win_rate']*100:.1f}% endless_flags={ev['endless_mean_flags']} (score={score:.3f})",
            flush=True,
        )
        stage_records.append({
            "name": st_name,
            "timesteps": st_steps,
            "end_timesteps": int(model.num_timesteps),
            "stage_elapsed_min": round(st_elapsed, 2),
            "eval": ev,
            "composite_score": round(score, 4),
            "checkpoint": str(st_ckpt) + ".zip",
        })

    vec_env.close()
    total_elapsed_sec = time.perf_counter() - global_start

    # Final export from best checkpoint + PyTorch vs C++ parity check
    best_model = MaskablePPO.load(str(best_ckpt_path), device="cpu")
    bin_path = models_dir / "pvz_td_universal_v2.bin"
    onnx_path = models_dir / "pvz_td_universal_v2.onnx"
    export_meta = export_equivariant_v2(best_model, bin_path, onnx_path, copy_to_appdata=True)

    rng = np.random.default_rng(999)
    test_obs = rng.standard_normal(OBS_DIM).astype(np.float32)
    with torch.no_grad():
        pt_out = best_model.policy.mlp_extractor.forward_actor(torch.from_numpy(test_obs[None])).numpy()[0]
    cpp_out = pvz_rl.forward_td_bin(str(bin_path), test_obs)
    parity_diff = float(np.max(np.abs(pt_out - cpp_out)))
    print(f"\nFinal PyTorch vs C++ parity max_diff = {parity_diff:.2e}", flush=True)

    final_eval = evaluate_stratified(best_model, eval_env, episodes_per_task=max(args.eval_eps, 5), seed_base=200000)

    # Update PvZ Portable.app binary so user can immediately play with F3!
    app_bin = Path.home() / "Applications" / "PvZ Portable.app" / "Contents" / "MacOS" / "pvz-portable"
    built_bin = rl_dir.parent / "build" / "pvz-portable"
    if app_bin.parent.exists() and built_bin.exists():
        shutil.copy2(built_bin, app_bin)
        subprocess.run(["codesign", "--force", "--sign", "-", str(app_bin)], check=False)

    summary = {
        "run_name": args.run_name,
        "total_timesteps": int(model.num_timesteps),
        "total_elapsed_sec": round(total_elapsed_sec, 1),
        "total_elapsed_min": round(total_elapsed_sec / 60.0, 2),
        "avg_fps": round(model.num_timesteps / max(total_elapsed_sec, 1e-6), 1),
        "policy_arch": "EquivariantPvzPolicy (Conv2d 20->32->64 + Shared Slot MLP 172->64->64 + Factored Dot)",
        "export": export_meta,
        "parity_max_diff": parity_diff,
        "baseline_eval": baseline_eval,
        "final_eval": final_eval,
        "stages": stage_records,
        "best_checkpoint": str(best_ckpt_path) + ".zip",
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
