/*
 * Copyright (C) 2026 Zhou Qiankang <wszqkzqk@qq.com>
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This file is part of PvZ-Portable.
 */

#include "McpInternal.h"

#if defined(PVZP_ENABLE_MCP) && PVZP_ENABLE_MCP

#include "../../LawnApp.h"
#include "../../Lawn/Board.h"
#include "../../Lawn/Coin.h"
#include "../../Lawn/Cutscene.h"
#include "../../Lawn/LawnMower.h"
#include "../../Lawn/Plant.h"
#include "../../Lawn/SeedPacket.h"
#include "../../Lawn/Zombie.h"
#include "../../Lawn/Widget/SeedChooserScreen.h"

#include <algorithm>
#include <cctype>

namespace pvzp::mcp
{

std::string NormalizeKey(std::string_view s)
{
	std::string out;
	out.reserve(s.size());
	for (char c : s)
	{
		if (std::isalnum(static_cast<unsigned char>(c)))
			out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
	}
	return out;
}

std::string SceneName(GameScenes s)
{
	switch (s)
	{
	case GameScenes::SCENE_LOADING:     return "loading";
	case GameScenes::SCENE_MENU:        return "menu";
	case GameScenes::SCENE_LEVEL_INTRO: return "level_intro";
	case GameScenes::SCENE_PLAYING:     return "playing";
	case GameScenes::SCENE_ZOMBIES_WON: return "zombies_won";
	case GameScenes::SCENE_AWARD:       return "award";
	case GameScenes::SCENE_CREDIT:      return "credit";
	case GameScenes::SCENE_CHALLENGE:   return "challenge";
	default:                            return "unknown";
	}
}

std::string BackgroundName(BackgroundType b)
{
	switch (b)
	{
	case BackgroundType::BACKGROUND_1_DAY:           return "day";
	case BackgroundType::BACKGROUND_2_NIGHT:         return "night";
	case BackgroundType::BACKGROUND_3_POOL:          return "pool";
	case BackgroundType::BACKGROUND_4_FOG:           return "fog";
	case BackgroundType::BACKGROUND_5_ROOF:          return "roof";
	case BackgroundType::BACKGROUND_6_BOSS:          return "boss";
	case BackgroundType::BACKGROUND_MUSHROOM_GARDEN: return "mushroom_garden";
	case BackgroundType::BACKGROUND_GREENHOUSE:      return "greenhouse";
	case BackgroundType::BACKGROUND_ZOMBIQUARIUM:    return "zombiquarium";
	case BackgroundType::BACKGROUND_TREEOFWISDOM:    return "tree_of_wisdom";
	default:                                         return "unknown";
	}
}

std::string PlantingReasonName(PlantingReason r)
{
	switch (r)
	{
	case PlantingReason::PLANTING_OK:              return "ok";
	case PlantingReason::PLANTING_NOT_HERE:        return "not_here";
	case PlantingReason::PLANTING_ONLY_ON_GRAVES:  return "only_on_graves";
	case PlantingReason::PLANTING_ONLY_IN_POOL:    return "only_in_pool";
	case PlantingReason::PLANTING_ONLY_ON_GROUND:  return "only_on_ground";
	case PlantingReason::PLANTING_NEEDS_POT:       return "needs_pot";
	case PlantingReason::PLANTING_NOT_ON_ART:      return "not_on_art";
	case PlantingReason::PLANTING_NOT_PASSED_LINE: return "not_passed_line";
	case PlantingReason::PLANTING_NEEDS_UPGRADE:   return "needs_upgrade";
	case PlantingReason::PLANTING_NOT_ON_GRAVE:    return "not_on_grave";
	case PlantingReason::PLANTING_NOT_ON_CRATER:   return "not_on_crater";
	case PlantingReason::PLANTING_NOT_ON_WATER:    return "not_on_water";
	case PlantingReason::PLANTING_NEEDS_GROUND:    return "needs_ground";
	case PlantingReason::PLANTING_NEEDS_SLEEPING:  return "needs_sleeping";
	default:                                       return "unknown";
	}
}

std::string SeedCanonicalName(SeedType t)
{
	if (t < 0 || t >= SeedType::NUM_SEED_TYPES) return "none";
	const char* raw = GetPlantDefinition(t).mPlantName;
	if (!raw || !raw[0]) return "seed_" + std::to_string(static_cast<int>(t));
	std::string out;
	for (const char* p = raw; *p; ++p)
	{
		if (std::isalnum(static_cast<unsigned char>(*p)))
			out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
		else if ((*p == ' ' || *p == '_' || *p == '-') && !out.empty() && out.back() != '_')
			out.push_back('_');
	}
	return out;
}

std::string SeedShortCode(SeedType t)
{
	switch (t)
	{
	case SeedType::SEED_PEASHOOTER:     return "PEA";
	case SeedType::SEED_SUNFLOWER:      return "SUN";
	case SeedType::SEED_CHERRYBOMB:     return "CHR";
	case SeedType::SEED_WALLNUT:        return "NUT";
	case SeedType::SEED_POTATOMINE:     return "POT";
	case SeedType::SEED_SNOWPEA:        return "ICE";
	case SeedType::SEED_CHOMPER:        return "CHM";
	case SeedType::SEED_REPEATER:       return "REP";
	case SeedType::SEED_PUFFSHROOM:     return "PUF";
	case SeedType::SEED_SUNSHROOM:      return "SSH";
	case SeedType::SEED_FUMESHROOM:     return "FUM";
	case SeedType::SEED_GRAVEBUSTER:    return "GRV";
	case SeedType::SEED_HYPNOSHROOM:    return "HYP";
	case SeedType::SEED_SCAREDYSHROOM:  return "SCR";
	case SeedType::SEED_ICESHROOM:      return "ISH";
	case SeedType::SEED_DOOMSHROOM:     return "DOM";
	case SeedType::SEED_LILYPAD:        return "LIL";
	case SeedType::SEED_SQUASH:         return "SQU";
	case SeedType::SEED_THREEPEATER:    return "3PE";
	case SeedType::SEED_TANGLEKELP:     return "KLP";
	case SeedType::SEED_JALAPENO:       return "JAL";
	case SeedType::SEED_SPIKEWEED:      return "SPK";
	case SeedType::SEED_TORCHWOOD:      return "TRC";
	case SeedType::SEED_TALLNUT:        return "TNT";
	case SeedType::SEED_SEASHROOM:      return "SEA";
	case SeedType::SEED_PLANTERN:       return "PLN";
	case SeedType::SEED_CACTUS:         return "CAC";
	case SeedType::SEED_BLOVER:         return "BLV";
	case SeedType::SEED_SPLITPEA:       return "SPL";
	case SeedType::SEED_STARFRUIT:      return "STR";
	case SeedType::SEED_PUMPKINSHELL:   return "PMP";
	case SeedType::SEED_MAGNETSHROOM:   return "MAG";
	case SeedType::SEED_CABBAGEPULT:    return "CAB";
	case SeedType::SEED_FLOWERPOT:      return "FLP";
	case SeedType::SEED_KERNELPULT:     return "KRN";
	case SeedType::SEED_INSTANT_COFFEE: return "COF";
	case SeedType::SEED_GARLIC:         return "GAR";
	case SeedType::SEED_UMBRELLA:       return "UMB";
	case SeedType::SEED_MARIGOLD:       return "MAR";
	case SeedType::SEED_MELONPULT:      return "MEL";
	case SeedType::SEED_GATLINGPEA:     return "GAT";
	case SeedType::SEED_TWINSUNFLOWER:  return "TSU";
	case SeedType::SEED_GLOOMSHROOM:    return "GLM";
	case SeedType::SEED_CATTAIL:        return "CAT";
	case SeedType::SEED_WINTERMELON:    return "WML";
	case SeedType::SEED_GOLD_MAGNET:    return "GMG";
	case SeedType::SEED_SPIKEROCK:      return "SRK";
	case SeedType::SEED_COBCANNON:      return "COB";
	case SeedType::SEED_IMITATER:       return "IMI";
	default:                            return "PLT";
	}
}

SeedType ParseSeedType(const json& val)
{
	if (val.is_number_integer())
	{
		int64_t id = val.get<int64_t>();
		return (id >= 0 && id < SeedType::NUM_SEED_TYPES) ? static_cast<SeedType>(id) : SeedType::SEED_NONE;
	}
	if (!val.is_string()) return SeedType::SEED_NONE;
	std::string target = NormalizeKey(val.get<std::string>());
	if (target.empty()) return SeedType::SEED_NONE;
	if (target.rfind("seed", 0) == 0 && target.size() > 4)
		target = target.substr(4);

	if (target == "wallnut") return SeedType::SEED_WALLNUT;
	if (target == "tallnut") return SeedType::SEED_TALLNUT;
	if (target == "pumpkin" || target == "pumpkinshell") return SeedType::SEED_PUMPKINSHELL;
	if (target == "coffee" || target == "coffeebean" || target == "instantcoffee") return SeedType::SEED_INSTANT_COFFEE;
	if (target == "umbrellaleaf" || target == "umbrella") return SeedType::SEED_UMBRELLA;
	if (target == "goldmagnet") return SeedType::SEED_GOLD_MAGNET;

	for (int i = 0; i < SeedType::NUM_SEED_TYPES; ++i)
	{
		SeedType st = static_cast<SeedType>(i);
		if (NormalizeKey(SeedCanonicalName(st)) == target || NormalizeKey(SeedShortCode(st)) == target)
			return st;
	}
	return SeedType::SEED_NONE;
}

std::string ZombieCanonicalName(ZombieType t)
{
	if (t < 0 || t >= NUM_ZOMBIE_TYPES) return "unknown";
	const char* raw = GetZombieDefinition(t).mZombieName;
	if (!raw || !raw[0]) return "zombie_" + std::to_string(static_cast<int>(t));
	std::string out;
	for (const char* p = raw; *p; ++p)
	{
		if (std::isalnum(static_cast<unsigned char>(*p)))
			out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
		else if ((*p == ' ' || *p == '_' || *p == '-') && !out.empty() && out.back() != '_')
			out.push_back('_');
	}
	return out;
}

ZombieType ParseZombieType(const json& val)
{
	if (val.is_number_integer())
	{
		int64_t id = val.get<int64_t>();
		return (id >= 0 && id < NUM_ZOMBIE_TYPES) ? static_cast<ZombieType>(id) : ZombieType::ZOMBIE_INVALID;
	}
	if (!val.is_string()) return ZombieType::ZOMBIE_INVALID;
	std::string target = NormalizeKey(val.get<std::string>());
	if (target.empty()) return ZombieType::ZOMBIE_INVALID;

	if (target == "normal" || target == "zombie") return ZombieType::ZOMBIE_NORMAL;
	if (target == "flag") return ZombieType::ZOMBIE_FLAG;
	if (target == "cone" || target == "conehead") return ZombieType::ZOMBIE_TRAFFIC_CONE;
	if (target == "pole" || target == "polevaulter" || target == "polevaulting") return ZombieType::ZOMBIE_POLEVAULTER;
	if (target == "bucket" || target == "buckethead" || target == "pail") return ZombieType::ZOMBIE_PAIL;
	if (target == "newspaper") return ZombieType::ZOMBIE_NEWSPAPER;
	if (target == "door" || target == "screendoor") return ZombieType::ZOMBIE_DOOR;
	if (target == "football") return ZombieType::ZOMBIE_FOOTBALL;
	if (target == "dancing" || target == "dancer" || target == "disco") return ZombieType::ZOMBIE_DANCER;
	if (target == "backup" || target == "backupdancer") return ZombieType::ZOMBIE_BACKUP_DANCER;
	if (target == "duckytube" || target == "ducky") return ZombieType::ZOMBIE_DUCKY_TUBE;
	if (target == "snorkel") return ZombieType::ZOMBIE_SNORKEL;
	if (target == "zomboni" || target == "zamboni") return ZombieType::ZOMBIE_ZAMBONI;
	if (target == "bobsled" || target == "bobsledteam") return ZombieType::ZOMBIE_BOBSLED;
	if (target == "dolphin" || target == "dolphinrider") return ZombieType::ZOMBIE_DOLPHIN_RIDER;
	if (target == "jack" || target == "jackinthebox") return ZombieType::ZOMBIE_JACK_IN_THE_BOX;
	if (target == "balloon") return ZombieType::ZOMBIE_BALLOON;
	if (target == "digger" || target == "miner") return ZombieType::ZOMBIE_DIGGER;
	if (target == "pogo") return ZombieType::ZOMBIE_POGO;
	if (target == "yeti") return ZombieType::ZOMBIE_YETI;
	if (target == "bungee") return ZombieType::ZOMBIE_BUNGEE;
	if (target == "ladder") return ZombieType::ZOMBIE_LADDER;
	if (target == "catapult") return ZombieType::ZOMBIE_CATAPULT;
	if (target == "garg" || target == "gargantuar") return ZombieType::ZOMBIE_GARGANTUAR;
	if (target == "imp") return ZombieType::ZOMBIE_IMP;
	if (target == "boss" || target == "zomboss") return ZombieType::ZOMBIE_BOSS;
	if (target == "giga" || target == "gigagargantuar" || target == "redeye" || target == "redeyedgargantuar")
		return ZombieType::ZOMBIE_REDEYE_GARGANTUAR;

	for (int i = 0; i < NUM_ZOMBIE_TYPES; ++i)
	{
		ZombieType zt = static_cast<ZombieType>(i);
		if (NormalizeKey(ZombieCanonicalName(zt)) == target)
			return zt;
	}
	return ZombieType::ZOMBIE_INVALID;
}

std::string ZombiePhaseName(ZombiePhase p)
{
	switch (p)
	{
	case ZombiePhase::PHASE_ZOMBIE_NORMAL: return "normal";
	case ZombiePhase::PHASE_ZOMBIE_DYING: return "dying";
	case ZombiePhase::PHASE_ZOMBIE_BURNED: return "burned";
	case ZombiePhase::PHASE_ZOMBIE_MOWERED: return "mowered";
	case ZombiePhase::PHASE_BUNGEE_DIVING:
	case ZombiePhase::PHASE_BUNGEE_DIVING_SCREAMING: return "bungee_diving";
	case ZombiePhase::PHASE_BUNGEE_AT_BOTTOM:
	case ZombiePhase::PHASE_BUNGEE_GRABBING: return "bungee_grabbing";
	case ZombiePhase::PHASE_BUNGEE_RISING: return "bungee_rising";
	case ZombiePhase::PHASE_POLEVAULTER_PRE_VAULT: return "pole_pre_vault";
	case ZombiePhase::PHASE_POLEVAULTER_IN_VAULT: return "pole_in_vault";
	case ZombiePhase::PHASE_POLEVAULTER_POST_VAULT: return "pole_post_vault";
	case ZombiePhase::PHASE_RISING_FROM_GRAVE: return "rising_from_grave";
	case ZombiePhase::PHASE_JACK_IN_THE_BOX_RUNNING: return "jack_running";
	case ZombiePhase::PHASE_JACK_IN_THE_BOX_POPPING: return "jack_popping";
	case ZombiePhase::PHASE_BOBSLED_SLIDING:
	case ZombiePhase::PHASE_BOBSLED_BOARDING: return "bobsled_sliding";
	case ZombiePhase::PHASE_POGO_BOUNCING:
	case ZombiePhase::PHASE_POGO_HIGH_BOUNCE_1:
	case ZombiePhase::PHASE_POGO_HIGH_BOUNCE_2:
	case ZombiePhase::PHASE_POGO_HIGH_BOUNCE_3:
	case ZombiePhase::PHASE_POGO_HIGH_BOUNCE_4:
	case ZombiePhase::PHASE_POGO_HIGH_BOUNCE_5:
	case ZombiePhase::PHASE_POGO_HIGH_BOUNCE_6:
	case ZombiePhase::PHASE_POGO_FORWARD_BOUNCE_2:
	case ZombiePhase::PHASE_POGO_FORWARD_BOUNCE_7: return "pogo_bouncing";
	case ZombiePhase::PHASE_NEWSPAPER_READING: return "newspaper_reading";
	case ZombiePhase::PHASE_NEWSPAPER_MADDENING:
	case ZombiePhase::PHASE_NEWSPAPER_MAD: return "newspaper_mad";
	case ZombiePhase::PHASE_DIGGER_TUNNELING:
	case ZombiePhase::PHASE_DIGGER_TUNNELING_PAUSE_WITHOUT_AXE: return "digging";
	case ZombiePhase::PHASE_DIGGER_RISING:
	case ZombiePhase::PHASE_DIGGER_RISE_WITHOUT_AXE:
	case ZombiePhase::PHASE_DIGGER_STUNNED: return "digger_rising";
	case ZombiePhase::PHASE_DIGGER_WALKING: return "digger_walking_right";
	case ZombiePhase::PHASE_DIGGER_WALKING_WITHOUT_AXE: return "digger_walking_left";
	case ZombiePhase::PHASE_DANCER_SNAPPING_FINGERS:
	case ZombiePhase::PHASE_DANCER_SNAPPING_FINGERS_WITH_LIGHT:
	case ZombiePhase::PHASE_DANCER_SNAPPING_FINGERS_HOLD:
	case ZombiePhase::PHASE_DANCER_WALK_TO_RAISE: return "dancer_summoning";
	case ZombiePhase::PHASE_DOLPHIN_RIDING: return "dolphin_riding";
	case ZombiePhase::PHASE_DOLPHIN_IN_JUMP: return "dolphin_jumping";
	case ZombiePhase::PHASE_SNORKEL_WALKING_IN_POOL: return "snorkel_submerged";
	case ZombiePhase::PHASE_SNORKEL_UP_TO_EAT:
	case ZombiePhase::PHASE_SNORKEL_EATING_IN_POOL: return "snorkel_eating";
	case ZombiePhase::PHASE_CATAPULT_LAUNCHING: return "catapult_launching";
	case ZombiePhase::PHASE_CATAPULT_RELOADING: return "catapult_reloading";
	case ZombiePhase::PHASE_GARGANTUAR_THROWING: return "gargantuar_throwing";
	case ZombiePhase::PHASE_GARGANTUAR_SMASHING: return "gargantuar_smashing";
	case ZombiePhase::PHASE_IMP_GETTING_THROWN:
	case ZombiePhase::PHASE_IMP_LANDING: return "imp_thrown";
	case ZombiePhase::PHASE_BALLOON_FLYING: return "balloon_flying";
	case ZombiePhase::PHASE_BALLOON_POPPING: return "balloon_popping";
	case ZombiePhase::PHASE_BALLOON_WALKING: return "balloon_walking";
	case ZombiePhase::PHASE_LADDER_CARRYING: return "ladder_carrying";
	case ZombiePhase::PHASE_LADDER_PLACING: return "ladder_placing";
	case ZombiePhase::PHASE_BOSS_ENTER: return "boss_enter";
	case ZombiePhase::PHASE_BOSS_IDLE: return "boss_idle";
	case ZombiePhase::PHASE_BOSS_SPAWNING: return "boss_spawning";
	case ZombiePhase::PHASE_BOSS_STOMPING: return "boss_stomping";
	case ZombiePhase::PHASE_BOSS_BUNGEES_ENTER: return "boss_bungees_enter";
	case ZombiePhase::PHASE_BOSS_BUNGEES_DROP: return "boss_bungees_drop";
	case ZombiePhase::PHASE_BOSS_BUNGEES_LEAVE: return "boss_bungees_leave";
	case ZombiePhase::PHASE_BOSS_DROP_RV: return "boss_drop_rv";
	case ZombiePhase::PHASE_BOSS_HEAD_ENTER: return "boss_head_enter";
	case ZombiePhase::PHASE_BOSS_HEAD_IDLE_BEFORE_SPIT: return "boss_head_before_spit";
	case ZombiePhase::PHASE_BOSS_HEAD_IDLE_AFTER_SPIT: return "boss_head_after_spit";
	case ZombiePhase::PHASE_BOSS_HEAD_SPIT: return "boss_head_spit";
	case ZombiePhase::PHASE_BOSS_HEAD_LEAVE: return "boss_head_leave";
	default: return "other_" + std::to_string(static_cast<int>(p));
	}
}

std::string PlantLayerName(SeedType t)
{
	if (t == SeedType::SEED_LILYPAD || t == SeedType::SEED_FLOWERPOT) return "under";
	if (t == SeedType::SEED_PUMPKINSHELL) return "pumpkin";
	return "normal";
}

std::string PlantUpgradePrerequisite(SeedType t)
{
	switch (t)
	{
	case SeedType::SEED_GATLINGPEA:    return "repeater";
	case SeedType::SEED_TWINSUNFLOWER: return "sunflower";
	case SeedType::SEED_GLOOMSHROOM:   return "fume_shroom";
	case SeedType::SEED_CATTAIL:       return "lily_pad";
	case SeedType::SEED_WINTERMELON:   return "melon_pult";
	case SeedType::SEED_GOLD_MAGNET:   return "magnet_shroom";
	case SeedType::SEED_SPIKEROCK:     return "spikeweed";
	case SeedType::SEED_COBCANNON:     return "kernel_pult (2 adjacent horizontal)";
	default:                           return "";
	}
}


std::string CoinTypeName(CoinType t)
{
	switch (t)
	{
	case CoinType::COIN_SUN:               return "sun";
	case CoinType::COIN_SMALLSUN:          return "small_sun";
	case CoinType::COIN_LARGESUN:          return "large_sun";
	case CoinType::COIN_SILVER:            return "silver_coin";
	case CoinType::COIN_GOLD:              return "gold_coin";
	case CoinType::COIN_DIAMOND:           return "diamond";
	case CoinType::COIN_FINAL_SEED_PACKET: return "final_seed_packet";
	case CoinType::COIN_TROPHY:            return "trophy";
	case CoinType::COIN_SHOVEL:            return "shovel";
	case CoinType::COIN_ALMANAC:           return "almanac";
	case CoinType::COIN_CARKEYS:           return "car_keys";
	case CoinType::COIN_NOTE:              return "note";
	case CoinType::COIN_PRESENT_PLANT:     return "present_plant";
	case CoinType::COIN_AWARD_MONEY_BAG:   return "money_bag";
	case CoinType::COIN_AWARD_PRESENT:     return "award_present";
	default:                               return "coin_" + std::to_string(static_cast<int>(t));
	}
}

std::string MowerStateName(LawnMowerState s)
{
	switch (s)
	{
	case LawnMowerState::MOWER_ROLLING_IN: return "rolling_in";
	case LawnMowerState::MOWER_READY:      return "ready";
	case LawnMowerState::MOWER_TRIGGERED:  return "triggered";
	case LawnMowerState::MOWER_SQUISHED:   return "squished";
	default:                               return "unknown";
	}
}

int NumBoardRows(Board* board) { return board ? (board->StageHas6Rows() ? 6 : 5) : 0; }

bool IsLiveEnemyZombie(const Zombie* z)
{
	return z && !z->mDead && !z->mMindControlled && z->mFromWave >= 0;
}

int CountLiveEnemyZombies(Board* board)
{
	if (!board) return 0;
	int count = 0;
	for (Zombie* z : board->mZombies)
		if (IsLiveEnemyZombie(z)) ++count;
	return count;
}

int64_t TotalPlantHealth(Board* board)
{
	if (!board) return 0;
	int64_t total = 0;
	for (Plant* p : board->mPlants)
		if (!p->mDead && !p->mSquished) total += std::max<int32_t>(0, p->mPlantHealth);
	return total;
}

int CollectDrops(Board* board, bool sunOnly, bool includeAward)
{
	if (!board) return 0;
	int collected = 0;
	for (Coin* c : board->mCoins)
	{
		if (c->mDead || c->mIsBeingCollected) continue;
		if (c->IsLevelAward()) { if (!includeAward) continue; }
		else if (sunOnly) { if (!c->IsSun()) continue; }
		else if (!c->IsSun() && !c->IsMoney()) continue;
		c->Collect();
		++collected;
	}
	return collected;
}


int CountLiveZombiesOfType(Board* b, ZombieType zt)
{
	if (!b) return 0;
	int count = 0;
	for (Zombie* z : b->mZombies)
		if (IsLiveEnemyZombie(z) && z->mZombieType == zt) ++count;
	return count;
}

int CountReadyCobs(Board* b)
{
	if (!b) return 0;
	int count = 0;
	for (Plant* p : b->mPlants)
		if (!p->mDead && !p->mSquished && p->mSeedType == SeedType::SEED_COBCANNON && p->mState == PlantState::STATE_COBCANNON_READY)
			++count;
	return count;
}

int CountTriggeredMowers(Board* b)
{
	if (!b) return 0;
	int count = 0;
	for (LawnMower* lm : b->mLawnMowers)
		if (!lm->mDead && lm->mMowerState == LawnMowerState::MOWER_TRIGGERED)
			++count;
	return count;
}


bool IsHighThreatZombie(ZombieType zt)
{
	switch (zt)
	{
	case ZombieType::ZOMBIE_GARGANTUAR:
	case ZombieType::ZOMBIE_REDEYE_GARGANTUAR:
	case ZombieType::ZOMBIE_ZAMBONI:
	case ZombieType::ZOMBIE_JACK_IN_THE_BOX:
	case ZombieType::ZOMBIE_BUNGEE:
	case ZombieType::ZOMBIE_BALLOON:
	case ZombieType::ZOMBIE_DIGGER:
	case ZombieType::ZOMBIE_CATAPULT:
	case ZombieType::ZOMBIE_FOOTBALL:
	case ZombieType::ZOMBIE_POGO:
	case ZombieType::ZOMBIE_LADDER:
		return true;
	default:
		return false;
	}
}


bool IsSeedChooserActive(LawnApp* app)
{
	return app &&
		app->mGameScene == GameScenes::SCENE_LEVEL_INTRO &&
		app->mBoard &&
		app->mBoard->ChooseSeedsOnCurrentLevel() &&
		app->mBoard->mCutScene &&
		app->mBoard->mCutScene->mSeedChoosing &&
		app->mSeedChooserScreen &&
		app->mSeedChooserScreen->mMouseVisible &&
		app->mSeedChooserScreen->mChooseState != SeedChooserState::CHOOSE_VIEW_LAWN;
}


SeedBankQuery ParseSeedBankQuery(const json& val)
{
	SeedBankQuery q;
	if (val.is_string())
	{
		std::string raw = val.get<std::string>();
		size_t colon = raw.find(':');
		if (colon != std::string::npos)
		{
			std::string prefix = NormalizeKey(raw.substr(0, colon));
			if (prefix == "imitater" || prefix == "imi")
			{
				SeedType target = ParseSeedType(json(raw.substr(colon + 1)));
				if (target != SeedType::SEED_NONE && target != SeedType::SEED_IMITATER)
				{
					q.valid = true;
					q.imitaterOnly = true;
					q.targetSeed = target;
				}
				return q;
			}
		}
	}
	SeedType st = ParseSeedType(val);
	if (st == SeedType::SEED_IMITATER)
	{
		q.valid = true;
		q.imitaterOnly = true;
		q.targetSeed = SeedType::SEED_NONE;
		return q;
	}
	if (st != SeedType::SEED_NONE)
	{
		q.valid = true;
		q.imitaterOnly = false;
		q.targetSeed = st;
	}
	return q;
}

int FindSeedSlotInBank(Board* b, const SeedBankQuery& q, bool preferActive)
{
	if (!b || !b->mSeedBank || !q.valid) return -1;
	int matchSlot = -1;
	for (int i = 0; i < b->mSeedBank->mNumPackets && i < SEEDBANK_MAX; ++i)
	{
		const SeedPacket& sp = b->mSeedBank->mSeedPackets[i];
		if (sp.mPacketType == SeedType::SEED_NONE) continue;
		bool matches = false;
		if (q.imitaterOnly)
		{
			if (sp.mPacketType == SeedType::SEED_IMITATER)
				matches = (q.targetSeed == SeedType::SEED_NONE || sp.mImitaterType == q.targetSeed);
		}
		else
		{
			SeedType eff = (sp.mPacketType == SeedType::SEED_IMITATER && sp.mImitaterType != SeedType::SEED_NONE)
				? sp.mImitaterType : sp.mPacketType;
			matches = (eff == q.targetSeed);
		}
		if (matches)
		{
			matchSlot = i;
			if (!preferActive || sp.mActive) break;
		}
	}
	return matchSlot;
}


} // namespace pvzp::mcp

#endif // PVZP_ENABLE_MCP
