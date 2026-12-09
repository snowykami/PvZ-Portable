#include "RlAutoPlay.h"
#include "PvzRlFeatures.h"

#include "../LawnApp.h"
#include "../Lawn/Board.h"
#include "../Lawn/CursorObject.h"
#include "Common.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

namespace pvzp::rl
{

namespace
{

constexpr int kConv1Out = 32;
constexpr int kHidden = 64;
constexpr int kGDim = kHidden * 2 + kGlobalDim; // 152
constexpr int kSlotIn = kSlotFeatDim + kGDim;   // 172

uint32_t ComputeCrc32(const uint8_t* data, size_t len)
{
	uint32_t crc = 0xFFFFFFFFu;
	for (size_t i = 0; i < len; ++i)
	{
		crc ^= data[i];
		for (int b = 0; b < 8; ++b)
			crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
	}
	return ~crc;
}

struct EquivariantTdPolicy
{
	bool loaded = false;

	std::vector<float> conv1W;     // [32, 20, 3, 3]
	std::vector<float> conv1B;     // [32]
	std::vector<float> conv2W;     // [64, 32, 3, 3]
	std::vector<float> conv2B;     // [64]
	std::vector<float> slotFc1W;   // [64, 172]
	std::vector<float> slotFc1B;   // [64]
	std::vector<float> slotFc2W;   // [64, 64]
	std::vector<float> slotFc2B;   // [64]
	std::vector<float> waitW;      // [1, 152]
	std::vector<float> waitB;      // [1]
	std::vector<float> shovelW;    // [64, 152]
	std::vector<float> shovelB;    // [64]
	float shovelBias = -3.0f;
	std::vector<float> cobW;       // [64, 152]
	std::vector<float> cobB;       // [64]
	float cobBias = 0.0f;

	bool LoadFromFile(const std::filesystem::path& path)
	{
		std::ifstream f(path, std::ios::binary);
		if (!f) return false;

		char magic[4] = {};
		f.read(magic, 4);
		if (!f || std::memcmp(magic, "PVZR", 4) != 0) return false;

		uint32_t hdr[9] = {};
		f.read(reinterpret_cast<char*>(hdr), sizeof(hdr));
		if (!f) return false;

		const uint32_t formatVer = hdr[0];
		const uint32_t modelKind = hdr[1];
		const uint32_t obsVer = hdr[2];
		const uint32_t actVer = hdr[3];
		const uint32_t obsDim = hdr[4];
		const uint32_t actDim = hdr[5];
		const uint32_t schemaHash = hdr[6];
		const uint32_t payloadBytes = hdr[7];
		const uint32_t expectedCrc = hdr[8];

		if (formatVer != kPvzrFormatVersion ||
		    modelKind != static_cast<uint32_t>(ModelKind::TD_UNIVERSAL) ||
		    obsVer != kObsSchemaVersion ||
		    actVer != kActionSchemaVersion ||
		    obsDim != static_cast<uint32_t>(kTdObsDim) ||
		    actDim != static_cast<uint32_t>(kTdNumActions) ||
		    schemaHash != kTdSchemaHash)
		{
			return false;
		}

		const size_t expectedFloats =
			static_cast<size_t>(kConv1Out) * kGridChannels * 9 + kConv1Out +
			static_cast<size_t>(kHidden) * kConv1Out * 9 + kHidden +
			static_cast<size_t>(kHidden) * kSlotIn + kHidden +
			static_cast<size_t>(kHidden) * kHidden + kHidden +
			static_cast<size_t>(kGDim) + 1 +
			static_cast<size_t>(kHidden) * kGDim + kHidden + 1 +
			static_cast<size_t>(kHidden) * kGDim + kHidden + 1;

		if (payloadBytes != expectedFloats * sizeof(float))
			return false;

		std::vector<uint8_t> buf(payloadBytes);
		f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(payloadBytes));
		if (!f) return false;

		if (ComputeCrc32(buf.data(), buf.size()) != expectedCrc)
			return false;

		const float* ptr = reinterpret_cast<const float*>(buf.data());
		auto readVec = [&](std::vector<float>& dst, size_t n) {
			dst.assign(ptr, ptr + n);
			ptr += n;
		};

		readVec(conv1W, static_cast<size_t>(kConv1Out) * kGridChannels * 9);
		readVec(conv1B, kConv1Out);
		readVec(conv2W, static_cast<size_t>(kHidden) * kConv1Out * 9);
		readVec(conv2B, kHidden);
		readVec(slotFc1W, static_cast<size_t>(kHidden) * kSlotIn);
		readVec(slotFc1B, kHidden);
		readVec(slotFc2W, static_cast<size_t>(kHidden) * kHidden);
		readVec(slotFc2B, kHidden);
		readVec(waitW, kGDim);
		readVec(waitB, 1);
		readVec(shovelW, static_cast<size_t>(kHidden) * kGDim);
		readVec(shovelB, kHidden);
		shovelBias = *ptr++;
		readVec(cobW, static_cast<size_t>(kHidden) * kGDim);
		readVec(cobB, kHidden);
		cobBias = *ptr++;

		loaded = true;
		return true;
	}

	static void Conv2d3x3Pad1Relu(
		const float* in, int inC,
		const float* w, const float* b,
		float* out, int outC)
	{
		for (int oc = 0; oc < outC; ++oc)
		{
			const float bias = b[oc];
			float* outPlane = out + oc * kCells;
			for (int r = 0; r < kRows; ++r)
			{
				for (int c = 0; c < kCols; ++c)
				{
					float sum = bias;
					for (int ic = 0; ic < inC; ++ic)
					{
						const float* inPlane = in + ic * kCells;
						const float* kPtr = w + (oc * inC + ic) * 9;
						for (int kr = -1; kr <= 1; ++kr)
						{
							int rr = r + kr;
							if (rr < 0 || rr >= kRows) continue;
							for (int kc = -1; kc <= 1; ++kc)
							{
								int cc = c + kc;
								if (cc < 0 || cc >= kCols) continue;
								sum += inPlane[rr * kCols + cc] * kPtr[(kr + 1) * 3 + (kc + 1)];
							}
						}
					}
					outPlane[r * kCols + c] = sum > 0.0f ? sum : 0.0f;
				}
			}
		}
	}

	void Forward(const float* obs, float* outLogits) const
	{
		float c1[kConv1Out * kCells];
		float c2[kHidden * kCells];
		Conv2d3x3Pad1Relu(obs, kGridChannels, conv1W.data(), conv1B.data(), c1, kConv1Out);
		Conv2d3x3Pad1Relu(c1, kConv1Out, conv2W.data(), conv2B.data(), c2, kHidden);

		// Transpose c2 [64, 54] -> hCell [54, 64] & compute mean/max pool
		float hCell[kCells][kHidden];
		float g[kGDim];
		for (int h = 0; h < kHidden; ++h)
		{
			float sum = 0.0f;
			float mx = -std::numeric_limits<float>::infinity();
			const float* plane = c2 + h * kCells;
			for (int i = 0; i < kCells; ++i)
			{
				float v = plane[i];
				hCell[i][h] = v;
				sum += v;
				if (v > mx) mx = v;
			}
			g[h] = sum / static_cast<float>(kCells);
			g[kHidden + h] = mx;
		}
		const float* glob = obs + kGridDim + kSlotsDim;
		for (int i = 0; i < kGlobalDim; ++i)
			g[kHidden * 2 + i] = glob[i];

		// Wait logit
		float wSum = waitB[0];
		for (int i = 0; i < kGDim; ++i) wSum += waitW[i] * g[i];
		outLogits[0] = wSum;

		// Shared Slot Encoder + Plant dot product
		const float* slots = obs + kGridDim;
		for (int s = 0; s < kMaxSlots; ++s)
		{
			float slotIn[kSlotIn];
			for (int i = 0; i < kSlotFeatDim; ++i) slotIn[i] = slots[s * kSlotFeatDim + i];
			for (int i = 0; i < kGDim; ++i) slotIn[kSlotFeatDim + i] = g[i];

			float h1[kHidden];
			for (int o = 0; o < kHidden; ++o)
			{
				const float* wRow = slotFc1W.data() + o * kSlotIn;
				float sum = slotFc1B[o];
				for (int i = 0; i < kSlotIn; ++i) sum += wRow[i] * slotIn[i];
				h1[o] = sum > 0.0f ? sum : 0.0f;
			}
			float hSlot[kHidden];
			for (int o = 0; o < kHidden; ++o)
			{
				const float* wRow = slotFc2W.data() + o * kHidden;
				float sum = slotFc2B[o];
				for (int i = 0; i < kHidden; ++i) sum += wRow[i] * h1[i];
				hSlot[o] = sum;
			}

			float* outPlant = outLogits + kPlantActionsStart + s * kCells;
			for (int cell = 0; cell < kCells; ++cell)
			{
				float dot = 0.0f;
				for (int h = 0; h < kHidden; ++h) dot += hSlot[h] * hCell[cell][h];
				outPlant[cell] = dot / 8.0f;
			}
		}

		// Shovel logits
		float shovelQ[kHidden];
		for (int o = 0; o < kHidden; ++o)
		{
			const float* wRow = shovelW.data() + o * kGDim;
			float sum = shovelB[o];
			for (int i = 0; i < kGDim; ++i) sum += wRow[i] * g[i];
			shovelQ[o] = sum;
		}
		for (int cell = 0; cell < kCells; ++cell)
		{
			float dot = 0.0f;
			for (int h = 0; h < kHidden; ++h) dot += hCell[cell][h] * shovelQ[h];
			outLogits[kShovelActionsStart + cell] = dot / 8.0f + shovelBias;
		}

		// Cob logits
		float cobQ[kHidden];
		for (int o = 0; o < kHidden; ++o)
		{
			const float* wRow = cobW.data() + o * kGDim;
			float sum = cobB[o];
			for (int i = 0; i < kGDim; ++i) sum += wRow[i] * g[i];
			cobQ[o] = sum;
		}
		for (int cell = 0; cell < kCells; ++cell)
		{
			float dot = 0.0f;
			for (int h = 0; h < kHidden; ++h) dot += hCell[cell][h] * cobQ[h];
			outLogits[kCobActionsStart + cell] = dot / 8.0f + cobBias;
		}
	}

	int PredictMasked(const float* obs, const bool* mask) const
	{
		float logits[kTdNumActions];
		Forward(obs, logits);
		int bestAction = 0;
		float bestVal = -std::numeric_limits<float>::infinity();
		for (int a = 0; a < kTdNumActions; ++a)
		{
			if (!mask[a]) continue;
			if (logits[a] > bestVal)
			{
				bestVal = logits[a];
				bestAction = a;
			}
		}
		return bestAction;
	}
};

EquivariantTdPolicy gTdPolicy;
int gLastDecisionCounter = -1;
GameMode gLastUnsupportedMode = GameMode::NUM_GAME_MODES;

} // namespace

bool EnsurePolicyLoaded()
{
	if (gTdPolicy.loaded) return true;

	std::vector<std::filesystem::path> candidates;
	if (const char* envPath = std::getenv("PVZP_RL_MODEL"))
		candidates.emplace_back(envPath);
	if (const char* home = std::getenv("HOME"))
		candidates.emplace_back(std::filesystem::path(home) / "Library/Application Support/io.github.wszqkzqk/PvZPortable/pvz_td_universal_v2.bin");
	candidates.emplace_back("pvz_td_universal_v2.bin");
	candidates.emplace_back("rl/models/pvz_td_universal_v2.bin");
	candidates.emplace_back("../rl/models/pvz_td_universal_v2.bin");

	for (const auto& p : candidates)
	{
		if (std::filesystem::is_regular_file(p) && gTdPolicy.LoadFromFile(p))
			return true;
	}
	return false;
}

void ToggleAutoPlay(LawnApp* app)
{
	if (!app) return;
	Board* b = app->mBoard;
	ModeRoute route = RouteGameMode(app->mGameMode);

	if (!app->mRlAutoPlay)
	{
		if (route == ModeRoute::UNSUPPORTED)
		{
			if (b)
				b->DisplayAdvice("RL AI: This mode is not supported yet",
					MessageStyle::MESSAGE_STYLE_HINT_TALL_FAST, AdviceType::ADVICE_NONE);
			return;
		}
		if (route == ModeRoute::TD_UNIVERSAL && !EnsurePolicyLoaded())
		{
			if (b)
				b->DisplayAdvice("RL AI Model Not Found (pvz_td_universal_v2.bin)",
					MessageStyle::MESSAGE_STYLE_HINT_TALL_FAST, AdviceType::ADVICE_NONE);
			return;
		}
		app->mRlAutoPlay = true;
		gLastDecisionCounter = -1;
		gLastUnsupportedMode = GameMode::NUM_GAME_MODES;
		if (b)
		{
			std::string msg = std::string("RL AI [") + ModeRouteName(route) + "]: ON (F3 to toggle)";
			b->DisplayAdvice(msg, MessageStyle::MESSAGE_STYLE_HINT_TALL_FAST, AdviceType::ADVICE_NONE);
		}
	}
	else
	{
		app->mRlAutoPlay = false;
		if (b)
			b->DisplayAdvice("RL AI Auto-Play: OFF",
				MessageStyle::MESSAGE_STYLE_HINT_TALL_FAST, AdviceType::ADVICE_NONE);
	}
}

void TickAutoPlay(Board* b)
{
	if (!b || !b->mApp || !b->mApp->mRlAutoPlay) return;
	if (b->mPaused || b->mTimeStopCounter > 0 || b->mLevelAwardSpawned) return;
	if (b->mApp->GetDialogCount() > 0) return;

	ModeRoute route = RouteGameMode(b->mApp->mGameMode);
	if (route == ModeRoute::ZEN_GARDEN_RULE)
	{
		TickZenGardenRule(b->mApp, b);
		return;
	}
	if (route == ModeRoute::UNSUPPORTED)
	{
		if (gLastUnsupportedMode != b->mApp->mGameMode)
		{
			gLastUnsupportedMode = b->mApp->mGameMode;
			b->DisplayAdvice("RL AI: Current mode not supported yet (F3 off)",
				MessageStyle::MESSAGE_STYLE_HINT_TALL_FAST, AdviceType::ADVICE_NONE);
		}
		return;
	}

	if (b->mApp->mGameScene != GameScenes::SCENE_PLAYING) return;
	if (!EnsurePolicyLoaded()) return;

	// Auto-collect sun on every active tick
	AutoCollectResources(b, false);

	// Yield control if the human player is currently holding a plant/shovel/cob crosshair
	if (b->mCursorObject && b->mCursorObject->mCursorType != CursorType::CURSOR_TYPE_NORMAL)
		return;

	// Make at most one decision every 50 game ticks (0.5s), matching training frame_skip=50
	if (b->mMainCounter <= 0 || (b->mMainCounter % 50) != 0 || b->mMainCounter == gLastDecisionCounter)
		return;
	gLastDecisionCounter = b->mMainCounter;

	float obs[kTdObsDim];
	bool mask[kTdNumActions];
	ExtractTdObservation(b, obs);
	BuildTdActionMask(b, mask);

	int action = gTdPolicy.PredictMasked(obs, mask);
	ExecuteTdAction(b, action);
}

bool ForwardTdPolicyForTest(const std::string& binPath, const float* obs, float* outLogits)
{
	EquivariantTdPolicy tmp;
	if (!tmp.LoadFromFile(binPath)) return false;
	tmp.Forward(obs, outLogits);
	return true;
}

} // namespace pvzp::rl
