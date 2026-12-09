/*
 * Copyright (C) 2026 Zhou Qiankang <wszqkzqk@qq.com>
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This file is part of PvZ-Portable.
 */

#include "McpInternal.h"

#if defined(PVZP_ENABLE_MCP) && PVZP_ENABLE_MCP

#include "../../GameConstants.h"
#include "../../LawnApp.h"
#include "../../Lawn/Board.h"
#include "../../Lawn/Challenge.h"
#include "../../Lawn/Coin.h"
#include "../../Lawn/GridItem.h"
#include "../../Lawn/LawnMower.h"
#include "../../Lawn/Plant.h"
#include "../../Lawn/SeedPacket.h"
#include "../../Lawn/Zombie.h"
#include "../../Lawn/System/PlayerInfo.h"
#include "../../Lawn/Widget/SeedChooserScreen.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace pvzp::mcp
{

json BuildStatusJson(LawnApp* app, const SpeedTelemetry& st)
{
	json j = {
		{"scene", SceneName(app->mGameScene)},
		{"game_mode", static_cast<int>(app->mGameMode)},
		{"windowed", app->mIsWindowed},
		{"auto_collect", app->mAutoCollect},
		{"speed_mode", st.mode},
		{"ai_paused", st.aiPaused},
		{"ai_slowmo", st.aiSlowMo},
		{"safety_braked", st.safetyBraked},
		{"advancing", st.advancing},
		{"current_speed", std::round(st.currentSpeed * 100.0) / 100.0},
		{"target_speed", std::round(st.targetSpeed * 100.0) / 100.0},
		{"max_speed", st.maxSpeed},
		{"has_board", app->mBoard != nullptr},
		{"has_seed_chooser", IsSeedChooserActive(app)},
		{"dialog_count", app->GetDialogCount()},
		{"loading_completed", app->mLoadingThreadCompleted.load()}
	};
	if (app->mPlayerInfo)
	{
		j["profile_name"] = app->mPlayerInfo->mName;
		j["profile_level"] = app->mPlayerInfo->GetLevel();
		j["profile_stage"] = LawnApp::GetStageString(app->mPlayerInfo->GetLevel());
	}
	if (app->mBoard)
	{
		Board* b = app->mBoard;
		j["level"] = b->mLevel;
		j["stage"] = LawnApp::GetStageString(b->mLevel);
		j["background"] = BackgroundName(b->mBackground);
		j["board_paused"] = b->mPaused;
		j["sun"] = b->mSunMoney;
		j["current_wave"] = b->mCurrentWave;
		j["total_waves"] = b->mNumWaves;
		j["ticks"] = b->mMainCounter;
		j["seconds"] = static_cast<double>(b->mMainCounter) / 100.0;
		j["level_complete"] = b->mLevelComplete;
		j["award_spawned"] = b->mLevelAwardSpawned;
		j["live_zombies"] = CountLiveEnemyZombies(b);
	}
	return j;
}

std::string BuildAsciiBoard(Board* b)
{
	if (!b) return "";
	const int rows = NumBoardRows(b);
	const int cols = 9;

	std::string cell[6][9];
	for (int r = 0; r < rows; ++r)
	{
		for (int c = 0; c < cols; ++c)
		{
			if (b->mGridSquareType[c][r] == GridSquareType::GRIDSQUARE_POOL) cell[r][c] = "~~~";
			else if (b->mGridSquareType[c][r] == GridSquareType::GRIDSQUARE_NONE) cell[r][c] = "xxx";
			else cell[r][c] = ".";
		}
	}

	for (GridItem* gi : b->mGridItems)
	{
		if (gi->mDead || gi->mGridY < 0 || gi->mGridY >= rows || gi->mGridX < 0 || gi->mGridX >= cols) continue;
		if (gi->mGridItemType == GridItemType::GRIDITEM_GRAVESTONE) cell[gi->mGridY][gi->mGridX] = "GRV";
		else if (gi->mGridItemType == GridItemType::GRIDITEM_CRATER) cell[gi->mGridY][gi->mGridX] = "CRT";
		else if (gi->mGridItemType == GridItemType::GRIDITEM_SCARY_POT) cell[gi->mGridY][gi->mGridX] = "VAS";
	}

	for (int r = 0; r < rows; ++r)
	{
		for (int c = 0; c < cols; ++c)
		{
			PlantsOnLawn pol{};
			b->GetPlantsOnLawn(c, r, &pol);
			std::string s;
			if (pol.mNormalPlant && !pol.mNormalPlant->mDead)
			{
				s = SeedShortCode(pol.mNormalPlant->mSeedType);
				if (pol.mNormalPlant->mFusionType != PlantFusionType::FUSION_NONE) s += "*";
				if (pol.mNormalPlant->mIsAsleep) s += "z";
				if (pol.mNormalPlant->mPlantMaxHealth > 0 && pol.mNormalPlant->mPlantHealth < pol.mNormalPlant->mPlantMaxHealth)
				{
					int pct = std::max(1, (pol.mNormalPlant->mPlantHealth * 100) / pol.mNormalPlant->mPlantMaxHealth);
					s += "(" + std::to_string(pct) + "%)";
				}
			}
			else if (pol.mUnderPlant && !pol.mUnderPlant->mDead)
			{
				s = SeedShortCode(pol.mUnderPlant->mSeedType);
			}
			if (pol.mPumpkinPlant && !pol.mPumpkinPlant->mDead)
			{
				const bool cherryShell = (pol.mPumpkinPlant->mFusionType == PlantFusionType::FUSION_CHERRY_PUMPKIN);
				s = (cherryShell ? "{" : "[") + (s.empty() ? std::string(".") : s) + (cherryShell ? "}" : "]");
			}
			if (!s.empty()) cell[r][c] = s;
		}
	}

	std::vector<std::string> rowZombies[6];
	for (Zombie* z : b->mZombies)
	{
		if (!IsLiveEnemyZombie(z) || z->mRow < 0 || z->mRow >= rows) continue;
		const bool isBoss = (z->mZombieType == ZombieType::ZOMBIE_BOSS);
		float effectiveX = isBoss ? (z->mPosX + static_cast<float>(z->mZombieRect.mX)) : z->mPosX;
		int col = isBoss ? 8 : b->PixelToGridXKeepOnBoard(static_cast<int>(z->mPosX) + 40, static_cast<int>(z->mPosY));
		int totalHp = std::max(0, z->mBodyHealth) + std::max(0, z->mHelmHealth) + std::max(0, z->mShieldHealth);
		std::string zs = ZombieCanonicalName(z->mZombieType) + "@c" + std::to_string(col)
			+ "(x=" + std::to_string(static_cast<int>(effectiveX)) + ",hp=" + std::to_string(totalHp);
		if (isBoss && z->mFireballRow >= 0 &&
			(z->mBossFireBallReanimID != ReanimationID::REANIMATIONID_NULL || z->mZombiePhase == ZombiePhase::PHASE_BOSS_HEAD_SPIT))
		{
			zs += z->mIsFireBall ? ",FIREBALL@r" : ",ICEBALL@r";
			zs += std::to_string(z->mFireballRow);
		}
		if (z->mIsEating) zs += ",eat";
		if (z->mChilledCounter > 0) zs += ",chill";
		if (z->mButteredCounter > 0) zs += ",butter";
		zs += ")";
		rowZombies[z->mRow].push_back(std::move(zs));
	}

	bool mowerReady[6] = {};
	for (LawnMower* m : b->mLawnMowers)
		if (!m->mDead && m->mRow >= 0 && m->mRow < rows && m->mMowerState == LawnMowerState::MOWER_READY)
			mowerReady[m->mRow] = true;

	std::ostringstream oss;
	oss << "Sun: " << b->mSunMoney
		<< " | Wave: " << b->mCurrentWave << "/" << b->mNumWaves
		<< " | Time: " << (b->mMainCounter / 100) << "s"
		<< " | Stage: " << LawnApp::GetStageString(b->mLevel) << " (" << BackgroundName(b->mBackground) << ")\n";
	oss << "Row/Col |    0    |    1    |    2    |    3    |    4    |    5    |    6    |    7    |    8    | Zombies\n";
	for (int r = 0; r < rows; ++r)
	{
		oss << "r" << r << (mowerReady[r] ? " [M]  |" : " [ ]  |");
		for (int c = 0; c < cols; ++c)
		{
			std::string t = cell[r][c];
			if (t.size() > 9) t.resize(9);
			size_t pad = 9 - t.size();
			oss << std::string(pad / 2, ' ') << t << std::string(pad - pad / 2, ' ') << "|";
		}
		if (!rowZombies[r].empty())
		{
			oss << " ";
			for (size_t i = 0; i < rowZombies[r].size(); ++i)
			{
				if (i > 0) oss << ", ";
				oss << rowZombies[r][i];
			}
		}
		oss << "\n";
	}
	return oss.str();
}

ObserveMode ParseObserveMode(std::string_view s, ObserveMode def)
{
	std::string k = NormalizeKey(s);
	if (k == "full") return ObserveMode::Full;
	if (k == "compact" || k == "summary") return ObserveMode::Compact;
	if (k == "diff" || k == "delta") return ObserveMode::Diff;
	return def;
}

std::string ObserveModeName(ObserveMode m)
{
	switch (m)
	{
	case ObserveMode::Full:    return "full";
	case ObserveMode::Compact: return "compact";
	case ObserveMode::Diff:    return "diff";
	default:                   return "full";
	}
}

json BuildObserveJson(LawnApp* app, const SpeedTelemetry& st, bool includeAscii,
	ObserveMode mode, ObserveBaseline* baseline, const std::vector<json>* reflexEvents)
{
	json j = BuildStatusJson(app, st);
	if (reflexEvents && !reflexEvents->empty())
		j["reflex_events"] = *reflexEvents;

	if (IsSeedChooserActive(app))
	{
		SeedChooserScreen* sc = app->mSeedChooserScreen.get();
		json available = json::array();
		json selected = json::array();
		for (int i = 0; i < NUM_SEEDS_IN_CHOOSER; ++i)
		{
			SeedType st = static_cast<SeedType>(i);
			if (!app->HasSeedType(st)) continue;
			const ChosenSeed& cs = sc->mChosenSeeds[st];
			if (cs.mSeedState == ChosenSeedState::SEED_PACKET_HIDDEN) continue;
			json item = {
				{"id", i},
				{"seed", SeedCanonicalName(st)},
				{"cost", app->mBoard->GetCurrentPlantCost(st, SeedType::SEED_NONE)}
			};
			if (cs.mSeedState == ChosenSeedState::SEED_IN_BANK || cs.mSeedState == ChosenSeedState::SEED_FLYING_TO_BANK)
			{
				item["slot"] = cs.mSeedIndexInBank;
				selected.push_back(std::move(item));
			}
			else
			{
				available.push_back(std::move(item));
			}
		}
		j["seed_chooser"] = {
			{"slots_needed", app->mBoard->mSeedBank ? app->mBoard->mSeedBank->mNumPackets : 0},
			{"selected_count", sc->mSeedsInBank},
			{"in_flight", sc->mSeedsInFlight},
			{"imitater_available", app->HasSeedType(SeedType::SEED_IMITATER)},
			{"imitater_target", sc->mChosenSeeds[SeedType::SEED_IMITATER].mImitaterType != SeedType::SEED_NONE
				? SeedCanonicalName(sc->mChosenSeeds[SeedType::SEED_IMITATER].mImitaterType) : std::string()},
			{"selected", std::move(selected)},
			{"available", std::move(available)}
		};
	}

	if (!app->mBoard) return j;

	Board* b = app->mBoard;
	j["rows"] = NumBoardRows(b);
	j["cols"] = 9;
	j["conveyor_belt"] = b->HasConveyorBeltSeedBank();
	j["is_night"] = b->StageIsNight();
	j["has_pool"] = b->StageHasPool();
	j["has_fog"] = b->StageHasFog();
	j["has_roof"] = b->StageHasRoof();
	j["next_wave_countdown_sec"] = std::max(0, b->mZombieCountDown) / 100.0;
	if (b->StageHasFog())
		j["fog_offset"] = b->mFogOffset;
	if (app->IsSurvivalMode() && b->mChallenge)
	{
		j["survival_stage"] = b->mChallenge->mSurvivalStage;
		j["survival_flags_completed"] = b->GetSurvivalFlagsCompleted();
	}

	json levelZombies = json::array();
	for (int i = 0; i < NUM_ZOMBIE_TYPES; ++i)
	{
		if (b->mZombieAllowed[i])
			levelZombies.push_back(ZombieCanonicalName(static_cast<ZombieType>(i)));
	}
	j["level_zombies"] = std::move(levelZombies);

	json iceTrails = json::array();
	const int totalRows = NumBoardRows(b);
	for (int r = 0; r < totalRows; ++r)
	{
		if (b->mIceTimer[r] > 0 && b->mIceMinX[r] < 750)
		{
			int blockedFromCol = b->PixelToGridXKeepOnBoard(b->mIceMinX[r], b->GridToPixelY(0, r));
			iceTrails.push_back({
				{"row", r},
				{"min_x", b->mIceMinX[r]},
				{"blocked_from_col", blockedFromCol},
				{"remaining_sec", b->mIceTimer[r] / 100.0}
			});
		}
	}
	if (!iceTrails.empty())
		j["ice_trails"] = std::move(iceTrails);

	const int curSurvivalStage = b->mChallenge ? b->mChallenge->mSurvivalStage : -1;
	ObserveMode effectiveMode = mode;
	bool hasValidBaseline = baseline && baseline->valid &&
		baseline->boardPtr == b &&
		baseline->level == b->mLevel &&
		baseline->survivalStage == curSurvivalStage;
	if (effectiveMode == ObserveMode::Diff && !hasValidBaseline)
		effectiveMode = ObserveMode::Compact;
	j["observe_mode"] = ObserveModeName(effectiveMode);

	// Seed bank
	if (effectiveMode == ObserveMode::Full)
	{
		json bank = json::array();
		if (b->mSeedBank)
		{
			for (int i = 0; i < b->mSeedBank->mNumPackets && i < SEEDBANK_MAX; ++i)
			{
				const SeedPacket& sp = b->mSeedBank->mSeedPackets[i];
				int cost = (sp.mPacketType == SeedType::SEED_NONE || b->HasConveyorBeltSeedBank())
					? 0 : b->GetCurrentPlantCost(sp.mPacketType, sp.mImitaterType);
				bool ready = sp.mPacketType != SeedType::SEED_NONE && sp.mActive;
				bool affordable = b->HasConveyorBeltSeedBank() || b->CanTakeSunMoney(cost);
				double cd = (sp.mRefreshing && sp.mRefreshTime > 0)
					? std::max(0, sp.mRefreshTime - sp.mRefreshCounter) / 100.0 : 0.0;
				json entry = {
					{"slot", i},
					{"seed", SeedCanonicalName(sp.mPacketType)},
					{"seed_id", static_cast<int>(sp.mPacketType)},
					{"cost", cost},
					{"ready", ready},
					{"affordable", affordable},
					{"can_use", ready && affordable},
					{"cooldown_remaining_sec", cd}
				};
				if (sp.mPacketType == SeedType::SEED_IMITATER && sp.mImitaterType != SeedType::SEED_NONE)
					entry["imitater_target"] = SeedCanonicalName(sp.mImitaterType);
				bank.push_back(std::move(entry));
			}
		}
		j["seed_bank"] = std::move(bank);
	}
	else
	{
		json readySeeds = json::array();
		json coolingSeeds = json::array();
		if (b->mSeedBank)
		{
			for (int i = 0; i < b->mSeedBank->mNumPackets && i < SEEDBANK_MAX; ++i)
			{
				const SeedPacket& sp = b->mSeedBank->mSeedPackets[i];
				if (sp.mPacketType == SeedType::SEED_NONE) continue;
				int cost = b->HasConveyorBeltSeedBank() ? 0 : b->GetCurrentPlantCost(sp.mPacketType, sp.mImitaterType);
				bool ready = sp.mActive;
				bool affordable = b->HasConveyorBeltSeedBank() || b->CanTakeSunMoney(cost);
				std::string label = (sp.mPacketType == SeedType::SEED_IMITATER && sp.mImitaterType != SeedType::SEED_NONE)
					? ("imitater:" + SeedCanonicalName(sp.mImitaterType))
					: SeedCanonicalName(sp.mPacketType);
				if (ready && affordable)
				{
					readySeeds.push_back({{"slot", i}, {"seed", label}, {"cost", cost}});
				}
				else
				{
					double cd = (sp.mRefreshing && sp.mRefreshTime > 0)
						? std::max(0, sp.mRefreshTime - sp.mRefreshCounter) / 100.0 : 0.0;
					coolingSeeds.push_back({{"slot", i}, {"seed", label}, {"cost", cost}, {"cd", std::round(cd * 10.0) / 10.0}});
				}
			}
		}
		j["ready_seeds"] = std::move(readySeeds);
		if (!coolingSeeds.empty())
			j["cooling_seeds"] = std::move(coolingSeeds);
	}

	// Plants (and build current snapshot map for Diff baseline)
	std::unordered_map<uint32_t, PlantSnapshot> currentPlants;
	auto makePlantJson = [](Plant* p) -> json {
		json pj = {
			{"seed", SeedCanonicalName(p->mSeedType)},
			{"layer", PlantLayerName(p->mSeedType)},
			{"row", p->mRow},
			{"col", p->mPlantCol},
			{"hp", p->mPlantHealth},
			{"max_hp", p->mPlantMaxHealth},
			{"asleep", p->mIsAsleep}
		};
		if (p->mFusionType != PlantFusionType::FUSION_NONE)
		{
			pj["fusion"] = Plant::GetFusionCanonicalName(p->mFusionType);
		}
		if (p->mSeedType == SeedType::SEED_COBCANNON)
		{
			bool cobReady = (p->mState == PlantState::STATE_COBCANNON_READY);
			pj["cob_ready"] = cobReady;
			pj["state"] = cobReady ? "ready"
				: (p->mState == PlantState::STATE_COBCANNON_FIRING ? "firing" : "reloading");
			if (!cobReady && p->mStateCountdown > 0)
				pj["state_countdown_sec"] = p->mStateCountdown / 100.0;
		}
		else if (p->mSeedType == SeedType::SEED_POTATOMINE)
		{
			pj["state"] = (p->mState == PlantState::STATE_POTATO_ARMED) ? "armed" : "arming";
			if (p->mState != PlantState::STATE_POTATO_ARMED && p->mStateCountdown > 0)
				pj["state_countdown_sec"] = p->mStateCountdown / 100.0;
		}
		else if (p->mSeedType == SeedType::SEED_CHOMPER)
		{
			bool chewing = (p->mState == PlantState::STATE_CHOMPER_DIGESTING || p->mState == PlantState::STATE_CHOMPER_SWALLOWING);
			pj["state"] = chewing ? "chewing" : "ready";
			if (chewing && p->mStateCountdown > 0)
				pj["state_countdown_sec"] = p->mStateCountdown / 100.0;
		}
		else if (p->mSeedType == SeedType::SEED_MAGNETSHROOM)
		{
			bool busy = (p->mState == PlantState::STATE_MAGNETSHROOM_CHARGING || p->mState == PlantState::STATE_MAGNETSHROOM_SUCKING);
			pj["state"] = busy ? "digesting" : "ready";
			if (busy && p->mStateCountdown > 0)
				pj["state_countdown_sec"] = p->mStateCountdown / 100.0;
		}
		return pj;
	};

	json fullPlants = json::array();
	json specialOrDamaged = json::array();
	std::unordered_map<std::string, int> plantCounts;
	json plantsAdded = json::array();
	json plantsRemoved = json::array();
	json plantsDamaged = json::array();

	for (Plant* p : b->mPlants)
	{
		if (p->mDead || p->mSquished) continue;
		uint32_t pid = static_cast<uint32_t>(b->mPlants.DataArrayGetID(p));
		PlantSnapshot snap{p->mRow, p->mPlantCol, p->mSeedType, PlantLayerName(p->mSeedType), p->mPlantHealth, p->mPlantMaxHealth};
		currentPlants[pid] = snap;
		plantCounts[p->mFusionType != PlantFusionType::FUSION_NONE
			? std::string(Plant::GetFusionCanonicalName(p->mFusionType))
			: SeedCanonicalName(p->mSeedType)]++;

		bool isSpecial = (p->mSeedType == SeedType::SEED_COBCANNON ||
			p->mSeedType == SeedType::SEED_POTATOMINE ||
			p->mSeedType == SeedType::SEED_CHOMPER ||
			p->mSeedType == SeedType::SEED_MAGNETSHROOM ||
			p->mFusionType != PlantFusionType::FUSION_NONE ||
			p->mIsAsleep);
		bool isDamaged = (p->mPlantMaxHealth > 0 && p->mPlantHealth < p->mPlantMaxHealth);

		if (effectiveMode == ObserveMode::Full)
		{
			fullPlants.push_back(makePlantJson(p));
		}
		else if (effectiveMode == ObserveMode::Compact)
		{
			if (isDamaged || isSpecial)
				specialOrDamaged.push_back(makePlantJson(p));
		}
		else if (effectiveMode == ObserveMode::Diff && baseline)
		{
			auto it = baseline->plants.find(pid);
			if (it == baseline->plants.end())
			{
				plantsAdded.push_back(makePlantJson(p));
			}
			else if (p->mPlantHealth < it->second.hp || (isDamaged && p->mPlantHealth * 2 <= p->mPlantMaxHealth) || isSpecial)
			{
				json pj = makePlantJson(p);
				if (p->mPlantHealth != it->second.hp)
					pj["hp_delta"] = p->mPlantHealth - it->second.hp;
				plantsDamaged.push_back(std::move(pj));
			}
		}
	}

	if (effectiveMode == ObserveMode::Full)
	{
		j["plants"] = std::move(fullPlants);
	}
	else if (effectiveMode == ObserveMode::Compact)
	{
		j["plant_summary"] = plantCounts;
		j["total_plants"] = currentPlants.size();
		j["damaged_or_special_plants"] = std::move(specialOrDamaged);
	}
	else if (effectiveMode == ObserveMode::Diff && baseline)
	{
		for (const auto& [oldId, oldSnap] : baseline->plants)
		{
			if (currentPlants.find(oldId) == currentPlants.end())
			{
				plantsRemoved.push_back({
					{"seed", SeedCanonicalName(oldSnap.seed)},
					{"layer", oldSnap.layer},
					{"row", oldSnap.row},
					{"col", oldSnap.col}
				});
			}
		}
		j["sun_delta"] = b->mSunMoney - baseline->sun;
		j["wave_delta"] = b->mCurrentWave - baseline->wave;
		j["total_plants"] = currentPlants.size();
		if (!plantsAdded.empty()) j["plants_added"] = std::move(plantsAdded);
		if (!plantsRemoved.empty()) j["plants_removed"] = std::move(plantsRemoved);
		if (!plantsDamaged.empty()) j["plants_damaged_or_special"] = std::move(plantsDamaged);
	}

	if (baseline)
	{
		baseline->boardPtr = b;
		baseline->level = b->mLevel;
		baseline->survivalStage = curSurvivalStage;
		baseline->sun = b->mSunMoney;
		baseline->wave = b->mCurrentWave;
		baseline->plants = std::move(currentPlants);
		baseline->valid = true;
	}

	json zombies = json::array();
	for (Zombie* z : b->mZombies)
	{
		if (!IsLiveEnemyZombie(z)) continue;
		const bool isBoss = (z->mZombieType == ZombieType::ZOMBIE_BOSS);
		float effectiveX = isBoss ? (z->mPosX + static_cast<float>(z->mZombieRect.mX)) : z->mPosX;
		int col = isBoss ? 8 : b->PixelToGridXKeepOnBoard(static_cast<int>(z->mPosX) + 40, static_cast<int>(z->mPosY));
		int speedPx = EstimateZombieSpeedPxPerSec(z);
		json zj = {
			{"type", ZombieCanonicalName(z->mZombieType)},
			{"row", z->mRow},
			{"col", col},
			{"x", std::round(effectiveX * 10.0) / 10.0},
			{"total_hp", std::max(0, z->mBodyHealth) + std::max(0, z->mHelmHealth) + std::max(0, z->mShieldHealth)},
			{"phase", ZombiePhaseName(z->mZombiePhase)},
			{"eating", z->mIsEating}
		};
		if (effectiveMode == ObserveMode::Full)
		{
			zj["body_hp"] = z->mBodyHealth;
			zj["helm_hp"] = z->mHelmHealth;
			zj["shield_hp"] = z->mShieldHealth;
			zj["has_object"] = z->mHasObject;
			zj["going_right"] = (z->mZombiePhase == ZombiePhase::PHASE_DIGGER_WALKING);
			zj["chilled"] = (z->mChilledCounter > 0);
			zj["frozen"] = (z->mIceTrapCounter > 0);
			zj["buttered"] = (z->mButteredCounter > 0);
		}
		else
		{
			if (z->mHasObject) zj["has_object"] = true;
			if (z->mZombiePhase == ZombiePhase::PHASE_DIGGER_WALKING) zj["going_right"] = true;
			if (z->mChilledCounter > 0) zj["chilled"] = true;
			if (z->mIceTrapCounter > 0) zj["frozen"] = true;
			if (z->mButteredCounter > 0) zj["buttered"] = true;
		}
		if (!isBoss && speedPx > 0)
		{
			zj["speed_px_per_sec"] = speedPx;
			double distToCol0 = std::max(0.0, static_cast<double>(effectiveX) - 65.0);
			zj["eta_col0_sec"] = std::round((distToCol0 / speedPx) * 10.0) / 10.0;
		}
		if (isBoss)
		{
			bool ballActive = (z->mBossFireBallReanimID != ReanimationID::REANIMATIONID_NULL ||
				z->mZombiePhase == ZombiePhase::PHASE_BOSS_HEAD_SPIT);
			zj["boss_ball_active"] = ballActive;
			if (ballActive && z->mFireballRow >= 0)
			{
				zj["boss_ball_type"] = z->mIsFireBall ? "fireball" : "iceball";
				zj["boss_ball_row"] = z->mFireballRow;
			}
			zj["boss_head_vulnerable"] = (z->mZombiePhase == ZombiePhase::PHASE_BOSS_HEAD_IDLE_BEFORE_SPIT ||
				z->mZombiePhase == ZombiePhase::PHASE_BOSS_HEAD_SPIT ||
				z->mZombiePhase == ZombiePhase::PHASE_BOSS_HEAD_IDLE_AFTER_SPIT);
		}
		zombies.push_back(std::move(zj));
	}
	j["zombies"] = std::move(zombies);

	if (effectiveMode == ObserveMode::Full)
	{
		json drops = json::array();
		for (Coin* c : b->mCoins)
		{
			if (c->mDead || c->mIsBeingCollected) continue;
			json cj = {
				{"type", CoinTypeName(c->mType)},
				{"is_sun", c->IsSun()},
				{"is_money", c->IsMoney()},
				{"is_award", c->IsLevelAward()},
				{"x", c->mPosX},
				{"y", c->mPosY}
			};
			if (c->IsSun()) cj["value"] = c->GetSunValue();
			drops.push_back(std::move(cj));
		}
		j["drops"] = std::move(drops);
	}
	else
	{
		int sunCount = 0, sunTotal = 0, coinCount = 0;
		json awards = json::array();
		for (Coin* c : b->mCoins)
		{
			if (c->mDead || c->mIsBeingCollected) continue;
			if (c->IsLevelAward())
				awards.push_back({{"type", CoinTypeName(c->mType)}, {"x", c->mPosX}, {"y", c->mPosY}});
			else if (c->IsSun())
			{
				++sunCount;
				sunTotal += c->GetSunValue();
			}
			else if (c->IsMoney())
			{
				++coinCount;
			}
		}
		if (sunCount > 0 || coinCount > 0 || !awards.empty())
		{
			j["drops_summary"] = {{"sun_count", sunCount}, {"sun_total", sunTotal}, {"coin_count", coinCount}};
			if (!awards.empty()) j["awards"] = std::move(awards);
		}
	}

	json mowers = json::array();
	for (LawnMower* lm : b->mLawnMowers)
	{
		if (lm->mDead) continue;
		mowers.push_back({{"row", lm->mRow}, {"state", MowerStateName(lm->mMowerState)}, {"x", lm->mPosX}});
	}
	j["lawn_mowers"] = std::move(mowers);

	json gridItems = json::array();
	for (GridItem* gi : b->mGridItems)
	{
		if (gi->mDead) continue;
		const char* typeStr = nullptr;
		if (gi->mGridItemType == GridItemType::GRIDITEM_GRAVESTONE) typeStr = "gravestone";
		else if (gi->mGridItemType == GridItemType::GRIDITEM_CRATER) typeStr = "crater";
		else if (gi->mGridItemType == GridItemType::GRIDITEM_SCARY_POT) typeStr = "vase";
		if (typeStr)
			gridItems.push_back({{"type", typeStr}, {"row", gi->mGridY}, {"col", gi->mGridX}});
	}
	j["grid_items"] = std::move(gridItems);

	if (includeAscii)
		j["ascii_board"] = BuildAsciiBoard(b);

	return j;
}


} // namespace pvzp::mcp

#endif // PVZP_ENABLE_MCP
