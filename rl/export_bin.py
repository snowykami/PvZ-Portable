"""Export a trained MaskablePPO MlpPolicy to a zero-dependency binary format for C++ inference."""

from __future__ import annotations

import shutil
import struct
from pathlib import Path

import numpy as np
import torch
from sb3_contrib import MaskablePPO


def export_mlp_bin(model_zip: Path, out_bin: Path) -> None:
    model = MaskablePPO.load(str(model_zip), device="cpu")
    layers: list[tuple[np.ndarray, np.ndarray, int]] = []

    # mlp_extractor.policy_net: [Linear, Tanh/ReLU, Linear, Tanh/ReLU, ...]
    net = list(model.policy.mlp_extractor.policy_net)
    i = 0
    while i < len(net):
        mod = net[i]
        if isinstance(mod, torch.nn.Linear):
            act = 0  # 0=none, 1=tanh, 2=relu
            if i + 1 < len(net):
                if isinstance(net[i + 1], torch.nn.Tanh):
                    act = 1
                elif isinstance(net[i + 1], torch.nn.ReLU):
                    act = 2
            w = mod.weight.detach().cpu().numpy().astype(np.float32)  # [out, in]
            b = mod.bias.detach().cpu().numpy().astype(np.float32)    # [out]
            layers.append((w, b, act))
        i += 1

    # action_net: Linear -> logits (no activation)
    an = model.policy.action_net
    w = an.weight.detach().cpu().numpy().astype(np.float32)
    b = an.bias.detach().cpu().numpy().astype(np.float32)
    layers.append((w, b, 0))

    out_bin.parent.mkdir(parents=True, exist_ok=True)
    with out_bin.open("wb") as f:
        # Magic "PVZR", version=1, num_layers
        f.write(b"PVZR")
        f.write(struct.pack("<II", 1, len(layers)))
        for w, b, act in layers:
            out_dim, in_dim = w.shape
            f.write(struct.pack("<III", in_dim, out_dim, act))
            f.write(w.tobytes(order="C"))
            f.write(b.tobytes(order="C"))

    print(f"Exported {len(layers)} layers to {out_bin} ({out_bin.stat().st_size / 1024:.1f} KB)")


if __name__ == "__main__":
    rl_dir = Path(__file__).resolve().parent
    src = rl_dir / "models" / "pvz_1_4_ppo_best.zip"
    dst = rl_dir / "models" / "pvz_1_4_policy.bin"
    export_mlp_bin(src, dst)
    appdata = Path.home() / "Library" / "Application Support" / "io.github.wszqkzqk" / "PvZPortable"
    if appdata.exists():
        target = appdata / "pvz_rl_policy.bin"
        shutil.copy2(dst, target)
        print(f"Copied weights to {target}")
