#include "PvzRlFeatures.h"

#include "../LawnApp.h"
#include "../GameConstants.h"
#include "../Lawn/Board.h"
#include "../Lawn/Challenge.h"
#include "../Lawn/Coin.h"
#include "../Lawn/CursorObject.h"
#include "../Lawn/GridItem.h"
#include "../Lawn/LawnMower.h"
#include "../Lawn/Plant.h"
#include "../Lawn/SeedPacket.h"
#include "../Lawn/Zombie.h"
#include "../Lawn/Widget/GameButton.h"
#include "widget/WidgetManager.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace pvzp::rl
{

ModeRoute RouteGameMode(GameMode mode)
{
	switch (mode)
	{
	case GameMode::GAMEMODE_CHALLENGE_ZEN_GARDEN:
	case GameMode::GAMEMODE_TREE_OF_WISDOM:
		return ModeRoute::ZEN_GARDEN_RULE;

	case GameMode::GAMEMODE_CHALLENGE_WALLNUT_BOWLING:
	case GameMode::GAMEMODE_CHALLENGE_WALLNUT_BOWLING_2:
	case GameMode::GAMEMODE_CHALLENGE_SLOT_MACHINE:
	case GameMode::GAMEMODE_CHALLENGE_BEGHOULED:
	case GameMode::GAMEMODE_CHALLENGE_BEGHOULED_TWIST:
	case GameMode::GAMEMODE_CHALLENGE_ZOMBIQUARIUM:
	case GameMode::GAMEMODE_CHALLENGE_WHACK_A_ZOMBIE:
	case GameMode::GAMEMODE_CHALLENGE_SQUIRREL:
	case GameMode::GAMEMODE_SCARY_POTTER_1:
	case GameMode::GAMEMODE_SCARY_POTTER_2:
	case GameMode::GAMEMODE_SCARY_POTTER_3:
	case GameMode::GAMEMODE_SCARY_POTTER_4:
	case GameMode::GAMEMODE_SCARY_POTTER_5:
	case GameMode::GAMEMODE_SCARY_POTTER_6:
	case GameMode::GAMEMODE_SCARY_POTTER_7:
	case GameMode::GAMEMODE_SCARY_POTTER_8:
	case GameMode::GAMEMODE_SCARY_POTTER_9:
	case GameMode::GAMEMODE_SCARY_POTTER_ENDLESS:
	case GameMode::GAMEMODE_PUZZLE_I_ZOMBIE_1:
	case GameMode::GAMEMODE_PUZZLE_I_ZOMBIE_2:
	case GameMode::GAMEMODE_PUZZLE_I_ZOMBIE_3:
	case GameMode::GAMEMODE_PUZZLE_I_ZOMBIE_4:
	case GameMode::GAMEMODE_PUZZLE_I_ZOMBIE_5:
	case GameMode::GAMEMODE_PUZZLE_I_ZOMBIE_6:
	case GameMode::GAMEMODE_PUZZLE_I_ZOMBIE_7:
	case GameMode::GAMEMODE_PUZZLE_I_ZOMBIE_8:
	case GameMode::GAMEMODE_PUZZLE_I_ZOMBIE_9:
	case GameMode::GAMEMODE_PUZZLE_I_ZOMBIE_ENDLESS:
	case GameMode::GAMEMODE_UPSELL:
	case GameMode::GAMEMODE_INTRO:
		return ModeRoute::UNSUPPORTED;

	default:
		return ModeRoute::TD_UNIVERSAL;
	}
}

const char* ModeRouteName(ModeRoute route)
{
	switch (route)
	{
	case ModeRoute::TD_UNIVERSAL: return "TD_UNIVERSAL";
	case ModeRoute::ZEN_GARDEN_RULE: return "ZEN_RULE";
	default: return "UNSUPPORTED";
	}
}

bool IsLiveEnemyZombie(const Zombie* z)
{
	if (!z || z->mDead || z->mMindControlled) return false;
	if (z->mZombiePhase == ZombiePhase::PHASE_ZOMBIE_DYING ||
	    z->mZombiePhase == ZombiePhase::PHASE_ZOMBIE_BURNED ||
	    z->mZombiePhase == ZombiePhase::PHASE_ZOMBIE_MOWERED)
		return false;
	return true;
}

int ZombieTotalHp(const Zombie* z)
{
	return std::max(0, z->mBodyHealth) + std::max(0, z->mHelmHealth) + std::max(0, z->mShieldHealth);
}

bool IsSunflowerType(SeedType st)
{
	return st == SeedType::SEED_SUNFLOWER || st == SeedType::SEED_TWINSUNFLOWER || st == SeedType::SEED_SUNSHROOM;
}

bool IsDefensiveType(SeedType st)
{
	return st == SeedType::SEED_WALLNUT || st == SeedType::SEED_TALLNUT || st == SeedType::SEED_GARLIC;
}

bool IsInstantType(SeedType st)
{
	return st == SeedType::SEED_CHERRYBOMB || st == SeedType::SEED_POTATOMINE ||
	       st == SeedType::SEED_JALAPENO || st == SeedType::SEED_SQUASH ||
	       st == SeedType::SEED_DOOMSHROOM || st == SeedType::SEED_ICESHROOM ||
	       st == SeedType::SEED_TANGLEKELP || st == SeedType::SEED_BLOVER;
}

bool IsNocturnalMushroom(SeedType st)
{
	return st == SeedType::SEED_PUFFSHROOM || st == SeedType::SEED_SUNSHROOM ||
	       st == SeedType::SEED_FUMESHROOM || st == SeedType::SEED_HYPNOSHROOM ||
	       st == SeedType::SEED_SCAREDYSHROOM || st == SeedType::SEED_ICESHROOM ||
	       st == SeedType::SEED_DOOMSHROOM || st == SeedType::SEED_SEASHROOM ||
	       st == SeedType::SEED_MAGNETSHROOM || st == SeedType::SEED_GLOOMSHROOM;
}

namespace
{

bool IsStraightShooter(SeedType st)
{
	return st == SeedType::SEED_PEASHOOTER || st == SeedType::SEED_SNOWPEA ||
	       st == SeedType::SEED_REPEATER || st == SeedType::SEED_THREEPEATER ||
	       st == SeedType::SEED_SPLITPEA || st == SeedType::SEED_STARFRUIT ||
	       st == SeedType::SEED_GATLINGPEA || st == SeedType::SEED_CACTUS ||
	       st == SeedType::SEED_FUMESHROOM || st == SeedType::SEED_PUFFSHROOM ||
	       st == SeedType::SEED_SCAREDYSHROOM || st == SeedType::SEED_SEASHROOM ||
	       st == SeedType::SEED_GLOOMSHROOM || st == SeedType::SEED_CHOMPER;
}

bool IsLobberType(SeedType st)
{
	return st == SeedType::SEED_CABBAGEPULT || st == SeedType::SEED_KERNELPULT ||
	       st == SeedType::SEED_MELONPULT || st == SeedType::SEED_WINTERMELON ||
	       st == SeedType::SEED_CATTAIL || st == SeedType::SEED_COBCANNON;
}

bool IsChillOrSlowType(SeedType st)
{
	return st == SeedType::SEED_SNOWPEA || st == SeedType::SEED_WINTERMELON ||
	       st == SeedType::SEED_KERNELPULT || st == SeedType::SEED_ICESHROOM;
}

bool IsAntiAirType(SeedType st)
{
	return st == SeedType::SEED_BLOVER || st == SeedType::SEED_CACTUS ||
	       st == SeedType::SEED_CATTAIL || st == SeedType::SEED_UMBRELLA;
}

bool IsAntiDiggerType(SeedType st)
{
	return st == SeedType::SEED_SPLITPEA || st == SeedType::SEED_STARFRUIT ||
	       st == SeedType::SEED_GLOOMSHROOM || st == SeedType::SEED_CATTAIL ||
	       st == SeedType::SEED_MAGNETSHROOM;
}

bool IsAntiIceType(SeedType st)
{
	return st == SeedType::SEED_SPIKEWEED || st == SeedType::SEED_SPIKEROCK ||
	       st == SeedType::SEED_JALAPENO;
}

bool IsUpgradePlant(SeedType st)
{
	return st >= SeedType::SEED_GATLINGPEA && st <= SeedType::SEED_COBCANNON;
}

bool IsFlyingOrJumperZombie(ZombieType zt)
{
	return zt == ZombieType::ZOMBIE_BALLOON || zt == ZombieType::ZOMBIE_POLEVAULTER ||
	       zt == ZombieType::ZOMBIE_DOLPHIN_RIDER || zt == ZombieType::ZOMBIE_POGO ||
	       zt == ZombieType::ZOMBIE_BUNGEE;
}

bool IsCrusherOrHeavyZombie(ZombieType zt)
{
	return zt == ZombieType::ZOMBIE_GARGANTUAR || zt == ZombieType::ZOMBIE_REDEYE_GARGANTUAR ||
	       zt == ZombieType::ZOMBIE_ZAMBONI || zt == ZombieType::ZOMBIE_CATAPULT ||
	       zt == ZombieType::ZOMBIE_PAIL || zt == ZombieType::ZOMBIE_FOOTBALL ||
	       zt == ZombieType::ZOMBIE_DOOR || zt == ZombieType::ZOMBIE_DIGGER ||
	       zt == ZombieType::ZOMBIE_BOSS || zt == ZombieType::ZOMBIE_LADDER;
}

struct VirtualSlot
{
	bool valid = false;
	bool ready = false;
	bool affordable = false;
	float cooldown = 0.0f;
	int cost = 0;
	SeedType seed = SeedType::SEED_NONE;
	int bankSlot = -1;
	Coin* usableCoin = nullptr;
};

void GatherVirtualSlots(Board* b, VirtualSlot slots[kMaxSlots])
{
	for (int s = 0; s < kMaxSlots; ++s) slots[s] = VirtualSlot{};
	if (!b) return;

	if (b->mApp && b->mApp->mGameMode == GameMode::GAMEMODE_CHALLENGE_RAINING_SEEDS)
	{
		int idx = 0;
		for (Coin* c : b->mCoins)
		{
			if (idx >= kMaxSlots) break;
			if (!c || c->mDead || c->mIsBeingCollected) continue;
			if (c->mType != CoinType::COIN_USABLE_SEED_PACKET) continue;
			if (c->mUsableSeedType == SeedType::SEED_NONE) continue;
			slots[idx].valid = true;
			slots[idx].ready = true;
			slots[idx].affordable = true;
			slots[idx].cooldown = 1.0f;
			slots[idx].cost = 0;
			slots[idx].seed = c->mUsableSeedType;
			slots[idx].usableCoin = c;
			++idx;
		}
		return;
	}

	if (!b->mSeedBank) return;
	bool isConveyor = b->HasConveyorBeltSeedBank();
	int numSlots = std::min(b->mSeedBank->mNumPackets, kMaxSlots);
	for (int s = 0; s < numSlots; ++s)
	{
		const SeedPacket& sp = b->mSeedBank->mSeedPackets[s];
		if (sp.mPacketType == SeedType::SEED_NONE) continue;
		SeedType eff = (sp.mPacketType == SeedType::SEED_IMITATER && sp.mImitaterType != SeedType::SEED_NONE)
			? sp.mImitaterType : sp.mPacketType;
		int cost = isConveyor ? 0 : b->GetCurrentPlantCost(sp.mPacketType, sp.mImitaterType);
		bool ready = sp.mActive;
		bool affordable = isConveyor || b->CanTakeSunMoney(cost);
		float cd = (sp.mActive || sp.mRefreshTime <= 0)
			? 1.0f
			: std::clamp(static_cast<float>(sp.mRefreshCounter) / static_cast<float>(sp.mRefreshTime), 0.0f, 1.0f);

		slots[s].valid = true;
		slots[s].ready = ready;
		slots[s].affordable = affordable;
		slots[s].cooldown = cd;
		slots[s].cost = cost;
		slots[s].seed = eff;
		slots[s].bankSlot = s;
	}
}

Plant* FindReadyCobCannon(Board* b)
{
	if (!b) return nullptr;
	for (Plant* p : b->mPlants)
	{
		if (p && !p->mDead && p->mSeedType == SeedType::SEED_COBCANNON &&
		    p->mState == PlantState::STATE_COBCANNON_READY)
			return p;
	}
	return nullptr;
}

bool IsLastStandSetup(Board* b)
{
	if (!b || !b->mApp || !b->mChallenge || !b->mStoreButton) return false;
	return b->mApp->mGameMode == GameMode::GAMEMODE_CHALLENGE_LAST_STAND &&
	       b->mChallenge->mChallengeState == ChallengeState::STATECHALLENGE_NORMAL &&
	       !b->mStoreButton->mBtnNoDraw;
}

} // namespace

int NumActiveRows(Board* b)
{
	if (!b) return 5;
	return b->StageHas6Rows() ? 6 : 5;
}

int CountSafeSunflowers(Board* b)
{
	if (!b) return 0;
	int cnt = 0;
	for (Plant* p : b->mPlants)
	{
		if (p && !p->mDead && IsSunflowerType(p->mSeedType) && p->mPlantCol <= 3)
			++cnt;
	}
	return cnt;
}

int CountReadyMowers(Board* b)
{
	if (!b) return 0;
	int cnt = 0;
	for (LawnMower* m : b->mLawnMowers)
	{
		if (m && !m->mDead && m->mMowerState == LawnMowerState::MOWER_READY)
			++cnt;
	}
	return cnt;
}

int CountNonInstantPlants(Board* b)
{
	if (!b) return 0;
	int cnt = 0;
	for (Plant* p : b->mPlants)
	{
		if (p && !p->mDead && !IsInstantType(p->mSeedType))
			++cnt;
	}
	return cnt;
}

void AutoCollectResources(Board* b, bool collectAllCoins)
{
	if (!b) return;
	for (Coin* c : b->mCoins)
	{
		if (!c || c->mDead || c->mIsBeingCollected) continue;
		if (c->mType == CoinType::COIN_SUN ||
		    c->mType == CoinType::COIN_SMALLSUN ||
		    c->mType == CoinType::COIN_LARGESUN)
		{
			c->Collect();
		}
		else if (collectAllCoins &&
		         (c->mType == CoinType::COIN_SILVER ||
		          c->mType == CoinType::COIN_GOLD ||
		          c->mType == CoinType::COIN_DIAMOND))
		{
			c->Collect();
		}
	}
}

void ExtractTdObservation(Board* b, float* outObs)
{
	std::memset(outObs, 0, sizeof(float) * kTdObsDim);
	if (!b) return;

	auto gridAt = [outObs](int ch, int r, int c) -> float& {
		return outObs[ch * kCells + r * kCols + c];
	};

	const int activeRows = NumActiveRows(b);
	const bool isRoof = b->StageHasRoof();
	const bool hasFog = b->StageHasFog();

	// 1. Grid coordinates & terrain
	for (int r = 0; r < kRows; ++r)
	{
		for (int c = 0; c < kCols; ++c)
		{
			gridAt(0, r, c) = static_cast<float>(r) / 5.0f;
			gridAt(1, r, c) = static_cast<float>(c) / 8.0f;
			if (r >= activeRows) continue;

			GridSquareType sq = b->mGridSquareType[c][r];
			if (sq == GridSquareType::GRIDSQUARE_GRASS) gridAt(2, r, c) = 1.0f;
			if (sq == GridSquareType::GRIDSQUARE_POOL) gridAt(3, r, c) = 1.0f;
			if (isRoof) gridAt(4, r, c) = 1.0f;

			// Ice trail check
			if (b->mIceMinX[r] < BOARD_WIDTH && b->GridToPixelX(c, r) + 40 >= b->mIceMinX[r])
				gridAt(5, r, c) = 1.0f;

			if (hasFog && c >= 4 && b->mFogBlownCountDown <= 0)
				gridAt(19, r, c) = -1.0f;
		}
	}

	// Grid items (gravestones, craters)
	for (GridItem* gi : b->mGridItems)
	{
		if (!gi || gi->mDead || gi->mGridY < 0 || gi->mGridY >= activeRows || gi->mGridX < 0 || gi->mGridX >= kCols)
			continue;
		if (gi->mGridItemType == GridItemType::GRIDITEM_GRAVESTONE ||
		    gi->mGridItemType == GridItemType::GRIDITEM_CRATER)
		{
			gridAt(5, gi->mGridY, gi->mGridX) = 1.0f;
		}
	}

	// 2. Plants (stacked layers: base, normal, pumpkin)
	int safeSunflowers = 0;
	int offensivePlants = 0;
	bool hasReadyCob = false;
	for (int r = 0; r < activeRows; ++r)
	{
		for (int c = 0; c < kCols; ++c)
		{
			PlantsOnLawn pol{};
			b->GetPlantsOnLawn(c, r, &pol);

			if (pol.mUnderPlant && !pol.mUnderPlant->mDead)
				gridAt(6, r, c) = 1.0f;

			if (pol.mPumpkinPlant && !pol.mPumpkinPlant->mDead)
			{
				gridAt(9, r, c) = 1.0f;
				float pHp = (pol.mPumpkinPlant->mPlantMaxHealth > 0)
					? std::clamp(static_cast<float>(pol.mPumpkinPlant->mPlantHealth) / static_cast<float>(pol.mPumpkinPlant->mPlantMaxHealth), 0.0f, 1.0f)
					: 1.0f;
				gridAt(12, r, c) = pHp;
			}

			Plant* p = (pol.mNormalPlant && !pol.mNormalPlant->mDead) ? pol.mNormalPlant : nullptr;
			if (p)
			{
				if (IsSunflowerType(p->mSeedType))
				{
					gridAt(7, r, c) = 1.0f;
					if (c <= 3) ++safeSunflowers;
				}
				else if (IsStraightShooter(p->mSeedType) || IsLobberType(p->mSeedType))
				{
					gridAt(8, r, c) = 1.0f;
					if (p->mSeedType != SeedType::SEED_COBCANNON || p->mPlantCol == c)
						++offensivePlants;
				}
				else if (IsDefensiveType(p->mSeedType))
				{
					gridAt(9, r, c) = 1.0f;
				}
				else
				{
					gridAt(10, r, c) = 1.0f;
				}

				if (p->mIsAsleep)
				{
					gridAt(11, r, c) = -0.5f;
				}
				else
				{
					float hpRatio = (p->mPlantMaxHealth > 0)
						? std::clamp(static_cast<float>(p->mPlantHealth) / static_cast<float>(p->mPlantMaxHealth), 0.0f, 1.0f)
						: 1.0f;
					gridAt(11, r, c) = hpRatio;
				}

				if (p->mSeedType == SeedType::SEED_COBCANNON && p->mState == PlantState::STATE_COBCANNON_READY)
				{
					gridAt(19, r, c) = 1.0f;
					hasReadyCob = true;
				}
			}
		}
	}

	// 3. Zombies
	float rowDanger[kRows] = {};
	int liveZombies = 0;
	double totalZombieHp = 0.0;
	for (Zombie* z : b->mZombies)
	{
		if (!IsLiveEnemyZombie(z) || z->mRow < 0 || z->mRow >= activeRows) continue;
		++liveZombies;
		int hp = ZombieTotalHp(z);
		totalZombieHp += hp;
		int c = std::clamp(b->PixelToGridXKeepOnBoard(static_cast<int>(z->mPosX) + 40, static_cast<int>(z->mPosY)), 0, kCols - 1);
		gridAt(13, z->mRow, c) = std::min(1.0f, gridAt(13, z->mRow, c) + 0.25f);
		float prevHp = gridAt(14, z->mRow, c);
		gridAt(14, z->mRow, c) = std::min(1.0f, prevHp + std::log1p(static_cast<float>(hp) / 200.0f) / 4.0f);
		if (z->mIsEating) gridAt(15, z->mRow, c) = 1.0f;
		if (IsFlyingOrJumperZombie(z->mZombieType)) gridAt(16, z->mRow, c) = 1.0f;
		if (IsCrusherOrHeavyZombie(z->mZombieType)) gridAt(17, z->mRow, c) = 1.0f;

		float danger = std::clamp(1.0f - (z->mPosX / 800.0f), 0.0f, 1.0f);
		if (danger > rowDanger[z->mRow]) rowDanger[z->mRow] = danger;
	}
	for (int r = 0; r < activeRows; ++r)
		for (int c = 0; c < kCols; ++c)
			gridAt(18, r, c) = rowDanger[r];

	// 4. 10 Slots semantic encoding [10, 20]
	VirtualSlot slots[kMaxSlots];
	GatherVirtualSlots(b, slots);
	float* slotBase = outObs + kGridDim;
	for (int s = 0; s < kMaxSlots; ++s)
	{
		if (!slots[s].valid) continue;
		float* sf = slotBase + s * kSlotFeatDim;
		SeedType st = slots[s].seed;
		sf[0] = 1.0f;
		sf[1] = (slots[s].ready && slots[s].affordable) ? 1.0f : 0.0f;
		sf[2] = slots[s].cooldown;
		sf[3] = std::log1p(static_cast<float>(std::max(0, slots[s].cost)) / 50.0f) / 3.0f;
		sf[4] = IsSunflowerType(st) ? 1.0f : 0.0f;
		sf[5] = IsStraightShooter(st) ? 1.0f : 0.0f;
		sf[6] = IsLobberType(st) ? 1.0f : 0.0f;
		sf[7] = IsDefensiveType(st) ? 1.0f : 0.0f;
		sf[8] = (st == SeedType::SEED_PUMPKINSHELL) ? 1.0f : 0.0f;
		sf[9] = IsInstantType(st) ? 1.0f : 0.0f;
		sf[10] = IsChillOrSlowType(st) ? 1.0f : 0.0f;
		sf[11] = (st == SeedType::SEED_LILYPAD) ? 1.0f : 0.0f;
		sf[12] = (st == SeedType::SEED_FLOWERPOT) ? 1.0f : 0.0f;
		sf[13] = IsAntiAirType(st) ? 1.0f : 0.0f;
		sf[14] = IsAntiDiggerType(st) ? 1.0f : 0.0f;
		sf[15] = IsAntiIceType(st) ? 1.0f : 0.0f;
		sf[16] = (st == SeedType::SEED_GRAVEBUSTER) ? 1.0f : 0.0f;
		sf[17] = (st == SeedType::SEED_INSTANT_COFFEE) ? 1.0f : 0.0f;
		sf[18] = IsUpgradePlant(st) ? 1.0f : 0.0f;
		sf[19] = IsNocturnalMushroom(st) ? 1.0f : 0.0f;
	}

	// 5. Global features [24]
	float* glob = outObs + kGridDim + kSlotsDim;
	glob[0] = std::log1p(static_cast<float>(std::max(0, b->mSunMoney)) / 50.0f) / 5.5f;
	glob[1] = (b->mNumWaves > 0) ? std::clamp(static_cast<float>(b->mCurrentWave) / static_cast<float>(b->mNumWaves), 0.0f, 1.0f) : 0.0f;
	glob[2] = b->mChallenge ? std::clamp(static_cast<float>(b->mChallenge->mSurvivalStage) / 20.0f, 0.0f, 2.0f) : 0.0f;
	glob[3] = std::clamp(static_cast<float>(safeSunflowers) / 10.0f, 0.0f, 2.0f);
	glob[4] = std::clamp(static_cast<float>(offensivePlants) / 25.0f, 0.0f, 2.0f);

	for (LawnMower* m : b->mLawnMowers)
	{
		if (m && !m->mDead && m->mRow >= 0 && m->mRow < kRows && m->mMowerState == LawnMowerState::MOWER_READY)
			glob[5 + m->mRow] = 1.0f;
	}

	glob[11] = b->StageIsNight() ? 1.0f : 0.0f;
	glob[12] = b->StageHasPool() ? 1.0f : 0.0f;
	glob[13] = isRoof ? 1.0f : 0.0f;
	glob[14] = hasFog ? 1.0f : 0.0f;
	glob[15] = b->HasConveyorBeltSeedBank() ? 1.0f : 0.0f;
	glob[16] = (b->mApp && b->mApp->mGameMode == GameMode::GAMEMODE_CHALLENGE_RAINING_SEEDS) ? 1.0f : 0.0f;
	glob[17] = (b->mApp && b->mApp->IsSurvivalMode()) ? 1.0f : 0.0f;
	glob[18] = b->mShowShovel ? 1.0f : 0.0f;
	glob[19] = hasReadyCob ? 1.0f : 0.0f;
	glob[20] = std::clamp(static_cast<float>(liveZombies) / 30.0f, 0.0f, 2.0f);
	glob[21] = std::log1p(static_cast<float>(totalZombieHp) / 500.0f) / 5.0f;
	glob[22] = IsLastStandSetup(b) ? 1.0f : 0.0f;
	glob[23] = static_cast<float>(activeRows) / 6.0f;
}

void BuildTdActionMask(Board* b, bool* outMask)
{
	std::memset(outMask, 0, sizeof(bool) * kTdNumActions);
	outMask[0] = true; // Wait is always legal
	if (!b) return;

	const int activeRows = NumActiveRows(b);

	// 1. Planting actions (1 .. 540)
	VirtualSlot slots[kMaxSlots];
	GatherVirtualSlots(b, slots);
	for (int s = 0; s < kMaxSlots; ++s)
	{
		if (!slots[s].valid || !slots[s].ready || !slots[s].affordable) continue;
		SeedType eff = slots[s].seed;
		for (int r = 0; r < activeRows; ++r)
		{
			for (int c = 0; c < kCols; ++c)
			{
				if (b->CanPlantAt(c, r, eff) == PlantingReason::PLANTING_OK)
				{
					outMask[kPlantActionsStart + s * kCells + r * kCols + c] = true;
				}
			}
		}
	}

	// 2. Shovel actions (541 .. 594)
	if (b->mShowShovel)
	{
		for (int r = 0; r < activeRows; ++r)
		{
			for (int c = 0; c < kCols; ++c)
			{
				PlantsOnLawn pol{};
				b->GetPlantsOnLawn(c, r, &pol);
				bool hasAny = (pol.mNormalPlant && !pol.mNormalPlant->mDead) ||
				              (pol.mUnderPlant && !pol.mUnderPlant->mDead) ||
				              (pol.mPumpkinPlant && !pol.mPumpkinPlant->mDead);
				if (hasAny)
					outMask[kShovelActionsStart + r * kCols + c] = true;
			}
		}
	}

	// 3. Cob Cannon fire actions (595 .. 648): only mask tiles with live zombies in 3x3 blast radius
	if (FindReadyCobCannon(b) != nullptr)
	{
		bool zombieNear[kRows][kCols] = {};
		for (Zombie* z : b->mZombies)
		{
			if (!IsLiveEnemyZombie(z) || z->mRow < 0 || z->mRow >= activeRows) continue;
			int zc = std::clamp(b->PixelToGridXKeepOnBoard(static_cast<int>(z->mPosX) + 40, static_cast<int>(z->mPosY)), 0, kCols - 1);
			for (int dr = -1; dr <= 1; ++dr)
			{
				int rr = z->mRow + dr;
				if (rr < 0 || rr >= activeRows) continue;
				for (int dc = -1; dc <= 1; ++dc)
				{
					int cc = zc + dc;
					if (cc < 0 || cc >= kCols) continue;
					zombieNear[rr][cc] = true;
				}
			}
		}
		for (int r = 0; r < activeRows; ++r)
			for (int c = 0; c < kCols; ++c)
				if (zombieNear[r][c])
					outMask[kCobActionsStart + r * kCols + c] = true;
	}
}

ActionOutcome ExecuteTdAction(Board* b, int action)
{
	ActionOutcome res;
	if (!b || action < 0 || action >= kTdNumActions) return res;

	// Auto-start Last Stand onslaught if AI chooses Wait while in setup and cannot afford more or finished setup
	if (action == 0)
	{
		if (IsLastStandSetup(b) && b->mSunMoney < 50)
		{
			b->mChallenge->mChallengeState = ChallengeState::STATECHALLENGE_LAST_STAND_ONSLAUGHT;
			b->mStoreButton->mBtnNoDraw = true;
			b->mStoreButton->mDisabled = true;
			res.executed = true;
			res.startedLastStand = true;
		}
		return res;
	}

	const int activeRows = NumActiveRows(b);

	// 1. Plant action
	if (action >= kPlantActionsStart && action < kShovelActionsStart)
	{
		int idx = action - kPlantActionsStart;
		int s = idx / kCells;
		int rem = idx % kCells;
		int r = rem / kCols;
		int c = rem % kCols;
		if (r >= activeRows) return res;

		VirtualSlot slots[kMaxSlots];
		GatherVirtualSlots(b, slots);
		if (s >= kMaxSlots || !slots[s].valid || !slots[s].ready || !slots[s].affordable)
			return res;
		if (b->CanPlantAt(c, r, slots[s].seed) != PlantingReason::PLANTING_OK)
			return res;

		b->RefreshSeedPacketFromCursor();
		if (slots[s].usableCoin != nullptr)
		{
			slots[s].usableCoin->Collect();
			if (b->mCursorObject->mCursorType == CursorType::CURSOR_TYPE_PLANT_FROM_USABLE_COIN)
			{
				b->MouseDownWithPlant(b->GridToPixelX(c, r) + 40, b->GridToPixelY(c, r) + 40, 1);
				res.executed = true;
				res.planted = true;
			}
		}
		else if (slots[s].bankSlot >= 0 && b->mSeedBank)
		{
			SeedPacket& sp = b->mSeedBank->mSeedPackets[slots[s].bankSlot];
			sp.MouseDown(sp.mX + 10, sp.mY + 10, 1);
			if (b->mCursorObject->mCursorType == CursorType::CURSOR_TYPE_PLANT_FROM_BANK)
			{
				b->MouseDownWithPlant(b->GridToPixelX(c, r) + 40, b->GridToPixelY(c, r) + 40, 1);
				res.executed = true;
				res.planted = true;
			}
		}
		b->RefreshSeedPacketFromCursor();
		if (res.planted)
		{
			res.seedType = slots[s].seed;
			res.plantCost = slots[s].cost;
			res.row = r;
			res.col = c;
			if (b->mApp && b->mApp->mWidgetManager) b->mApp->mWidgetManager->MarkAllDirty();
		}
		return res;
	}

	// 2. Shovel action
	if (action >= kShovelActionsStart && action < kCobActionsStart)
	{
		if (!b->mShowShovel) return res;
		int idx = action - kShovelActionsStart;
		int r = idx / kCols;
		int c = idx % kCols;
		if (r >= activeRows) return res;

		PlantsOnLawn pol{};
		b->GetPlantsOnLawn(c, r, &pol);
		Plant* target = (pol.mNormalPlant && !pol.mNormalPlant->mDead) ? pol.mNormalPlant
			: (pol.mPumpkinPlant && !pol.mPumpkinPlant->mDead) ? pol.mPumpkinPlant
			: (pol.mUnderPlant && !pol.mUnderPlant->mDead) ? pol.mUnderPlant : nullptr;
		if (!target) return res;

		SeedType st = target->mSeedType;
		int cost = b->GetCurrentPlantCost(st, SeedType::SEED_NONE);
		b->RefreshSeedPacketFromCursor();
		b->mCursorObject->mCursorType = CursorType::CURSOR_TYPE_SHOVEL;
		b->MouseDownWithTool(b->GridToPixelX(c, r) + 40, b->GridToPixelY(c, r) + 40, 1, CursorType::CURSOR_TYPE_SHOVEL);
		b->RefreshSeedPacketFromCursor();
		res.executed = true;
		res.shoveled = true;
		res.seedType = st;
		res.plantCost = cost;
		res.row = r;
		res.col = c;
		if (b->mApp && b->mApp->mWidgetManager) b->mApp->mWidgetManager->MarkAllDirty();
		return res;
	}

	// 3. Cob Cannon fire action
	if (action >= kCobActionsStart && action < kTdNumActions)
	{
		int idx = action - kCobActionsStart;
		int r = idx / kCols;
		int c = idx % kCols;
		if (r >= activeRows) return res;

		Plant* cob = FindReadyCobCannon(b);
		if (!cob) return res;

		int tx = b->GridToPixelX(c, r) + 40;
		int ty = std::max(80, b->GridToPixelY(c, r) + 40);
		cob->CobCannonFire(tx, ty);
		res.executed = true;
		res.firedCob = true;
		res.row = r;
		res.col = c;
		return res;
	}

	return res;
}

void TickZenGardenRule(LawnApp* /*app*/, Board* b)
{
	if (!b) return;
	// Automatically collect all coins/diamonds/sun dropped by Zen Garden plants
	AutoCollectResources(b, true);
}

} // namespace pvzp::rl
