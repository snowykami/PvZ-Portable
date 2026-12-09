"""Train a MaskablePPO agent on PvZ-Portable and record full metrics."""

from __future__ import annotations

import argparse
import json
import os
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
from stable_baselines3.common.vec_env import SubprocVecEnv

from pvz_env import DEFAULT_RES_DIR, PvzGymEnv


def mask_fn(env: gym.Env) -> np.ndarray:
    return env.unwrapped.action_masks()


def make_env(
    rank: int,
    res_dir: str,
    level: int,
    frame_skip: int,
    max_steps: int,
    seed: int,
):
    def _init():
        save_dir = f"/tmp/pvz_rl_worker_{os.getpid()}_{rank}"
        env = PvzGymEnv(
            res_dir=res_dir,
            save_dir=save_dir,
            level=level,
            frame_skip=frame_skip,
            max_steps=max_steps,
        )
        env = Monitor(env)
        env = ActionMasker(env, mask_fn)
        env.reset(seed=seed + rank * 1000)
        return env

    return _init


class PvzMetricsCallback(BaseCallback):
    """Logs PvZ-specific metrics to TensorBoard and a structured JSONL file."""

    def __init__(
        self,
        metrics_path: Path,
        best_model_path: Path,
        window_size: int = 100,
        verbose: int = 1,
    ) -> None:
        super().__init__(verbose)
        self.metrics_path = metrics_path
        self.best_model_path = best_model_path
        self.window_size = window_size
        self.recent_eps: deque[dict[str, Any]] = deque(maxlen=window_size)
        self.total_episodes = 0
        self.best_score = -1e9
        self.start_time = time.perf_counter()
        self.rollout_idx = 0

    def _on_step(self) -> bool:
        infos = self.locals.get("infos", [])
        for info in infos:
            summary = info.get("episode_summary")
            if summary is not None:
                self.recent_eps.append(summary)
                self.total_episodes += 1
        return True

    def _on_rollout_end(self) -> None:
        self.rollout_idx += 1
        if not self.recent_eps:
            return

        win_rate = float(np.mean([1.0 if e["won"] else 0.0 for e in self.recent_eps]))
        mean_rew = float(np.mean([e["reward"] for e in self.recent_eps]))
        mean_len = float(np.mean([e["steps"] for e in self.recent_eps]))
        mean_kills = float(np.mean([e["kills"] for e in self.recent_eps]))
        mean_mowers_lost = float(np.mean([e["mowers_lost"] for e in self.recent_eps]))
        mean_plants = float(np.mean([e["plants_placed"] for e in self.recent_eps]))
        mean_sunflowers = float(np.mean([e["sunflowers_placed"] for e in self.recent_eps]))
        elapsed = time.perf_counter() - self.start_time
        fps = self.num_timesteps / max(elapsed, 1e-6)

        self.logger.record("pvz/win_rate", win_rate)
        self.logger.record("pvz/mean_reward_100", mean_rew)
        self.logger.record("pvz/mean_mowers_lost", mean_mowers_lost)
        self.logger.record("pvz/mean_kills", mean_kills)
        self.logger.record("pvz/mean_plants_placed", mean_plants)
        self.logger.record("pvz/mean_sunflowers_placed", mean_sunflowers)
        self.logger.record("pvz/total_episodes", self.total_episodes)

        # Save best checkpoint based on rolling mean reward (after at least 20 episodes)
        if len(self.recent_eps) >= 20 and mean_rew > self.best_score:
            self.best_score = mean_rew
            self.model.save(str(self.best_model_path))

        record = {
            "rollout": self.rollout_idx,
            "timesteps": int(self.num_timesteps),
            "episodes": int(self.total_episodes),
            "elapsed_sec": round(elapsed, 2),
            "fps": round(fps, 1),
            "win_rate": round(win_rate, 4),
            "mean_reward": round(mean_rew, 3),
            "mean_steps": round(mean_len, 1),
            "mean_kills": round(mean_kills, 2),
            "mean_mowers_lost": round(mean_mowers_lost, 3),
            "mean_plants_placed": round(mean_plants, 2),
            "mean_sunflowers_placed": round(mean_sunflowers, 2),
        }
        with self.metrics_path.open("a", encoding="utf-8") as f:
            f.write(json.dumps(record, ensure_ascii=False) + "\n")

        if self.rollout_idx % 5 == 0:
            print(
                f"[Rollout {self.rollout_idx:3d} | Steps {self.num_timesteps:7d} | {elapsed:5.1f}s | {fps:6.0f} fps] "
                f"eps={self.total_episodes:4d} win={win_rate*100:5.1f}% rew={mean_rew:6.2f} "
                f"mowers_lost={mean_mowers_lost:.2f} sunflw={mean_sunflowers:.1f} plants={mean_plants:.1f}",
                flush=True,
            )


def export_policy_onnx(model: MaskablePPO, onnx_path: Path) -> None:
    """Export the trained actor (policy logits) network to ONNX for C++/HF deployment."""

    class ActorOnnxWrapper(torch.nn.Module):
        def __init__(self, policy: torch.nn.Module) -> None:
            super().__init__()
            self.features_extractor = policy.features_extractor
            self.mlp_extractor = policy.mlp_extractor
            self.action_net = policy.action_net

        def forward(self, obs: torch.Tensor) -> torch.Tensor:
            features = self.features_extractor(obs)
            latent_pi = self.mlp_extractor.forward_actor(features)
            return self.action_net(latent_pi)

    wrapper = ActorOnnxWrapper(model.policy).to("cpu").eval()
    obs_dim = int(model.observation_space.shape[0])
    dummy_obs = torch.zeros((1, obs_dim), dtype=torch.float32)
    torch.onnx.export(
        wrapper,
        dummy_obs,
        str(onnx_path),
        input_names=["obs"],
        output_names=["action_logits"],
        dynamic_axes={"obs": {0: "batch"}, "action_logits": {0: "batch"}},
        opset_version=17,
        dynamo=False,
    )


def evaluate_policy(
    model: MaskablePPO | None,
    env: PvzGymEnv,
    n_episodes: int = 30,
    seed: int = 10000,
) -> dict[str, Any]:
    """Evaluate either a random masked baseline (model=None) or a trained MaskablePPO model."""
    rng = np.random.default_rng(seed)
    results = []
    for ep in range(n_episodes):
        obs, info = env.reset(seed=seed + ep)
        while True:
            mask = env.action_masks()
            if model is None:
                valid = np.flatnonzero(mask)
                action = int(rng.choice(valid))
            else:
                action, _ = model.predict(obs, action_masks=mask, deterministic=True)
                action = int(action)
            obs, _, term, trunc, info = env.step(action)
            if term or trunc:
                results.append(info["episode_summary"])
                break

    return {
        "episodes": n_episodes,
        "win_rate": round(float(np.mean([1.0 if r["won"] else 0.0 for r in results])), 4),
        "mean_reward": round(float(np.mean([r["reward"] for r in results])), 3),
        "std_reward": round(float(np.std([r["reward"] for r in results])), 3),
        "mean_steps": round(float(np.mean([r["steps"] for r in results])), 1),
        "mean_kills": round(float(np.mean([r["kills"] for r in results])), 2),
        "mean_mowers_lost": round(float(np.mean([r["mowers_lost"] for r in results])), 3),
        "mean_plants_placed": round(float(np.mean([r["plants_placed"] for r in results])), 2),
        "mean_sunflowers_placed": round(float(np.mean([r["sunflowers_placed"] for r in results])), 2),
        "zero_mower_loss_rate": round(float(np.mean([1.0 if (r["won"] and r["mowers_lost"] == 0) else 0.0 for r in results])), 4),
    }


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--level", type=int, default=4, help="Adventure level (1..50, default 4 = 1-4)")
    parser.add_argument("--n-envs", type=int, default=8, help="Number of parallel headless workers")
    parser.add_argument("--total-timesteps", type=int, default=500_000, help="Total RL steps to train")
    parser.add_argument("--frame-skip", type=int, default=50, help="Game ticks per RL decision (50 = 0.5s)")
    parser.add_argument("--max-steps", type=int, default=800, help="Max RL steps per episode")
    parser.add_argument("--device", type=str, default="cpu", choices=["cpu", "mps", "auto"])
    parser.add_argument("--seed", type=int, default=42)
    parser.add_argument("--eval-episodes", type=int, default=30)
    parser.add_argument("--res-dir", type=str, default=DEFAULT_RES_DIR)
    parser.add_argument("--run-name", type=str, default="pvz_1_4_ppo")
    args = parser.parse_args()

    rl_dir = Path(__file__).resolve().parent
    run_dir = rl_dir / "runs" / args.run_name
    models_dir = rl_dir / "models"
    run_dir.mkdir(parents=True, exist_ok=True)
    models_dir.mkdir(parents=True, exist_ok=True)

    metrics_path = run_dir / "metrics_history.jsonl"
    if metrics_path.exists():
        metrics_path.unlink()

    best_model_path = models_dir / f"{args.run_name}_best"
    final_model_path = models_dir / f"{args.run_name}_final"
    onnx_path = models_dir / f"{args.run_name}_policy.onnx"

    print(f"=== PvZ-Portable MaskablePPO Training ===", flush=True)
    print(f"Level: 1-{args.level} | Workers: {args.n_envs} | Timesteps: {args.total_timesteps:,} | Device: {args.device}", flush=True)

    print(f"\n[1/4] Evaluating random masked baseline ({args.eval_episodes} episodes)...", flush=True)
    eval_env = PvzGymEnv(
        res_dir=args.res_dir,
        save_dir=f"/tmp/pvz_rl_eval_{os.getpid()}",
        level=args.level,
        frame_skip=args.frame_skip,
        max_steps=args.max_steps,
    )
    baseline_metrics = evaluate_policy(
        model=None,
        env=eval_env,
        n_episodes=args.eval_episodes,
        seed=20000,
    )
    print("Baseline:", json.dumps(baseline_metrics, ensure_ascii=False), flush=True)

    print(f"\n[2/4] Spawning {args.n_envs} parallel headless PvZ environments...", flush=True)
    vec_env = SubprocVecEnv(
        [
            make_env(i, args.res_dir, args.level, args.frame_skip, args.max_steps, args.seed)
            for i in range(args.n_envs)
        ],
        start_method="spawn",
    )

    model = MaskablePPO(
        "MlpPolicy",
        vec_env,
        learning_rate=3e-4,
        n_steps=512,
        batch_size=256,
        n_epochs=10,
        gamma=0.995,
        gae_lambda=0.95,
        clip_range=0.2,
        ent_coef=0.015,
        vf_coef=0.5,
        max_grad_norm=0.5,
        policy_kwargs=dict(net_arch=dict(pi=[256, 256], vf=[256, 256])),
        tensorboard_log=str(rl_dir / "runs"),
        device=args.device,
        seed=args.seed,
        verbose=0,
    )

    callback = PvzMetricsCallback(
        metrics_path=metrics_path,
        best_model_path=best_model_path,
        window_size=100,
    )

    print(f"\n[3/4] Training MaskablePPO...", flush=True)
    t_train_start = time.perf_counter()
    model.learn(
        total_timesteps=args.total_timesteps,
        callback=callback,
        tb_log_name=args.run_name,
        progress_bar=False,
    )
    train_elapsed = time.perf_counter() - t_train_start
    model.save(str(final_model_path))
    vec_env.close()

    # Load best checkpoint if available for final evaluation & ONNX export
    eval_model_path = Path(str(best_model_path) + ".zip")
    if eval_model_path.exists():
        eval_model = MaskablePPO.load(str(best_model_path), device="cpu")
        selected_ckpt = str(eval_model_path)
    else:
        eval_model = model
        selected_ckpt = str(final_model_path) + ".zip"

    print(f"\n[4/4] Evaluating trained model ({args.eval_episodes} deterministic episodes) & exporting ONNX...", flush=True)
    trained_metrics = evaluate_policy(
        model=eval_model,
        env=eval_env,
        n_episodes=args.eval_episodes,
        seed=20000,
    )
    print("Trained :", json.dumps(trained_metrics, ensure_ascii=False), flush=True)

    export_policy_onnx(eval_model, onnx_path)
    onnx_size_kb = round(onnx_path.stat().st_size / 1024.0, 1)

    summary = {
        "run_name": args.run_name,
        "level": args.level,
        "n_envs": args.n_envs,
        "total_timesteps": args.total_timesteps,
        "total_episodes": callback.total_episodes,
        "train_elapsed_sec": round(train_elapsed, 2),
        "avg_fps": round(args.total_timesteps / max(train_elapsed, 1e-6), 1),
        "device": args.device,
        "obs_dim": int(eval_model.observation_space.shape[0]),
        "num_actions": int(eval_model.action_space.n),
        "policy_arch": "MlpPolicy pi=[256,256] vf=[256,256]",
        "baseline_eval": baseline_metrics,
        "trained_eval": trained_metrics,
        "best_checkpoint": selected_ckpt,
        "final_checkpoint": str(final_model_path) + ".zip",
        "onnx_path": str(onnx_path),
        "onnx_size_kb": onnx_size_kb,
        "metrics_history_path": str(metrics_path),
    }

    summary_path = run_dir / "training_summary.json"
    summary_path.write_text(json.dumps(summary, indent=2, ensure_ascii=False), encoding="utf-8")
    print(f"\nDone! Summary saved to {summary_path} | ONNX ({onnx_size_kb} KB) saved to {onnx_path}", flush=True)


if __name__ == "__main__":
    main()
