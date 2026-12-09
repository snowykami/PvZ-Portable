#ifndef __PVZP_RL_FEATURES_H__
#define __PVZP_RL_FEATURES_H__

#include <cstdint>
#include <string>

#include "../ConstEnums.h"

class Board;
class LawnApp;
class Plant;
class Zombie;

namespace pvzp::rl
{

constexpr int kRows = 6;
constexpr int kCols = 9;
constexpr int kCells = kRows * kCols; // 54
constexpr int kGridChannels = 20;
constexpr int kGridDim = kGridChannels * kCells; // 1080 (layout: [C, H, W])
constexpr int kMaxSlots = 10;
constexpr int kSlotFeatDim = 20;
constexpr int kSlotsDim = kMaxSlots * kSlotFeatDim; // 200 (layout: [10, 20])
constexpr int kGlobalDim = 24;
constexpr int kTdObsDim = kGridDim + kSlotsDim + kGlobalDim; // 1304

constexpr int kPlantActionsStart = 1;
constexpr int kShovelActionsStart = 1 + kMaxSlots * kCells; // 541
constexpr int kCobActionsStart = kShovelActionsStart + kCells; // 595
constexpr int kTdNumActions = kCobActionsStart + kCells; // 649

constexpr uint32_t kPvzrFormatVersion = 2;
constexpr uint32_t kObsSchemaVersion = 2;
constexpr uint32_t kActionSchemaVersion = 2;
constexpr uint32_t kTdSchemaHash = 0x50565A32u; // "PVZ2" canonical schema tag

enum class ModelKind : uint32_t
{
	TD_UNIVERSAL = 1,
	DRAFT = 2,
	BOWLING = 3,
	VASEBREAKER = 4,
	IZOMBIE = 5,
	MINIGAME = 6,
};

enum class ModeRoute
{
	TD_UNIVERSAL,
	ZEN_GARDEN_RULE,
	UNSUPPORTED,
};

ModeRoute RouteGameMode(GameMode mode);
const char* ModeRouteName(ModeRoute route);

bool IsLiveEnemyZombie(const Zombie* z);
int ZombieTotalHp(const Zombie* z);
bool IsSunflowerType(SeedType st);
bool IsDefensiveType(SeedType st);
bool IsInstantType(SeedType st);
bool IsNocturnalMushroom(SeedType st);

int NumActiveRows(Board* b);
int CountSafeSunflowers(Board* b);
int CountReadyMowers(Board* b);
int CountNonInstantPlants(Board* b);
void AutoCollectResources(Board* b, bool collectAllCoins = false);

// Shared observation & action mask extraction (used identically by training and live F3)
void ExtractTdObservation(Board* b, float* outObs);
void BuildTdActionMask(Board* b, bool* outMask);

struct ActionOutcome
{
	bool executed = false;
	bool planted = false;
	bool shoveled = false;
	bool firedCob = false;
	bool startedLastStand = false;
	int plantCost = 0;
	SeedType seedType = SeedType::SEED_NONE;
	int row = -1;
	int col = -1;
};

ActionOutcome ExecuteTdAction(Board* b, int action);

// Deterministic caretaker for Zen Garden / Tree of Wisdom
void TickZenGardenRule(LawnApp* app, Board* b);

} // namespace pvzp::rl

#endif // __PVZP_RL_FEATURES_H__
