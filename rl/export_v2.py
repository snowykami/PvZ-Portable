"""Export EquivariantPvzPolicy to PVZR v2 binary (with CRC32 + schema hash) and ONNX."""

from __future__ import annotations

import shutil
import struct
import zlib
from pathlib import Path

import numpy as np
import onnx
import torch
from sb3_contrib import MaskablePPO

from equivariant_policy import (
    EquivariantPvzActorNet,
    NUM_ACTIONS,
    OBS_DIM,
)

PVZR_FORMAT_VERSION = 2
OBS_SCHEMA_VERSION = 2
ACTION_SCHEMA_VERSION = 2
TD_SCHEMA_HASH = 0x50565A32  # "PVZ2"
MODEL_KIND_TD_UNIVERSAL = 1


def export_equivariant_v2(
    model: MaskablePPO,
    out_bin: Path,
    out_onnx: Path,
    copy_to_appdata: bool = True,
) -> dict[str, float]:
    actor: EquivariantPvzActorNet = model.policy.mlp_extractor.actor_net
    actor = actor.to("cpu").eval()

    # 1. Serialize exact weight payload in deterministic order
    tensors = [
        actor.conv1.weight,
        actor.conv1.bias,
        actor.conv2.weight,
        actor.conv2.bias,
        actor.slot_fc1.weight,
        actor.slot_fc1.bias,
        actor.slot_fc2.weight,
        actor.slot_fc2.bias,
        actor.wait_head.weight,
        actor.wait_head.bias,
        actor.shovel_head.weight,
        actor.shovel_head.bias,
        actor.shovel_bias,
        actor.cob_head.weight,
        actor.cob_head.bias,
        actor.cob_bias,
    ]
    payload_parts = [t.detach().cpu().contiguous().numpy().astype(np.float32).tobytes() for t in tensors]
    payload = b"".join(payload_parts)
    crc32 = zlib.crc32(payload) & 0xFFFFFFFF

    out_bin.parent.mkdir(parents=True, exist_ok=True)
    with out_bin.open("wb") as f:
        # PVZR v2 Header (40 bytes):
        # magic[4], format_ver, model_kind, obs_ver, act_ver, obs_dim, act_dim, schema_hash, payload_bytes, crc32
        f.write(b"PVZR")
        f.write(
            struct.pack(
                "<IIIIIIIII",
                PVZR_FORMAT_VERSION,
                MODEL_KIND_TD_UNIVERSAL,
                OBS_SCHEMA_VERSION,
                ACTION_SCHEMA_VERSION,
                OBS_DIM,
                NUM_ACTIONS,
                TD_SCHEMA_HASH,
                len(payload),
                crc32,
            )
        )
        f.write(payload)

    # 2. Export ONNX with metadata props
    out_onnx.parent.mkdir(parents=True, exist_ok=True)
    dummy = torch.zeros((1, OBS_DIM), dtype=torch.float32)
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
    onnx_model = onnx.load(str(out_onnx))
    onnx.checker.check_model(onnx_model)
    for k, v in {
        "model_kind": "TD_UNIVERSAL",
        "obs_schema_version": str(OBS_SCHEMA_VERSION),
        "action_schema_version": str(ACTION_SCHEMA_VERSION),
        "schema_hash": hex(TD_SCHEMA_HASH),
        "obs_dim": str(OBS_DIM),
        "num_actions": str(NUM_ACTIONS),
    }.items():
        p = onnx_model.metadata_props.add()
        p.key = k
        p.value = v
    onnx.save(onnx_model, str(out_onnx))

    if copy_to_appdata:
        appdata = Path.home() / "Library" / "Application Support" / "io.github.wszqkzqk" / "PvZPortable"
        if appdata.exists():
            shutil.copy2(out_bin, appdata / "pvz_td_universal_v2.bin")

    return {
        "bin_kb": round(out_bin.stat().st_size / 1024.0, 1),
        "onnx_kb": round(out_onnx.stat().st_size / 1024.0, 1),
        "crc32": crc32,
    }
