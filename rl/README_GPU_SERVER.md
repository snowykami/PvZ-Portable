# PvZ-Portable Linux GPU Server Training Guide (T4 / A10 / L20 / H20)

## 1. Quick Start on Ubuntu GPU Server (32-core + T4/A10/L20)

```bash
# 1. Install build & headless Xvfb/Mesa dependencies
sudo apt-get update && sudo apt-get install -y \
  cmake ninja-build build-essential pkg-config \
  xvfb libgl1-mesa-dri libegl1-mesa-dev \
  libpng-dev libjpeg-dev zlib1g-dev libopenmpt-dev

# (If SDL3 / SDL3_mixer are not in apt, install via vcpkg or build from source)

# 2. Setup Python environment with uv
cd rl
uv sync

# 3. Build headless pybind11 module (Release -O3)
cd ..
cmake -B build-rl -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_RL_MODULE=ON \
  -DENABLE_MCP=OFF \
  -DPython_EXECUTABLE="$PWD/rl/.venv/bin/python" \
  -Dpybind11_DIR="$($PWD/rl/.venv/bin/python -c 'import pybind11; print(pybind11.get_cmake_dir())')"
cmake --build build-rl --target pvz_rl -j $(nproc)

# 4. Put your legal PvZ game resources (main.pak + properties/ + images/ + reanim/ + particles/ + data/)
#    into a directory, e.g. ~/pvz_resources, and export PVZ_RES_DIR:
export PVZ_RES_DIR="$HOME/pvz_resources"

# 5. Start a virtual Xvfb display (required once for headless OpenGL init; zero rendering cost during RL)
Xvfb :99 -screen 0 800x600x24 &
export DISPLAY=:99
export LIBGL_ALWAYS_SOFTWARE=1

# 6. Run Pro BC Warm-Start + 30M-step Transformer MaskablePPO on GPU!
cd rl
uv run python train_pro_gpu.py \
  --res-dir "$PVZ_RES_DIR" \
  --n-envs 24 \
  --bc-steps 600000 \
  --bc-epochs 10 \
  --ppo-steps 30000000 \
  --device cuda \
  --run-name pvz_td_pro_v1
```

## 2. Outputs
- `rl/models/pvz_td_pro_v1.onnx`: Final ONNX policy (~5–8 MB) ready for Mac / Hugging Face.
- `rl/models/pvz_td_pro_v1_best.zip`: Best SB3 MaskablePPO checkpoint.
- `rl/runs/pvz_td_pro_v1/training_summary.json` & `metrics_history.jsonl`: Full stratified metrics.
- TensorBoard: `uv run tensorboard --logdir rl/runs`
