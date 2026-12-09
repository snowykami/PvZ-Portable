"""GPU Server Pro Training Pipeline: BC Warm-Start (Human Expert) + Large-Scale MaskablePPO.

Designed for 32-core Linux GPU servers (T4 / A10 / L20 / H20).
1. Collects N transitions from zero-cheat human-style expert_policy.py across all 5 terrains + special TD modes.
2. Pretrains TransformerPvzPolicy via masked Behavior Cloning (BC) on CUDA so the agent starts with tidy economy & formations.
3. Fine-tunes with large-batch MaskablePPO (24-28 parallel workers, batch_size=4096) for 30M-50M steps.
4. Exports verified ONNX model + full stratified REPORT_PRO.md.
"""

from __future__ import annotations

import argparse
import json
import multiprocessing as mp
import os
import time
from pathlib import Path
from typing import Any

import numpy as np
import onnx
import torch
import torch.nn.functional as F
from sb3_contrib import MaskablePPO
from stable_baselines3.common.vec_env import SubprocVecEnv, VecNormalize

from equivariant_policy import NUM_ACTIONS, OBS_DIM
from expert_policy import expert_select_action
from pvz_universal_env import DEFAULT_RES_DIR, PvzUniversalEnv
from resume_stage5 import (
    EVAL_BUCKETS_FIXED,
    STAGE1_DAY_FIXED,
    STAGE2_NIGHT_FIXED,
    STAGE3_POOL_FOG_FIXED,
    STAGE4_ROOF_SPECIAL_FIXED,
)
from train_universal import CurriculumMetricsCallback, build_weighted_pool, make_env
from transformer_policy import TransformerPvzPolicy


ALL_PRO_TASKS = (
    STAGE1_DAY_FIXED
    + STAGE2_NIGHT_FIXED
    + STAGE3_POOL_FOG_FIXED
    + STAGE4_ROOF_SPECIAL_FIXED
)


def _bc_worker(args: tuple[int, str, int, int]) -> tuple[np.ndarray, np.ndarray, np.ndarray, dict[str, int]]:
    worker_id, res_dir, target_steps, seed = args
    rng = np.random.default_rng(seed)
    env = PvzUniversalEnv(
        res_dir=res_dir,
        save_dir=f"/tmp/pvz_bc_{os.getpid()}_{worker_id}",
        task_pool=ALL_PRO_TASKS,
        randomize_deck=True,
        unlock_all=True,
        frame_skip=50,
    )

    obs_list = np.empty((target_steps, OBS_DIM), dtype=np.float32)
    mask_list = np.empty((target_steps, NUM_ACTIONS), dtype=np.bool_)
    act_list = np.empty((target_steps,), dtype=np.int64)

    n = 0
    eps = 0
    wins = 0
    obs, _ = env.reset(seed=int(rng.integers(0, 2**31 - 1)))
    while n < target_steps:
        mask = env.action_masks()
        act = expert_select_action(obs, mask, rng=rng)
        obs_list[n] = obs
        mask_list[n] = mask
        act_list[n] = act
        n += 1
        obs, _, term, trunc, info = env.step(act)
        if term or trunc:
            eps += 1
            if info.get("won", False):
                wins += 1
            obs, _ = env.reset(seed=int(rng.integers(0, 2**31 - 1)))

    return obs_list, mask_list, act_list, {"episodes": eps, "wins": wins}


def collect_bc_dataset(
    res_dir: str,
    total_steps: int,
    n_workers: int,
    seed: int,
) -> tuple[np.ndarray, np.ndarray, np.ndarray, float]:
    per_worker = (total_steps + n_workers - 1) // n_workers
    ctx = mp.get_context("spawn")
    t0 = time.perf_counter()
    with ctx.Pool(processes=n_workers) as pool:
        results = pool.map(
            _bc_worker,
            [(i, res_dir, per_worker, seed + i * 1009) for i in range(n_workers)],
        )
    obs = np.concatenate([r[0] for r in results], axis=0)[:total_steps]
    masks = np.concatenate([r[1] for r in results], axis=0)[:total_steps]
    acts = np.concatenate([r[2] for r in results], axis=0)[:total_steps]
    total_eps = sum(r[3]["episodes"] for r in results)
    total_wins = sum(r[3]["wins"] for r in results)
    win_rate = total_wins / max(1, total_eps)
    dt = time.perf_counter() - t0
    print(
        f"[BC Data] Collected {len(obs):,} steps in {dt:.1f}s ({len(obs)/dt:.0f} steps/s) | "
        f"Expert win rate: {win_rate*100:.1f}% ({total_wins}/{total_eps})",
        flush=True,
    )
    return obs, masks, acts, win_rate


def pretrain_bc(
    model: MaskablePPO,
    obs: np.ndarray,
    masks: np.ndarray,
    acts: np.ndarray,
    epochs: int,
    batch_size: int,
    lr: float,
    device: torch.device,
) -> dict[str, float]:
    actor = model.policy.mlp_extractor.actor_net.to(device)
    actor.train()
    opt = torch.optim.AdamW(actor.parameters(), lr=lr, weight_decay=1e-4)
    sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, T_max=epochs)

    n = len(obs)
    rng = np.random.default_rng(42)
    last_loss = 0.0
    last_acc = 0.0
    t0 = time.perf_counter()

    for ep in range(1, epochs + 1):
        perm = rng.permutation(n)
        ep_loss = 0.0
        ep_correct = 0
        batches = 0
        for start in range(0, n, batch_size):
            idx = perm[start : start + batch_size]
            xb = torch.from_numpy(obs[idx]).to(device, non_blocking=True)
            mb = torch.from_numpy(masks[idx]).to(device, non_blocking=True)
            yb = torch.from_numpy(acts[idx]).to(device, non_blocking=True)

            logits = actor(xb)
            masked_logits = logits.masked_fill(~mb, -1e9)
            loss = F.cross_entropy(masked_logits, yb)

            opt.zero_grad(set_to_none=True)
            loss.backward()
            torch.nn.utils.clip_grad_norm_(actor.parameters(), 1.0)
            opt.step()

            ep_loss += float(loss.item())
            ep_correct += int((masked_logits.argmax(dim=-1) == yb).sum().item())
            batches += 1

        sched.step()
        last_loss = ep_loss / max(1, batches)
        last_acc = ep_correct / max(1, n)
        print(f"  [BC Epoch {ep:2d}/{epochs}] loss={last_loss:.4f} top1_acc={last_acc*100:.2f}%", flush=True)

    return {
        "bc_elapsed_sec": round(time.perf_counter() - t0, 1),
        "bc_final_loss": round(last_loss, 4),
        "bc_top1_acc": round(last_acc, 4),
    }


def evaluate_pro(
    model: MaskablePPO,
    res_dir: str,
    episodes_per_task: int = 5,
    seed_base: int = 300000,
) -> dict[str, Any]:
    env = PvzUniversalEnv(
        res_dir=res_dir,
        save_dir=f"/tmp/pvz_pro_eval_{os.getpid()}",
        randomize_deck=True,
        unlock_all=True,
        frame_skip=50,
    )
    buckets: dict[str, Any] = {}
    all_wins, all_0mow = [], []
    for b_idx, (bname, tasks) in enumerate(EVAL_BUCKETS_FIXED.items()):
        eps = []
        for t_idx, (gm, lvl, max_s) in enumerate(tasks):
            for ep in range(episodes_per_task):
                s = seed_base + b_idx * 1000 + t_idx * 100 + ep
                obs, info = env.reset(seed=s, options={"game_mode": gm, "level": lvl, "max_steps": max_s})
                while True:
                    act, _ = model.predict(obs, action_masks=env.action_masks(), deterministic=True)
                    obs, _, term, trunc, info = env.step(int(act))
                    if term or trunc:
                        eps.append(info["episode_summary"])
                        break
        wr = float(np.mean([1.0 if e["won"] else 0.0 for e in eps]))
        zm = float(np.mean([1.0 if (e["won"] and e["mowers_lost"] == 0) else 0.0 for e in eps]))
        ml = float(np.mean([e["mowers_lost"] for e in eps]))
        mf = float(np.mean([e["flags"] for e in eps]))
        xf = int(max(e["flags"] for e in eps))
        rw = float(np.mean([e["reward"] for e in eps]))
        buckets[bname] = {
            "episodes": len(eps),
            "win_rate": round(wr, 4),
            "zero_mower_win_rate": round(zm, 4),
            "mean_mowers_lost": round(ml, 3),
            "mean_flags": round(mf, 2),
            "max_flags": xf,
            "mean_reward": round(rw, 3),
        }
        if bname != "survival_endless_pool":
            all_wins.extend([1.0 if e["won"] else 0.0 for e in eps])
            all_0mow.extend([1.0 if (e["won"] and e["mowers_lost"] == 0) else 0.0 for e in eps])

    return {
        "overall_win_rate": round(float(np.mean(all_wins)), 4),
        "overall_zero_mower_win_rate": round(float(np.mean(all_0mow)), 4),
        "endless_mean_flags": buckets["survival_endless_pool"]["mean_flags"],
        "endless_max_flags": buckets["survival_endless_pool"]["max_flags"],
        "buckets": buckets,
    }


def export_pro_onnx(model: MaskablePPO, out_onnx: Path) -> float:
    actor = model.policy.mlp_extractor.actor_net.to("cpu").eval()
    dummy = torch.zeros((1, OBS_DIM), dtype=torch.float32)
    out_onnx.parent.mkdir(parents=True, exist_ok=True)
    torch.onnx.export(
        actor,
        dummy,
        str(out_onnx),
        input_names=["obs"],
        output_names=["action_logits"],
        dynamic_axes={"obs": {0: "batch"}, "action_logits": {0: "batch"}},
        opset_version=17,
        dynamo=False,
    )
    m = onnx.load(str(out_onnx))
    onnx.checker.check_model(m)
    return round(out_onnx.stat().st_size / 1024.0, 1)


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--res-dir", type=str, default=os.environ.get("PVZ_RES_DIR", DEFAULT_RES_DIR))
    parser.add_argument("--n-envs", type=int, default=24, help="Parallel headless workers (24-28 for 32-core CPU)")
    parser.add_argument("--bc-steps", type=int, default=600_000, help="Expert BC demonstration steps")
    parser.add_argument("--bc-epochs", type=int, default=10)
    parser.add_argument("--ppo-steps", type=int, default=30_000_000, help="Total PPO fine-tuning steps (30M-50M)")
    parser.add_argument("--device", type=str, default="cuda" if torch.cuda.is_available() else "cpu")
    parser.add_argument("--run-name", type=str, default="pvz_td_pro_v1")
    parser.add_argument("--seed", type=int, default=42)
    args = parser.parse_args()

    rl_dir = Path(__file__).resolve().parent
    run_dir = rl_dir / "runs" / args.run_name
    models_dir = rl_dir / "models"
    run_dir.mkdir(parents=True, exist_ok=True)
    models_dir.mkdir(parents=True, exist_ok=True)
    metrics_path = run_dir / "metrics_history.jsonl"
    if metrics_path.exists():
        metrics_path.unlink()

    device = torch.device(args.device)
    print(f"=== PvZ-Portable Pro GPU Training ({args.run_name}) ===", flush=True)
    print(f"Device: {device} | Workers: {args.n_envs} | BC: {args.bc_steps:,} | PPO: {args.ppo_steps:,}", flush=True)

    # 1. Collect BC demonstrations from human-style expert
    bc_obs, bc_masks, bc_acts, expert_wr = collect_bc_dataset(
        args.res_dir, args.bc_steps, args.n_envs, args.seed
    )

    # 2. Build vectorized training env + TransformerPvzPolicy
    pool, weights = build_weighted_pool(ALL_PRO_TASKS, [], 0.0)
    raw_vec = SubprocVecEnv(
        [make_env(i, args.res_dir, pool, weights, args.seed) for i in range(args.n_envs)],
        start_method="spawn",
    )
    vec_env = VecNormalize(raw_vec, norm_obs=False, norm_reward=True, clip_reward=10.0)

    model = MaskablePPO(
        TransformerPvzPolicy,
        vec_env,
        learning_rate=1.5e-4,
        n_steps=1024,
        batch_size=4096,
        n_epochs=5,
        gamma=0.997,
        gae_lambda=0.97,
        clip_range=0.2,
        ent_coef=0.002,
        vf_coef=0.5,
        max_grad_norm=0.5,
        tensorboard_log=str(rl_dir / "runs"),
        device=args.device,
        seed=args.seed,
        verbose=0,
    )

    # 3. Pretrain actor via Behavior Cloning
    print("\n[Phase A] Pretraining TransformerPvzPolicy via masked Behavior Cloning...", flush=True)
    bc_stats = pretrain_bc(model, bc_obs, bc_masks, bc_acts, args.bc_epochs, batch_size=2048, lr=5e-4, device=device)
    del bc_obs, bc_masks, bc_acts
    bc_ckpt = models_dir / f"{args.run_name}_bc"
    model.save(str(bc_ckpt))

    bc_eval = evaluate_pro(model, args.res_dir, episodes_per_task=4, seed_base=300000)
    print(
        f"[BC Eval] overall_win={bc_eval['overall_win_rate']*100:.1f}% "
        f"0mow={bc_eval['overall_zero_mower_win_rate']*100:.1f}% "
        f"endless_flags={bc_eval['endless_mean_flags']}",
        flush=True,
    )

    # 4. Large-scale PPO fine-tuning in 5M-step chunks with periodic eval & checkpointing
    print(f"\n[Phase B] Fine-tuning with MaskablePPO ({args.ppo_steps:,} steps)...", flush=True)
    t_ppo = time.perf_counter()
    chunk = 5_000_000
    best_score = bc_eval["overall_win_rate"] + 0.35 * bc_eval["overall_zero_mower_win_rate"]
    best_ckpt = models_dir / f"{args.run_name}_best"
    model.save(str(best_ckpt))

    trained = 0
    history = []
    while trained < args.ppo_steps:
        step_chunk = min(chunk, args.ppo_steps - trained)
        frac_rem = max(0.2, 1.0 - trained / max(1, args.ppo_steps))
        cur_lr = 1.5e-4 * frac_rem
        cur_ent = max(0.0005, 0.002 * frac_rem)
        model.learning_rate = cur_lr
        model.lr_schedule = lambda _, _lr=cur_lr: _lr
        model.ent_coef = cur_ent

        cb = CurriculumMetricsCallback(f"ppo_{trained//1_000_000}M", metrics_path, t_ppo, window_size=100)
        model.learn(
            total_timesteps=step_chunk,
            callback=cb,
            tb_log_name=args.run_name,
            reset_num_timesteps=(trained == 0),
            progress_bar=False,
        )
        trained += step_chunk
        ev = evaluate_pro(model, args.res_dir, episodes_per_task=4, seed_base=300000)
        score = ev["overall_win_rate"] + 0.35 * ev["overall_zero_mower_win_rate"] + 0.05 * min(ev["endless_mean_flags"], 10.0)
        if score > best_score:
            best_score = score
            model.save(str(best_ckpt))
            export_pro_onnx(model, models_dir / f"{args.run_name}.onnx")
        print(
            f"==> [{trained/1e6:.1f}M / {args.ppo_steps/1e6:.1f}M] eval_win={ev['overall_win_rate']*100:.1f}% "
            f"0mow={ev['overall_zero_mower_win_rate']*100:.1f}% endless_flags={ev['endless_mean_flags']} (best={best_score:.3f})",
            flush=True,
        )
        history.append({"timesteps": trained, "eval": ev, "score": round(score, 4)})

    vec_env.close()
    ppo_min = (time.perf_counter() - t_ppo) / 60.0

    best_model = MaskablePPO.load(str(best_ckpt), device="cpu")
    onnx_path = models_dir / f"{args.run_name}.onnx"
    onnx_kb = export_pro_onnx(best_model, onnx_path)
    final_eval = evaluate_pro(best_model, args.res_dir, episodes_per_task=6, seed_base=400000)

    summary = {
        "run_name": args.run_name,
        "device": str(device),
        "n_envs": args.n_envs,
        "expert_bc_win_rate": round(expert_wr, 4),
        "bc_stats": bc_stats,
        "bc_eval": bc_eval,
        "ppo_steps": args.ppo_steps,
        "ppo_elapsed_min": round(ppo_min, 2),
        "final_eval": final_eval,
        "checkpoints": history,
        "onnx_path": str(onnx_path),
        "onnx_kb": onnx_kb,
    }
    (run_dir / "training_summary.json").write_text(json.dumps(summary, indent=2, ensure_ascii=False), encoding="utf-8")
    print(f"\nALL DONE! Final win={final_eval['overall_win_rate']*100:.1f}% | ONNX ({onnx_kb} KB): {onnx_path}", flush=True)


if __name__ == "__main__":
    main()
