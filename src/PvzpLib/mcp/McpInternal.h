/*
 * Copyright (C) 2026 Zhou Qiankang <wszqkzqk@qq.com>
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This file is part of PvZ-Portable.
 */

#ifndef PVZP_MCP_INTERNAL_H
#define PVZP_MCP_INTERNAL_H

#include "../McpServer.h"

#if defined(PVZP_ENABLE_MCP) && PVZP_ENABLE_MCP

#include <httplib.h>
#include <nlohmann/json.hpp>

#include "../../ConstEnums.h"

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class Board;
class LawnApp;
class Zombie;

namespace pvzp::mcp
{

using json = nlohmann::json;

struct SpeedTelemetry
{
	std::string mode = "flow";
	bool aiPaused = false;
	bool aiSlowMo = false;
	bool safetyBraked = false;
	bool advancing = false;
	double currentSpeed = 1.0;
	double targetSpeed = 1.0;
	double thinkSpeed = 0.2;
	double combatSpeed = 1.0;
	double safeSpeed = 3.0;
	double maxSpeed = 20.0;
};

struct SeedBankQuery
{
	bool valid = false;
	bool imitaterOnly = false;
	SeedType targetSeed = SeedType::SEED_NONE; // SEED_NONE with imitaterOnly=true matches any imitater slot
};

// --- McpCodec.cpp ---
std::string Base64Encode(const uint8_t* data, size_t len);
bool EncodeRgbToPng(const uint8_t* bottomUpRgb, int srcW, int srcH, int maxWidth, std::vector<uint8_t>& outPng, int& outW, int& outH);
bool JsonGetBool(const json& obj, const char* key, bool def);
int64_t JsonGetInt64(const json& obj, const char* key, int64_t def);
double JsonGetDouble(const json& obj, const char* key, double def);
std::string JsonGetString(const json& obj, const char* key, const std::string& def = "");
bool ParseStrictInt(std::string_view s, int& out);
bool IsAllowedLocalHost(const std::string& host, uint16_t port);
bool IsJsonContentType(const std::string& ct);
void ApplyLocalHeaders(httplib::Response& res);
json MakeToolTextResult(const json& payload, bool isError = false);
json MakeToolError(const std::string& msg);

// --- McpNames.cpp ---
std::string NormalizeKey(std::string_view s);
std::string SceneName(GameScenes s);
std::string BackgroundName(BackgroundType b);
std::string PlantingReasonName(PlantingReason r);
std::string SeedCanonicalName(SeedType t);
std::string SeedShortCode(SeedType t);
SeedType ParseSeedType(const json& val);
std::string ZombieCanonicalName(ZombieType t);
ZombieType ParseZombieType(const json& val);
std::string ZombiePhaseName(ZombiePhase p);
std::string PlantLayerName(SeedType t);
std::string PlantUpgradePrerequisite(SeedType t);
std::string CoinTypeName(CoinType t);
std::string MowerStateName(LawnMowerState s);
int NumBoardRows(Board* board);
bool IsLiveEnemyZombie(const Zombie* z);
int CountLiveEnemyZombies(Board* board);
int CountLiveZombiesOfType(Board* board, ZombieType zt);
int CountReadyCobs(Board* board);
int CountTriggeredMowers(Board* board);
int64_t TotalPlantHealth(Board* board);
int CollectDrops(Board* board, bool sunOnly, bool includeAward);
bool IsHighThreatZombie(ZombieType zt);
bool IsSeedChooserActive(LawnApp* app);
SeedBankQuery ParseSeedBankQuery(const json& val);
int FindSeedSlotInBank(Board* b, const SeedBankQuery& q, bool preferActive = true);

// --- McpAlmanac.cpp ---
const char* GetGuideCountersMarkdown();
const char* GetGuideFormationsMarkdown();
json BuildPlantAlmanacEntry(SeedType st, Board* board);
json BuildZombieAlmanacEntry(ZombieType zt);
json BuildAlmanacJson(Board* board, const std::string& category, const std::string& query);

enum class ObserveMode
{
	Full,
	Compact,
	Diff
};

struct PlantSnapshot
{
	int row = 0;
	int col = 0;
	SeedType seed = SeedType::SEED_NONE;
	std::string layer;
	int hp = 0;
	int maxHp = 0;
};

struct ObserveBaseline
{
	const Board* boardPtr = nullptr;
	int level = -1;
	int survivalStage = -1;
	int sun = -1;
	int wave = -1;
	std::unordered_map<uint32_t, PlantSnapshot> plants;
	bool valid = false;
};

struct QueuedPlantOrder
{
	SeedBankQuery query;
	std::string seedLabel;
	int row = 0;
	int col = 0;
	int expiresAtMainCounter = -1; // -1 = no expiry
};

struct ReflexConfig
{
	bool autoRepairPumpkin = false;
	int pumpkinRepairHpPct = 35;
	bool autoRepairWallnut = false;
	int wallnutRepairHpPct = 35;
	bool autoCounterBossBall = false;
	std::vector<QueuedPlantOrder> plantQueue;
};

struct TraceEntry
{
	uint64_t seq = 0;
	int64_t timestampMs = 0;
	std::string kind; // "tool", "reflex", "pacing"
	std::string name;
	json args = json::object();
	int durationMs = 0;
	bool isError = false;
	std::string summary;
};

// --- McpObserve.cpp ---
ObserveMode ParseObserveMode(std::string_view s, ObserveMode def = ObserveMode::Full);
std::string ObserveModeName(ObserveMode m);
json BuildStatusJson(LawnApp* app, const SpeedTelemetry& st);
std::string BuildAsciiBoard(Board* b);
json BuildObserveJson(LawnApp* app, const SpeedTelemetry& st, bool includeAscii,
	ObserveMode mode = ObserveMode::Full, ObserveBaseline* baseline = nullptr,
	const std::vector<json>* reflexEvents = nullptr);

// --- McpReflex.cpp ---
bool TryPlantFromSlot(LawnApp* app, int slot, int row, int col, std::string* errOut = nullptr);
bool IsBossBallActive(Board* b, bool* outIsFireBall = nullptr, int* outRow = nullptr);
bool IsBossHeadVulnerable(Board* b);
int CountConveyorPackets(Board* b, SeedType filter = SeedType::SEED_NONE);
bool IsLevelEnding(Board* b);
int EstimateZombieSpeedPxPerSec(const Zombie* z);

// --- McpProtocol.cpp ---
bool IsKnownToolName(std::string_view name);
json BuildToolsList();

} // namespace pvzp::mcp

struct McpServer::Impl
{
	using json = pvzp::mcp::json;

	enum class SpeedMode
	{
		Flow,
		Fixed,
		StepPause
	};

	enum class IdleMode
	{
		SlowMo,
		Pause,
		Run
	};

	struct MainTask
	{
		std::function<void()> run;
		std::function<void()> cancel;
	};

	struct AdvanceJob
	{
		uint64_t id = 0;
		int remainingTicks = 0;
		int elapsedTicks = 0;
		bool useAutoSpeed = true;
		double explicitSpeed = 2.0;
		bool autoCollect = true;
		IdleMode idleMode = IdleMode::SlowMo;
		int collectedCount = 0;

		bool stopOnZombieSpawned = false;
		int initialZombieCount = 0;
		std::vector<ZombieType> stopOnZombieTypes;
		std::vector<int> initialZombieTypeCounts;
		int stopOnZombieCrossedCol = -1;
		bool stopOnWaveChanged = false;
		int initialWave = 0;
		bool stopOnCobReady = false;
		int initialReadyCobs = 0;
		bool stopOnMowerTriggered = false;
		int initialTriggeredMowers = 0;
		int stopOnSunAtLeast = -1;
		pvzp::mcp::SeedBankQuery stopOnSeedQuery;
		int stopOnSeedSlot = -1;
		bool stopOnPlantDamaged = false;
		int64_t initialPlantHp = 0;
		bool stopOnSeedChooserReady = false;
		bool stopOnSceneChanged = true;
		GameScenes initialScene = GameScenes::SCENE_LOADING;

		// v2 real-time wake conditions
		pvzp::mcp::ObserveMode observeMode = pvzp::mcp::ObserveMode::Full;
		bool includeAscii = true;
		bool stopOnBossBallSpawned = false;
		bool initialBossBallActive = false;
		bool stopOnBossHeadDown = false;
		bool initialBossHeadVulnerable = false;
		bool stopOnConveyorReady = false;
		SeedType stopOnConveyorSeed = SeedType::SEED_NONE;
		int initialConveyorCount = 0;
		int stopOnPlantHpBelowPct = -1;
		SeedType stopOnPlantHpFilter = SeedType::SEED_NONE;
		std::unordered_set<uint32_t> initialLowHpPlants;
		bool stopOnLevelComplete = false;
		bool initialLevelEnding = false;

		std::promise<json> promise;
	};

	httplib::Server httpServer;
	std::thread serverThread;

	std::mutex queueMutex;
	std::queue<MainTask> mainTasks;
	bool shuttingDown = false;
	uint64_t nextAdvanceId = 1;

	// Pacing & Bullet-Time Flow state (main-thread only)
	bool aiControlActive = false;
	SpeedMode speedMode = SpeedMode::Flow;
	bool aiPaused = false;
	bool aiSlowMo = false;
	bool slowMoSafetyBraked = false;
	bool slowMoEmergencyFrozen = false;
	int slowMoElapsedTicks = 0;
	double fixedSpeed = 1.0;
	double thinkSpeed = 0.2;
	double combatSpeed = 1.0;
	double safeSpeed = 3.0;
	double maxSpeed = 20.0;
	int slowMoMaxGameTicks = 300; // 3.0s game time (~15s real time at 0.2x)
	double currentSpeed = 1.0;
	double targetSpeed = 1.0;
	double tickAccumulator = 0.0;
	int gearHoldTicks = 0;
	int gearDirection = 0; // +1 accelerating, -1 decelerating, 0 steady
	bool audioPausedByAi = false;

	std::unique_ptr<AdvanceJob> activeAdvance;

	// Standing orders / millisecond reflexes (main-thread only)
	pvzp::mcp::ReflexConfig reflex;
	const Board* reflexBoardPtr = nullptr;
	int reflexBoardLevel = -1;
	int reflexSurvivalStage = -1;
	std::vector<json> pendingReflexEvents;

	// Diff observation baseline (main-thread only)
	pvzp::mcp::ObserveBaseline observeBaseline;

	// Built-in audit & pacing trace ring buffer (thread-safe)
	static constexpr size_t kMaxTraceEntries = 64;
	std::mutex traceMutex;
	uint64_t nextTraceSeq = 1;
	std::deque<pvzp::mcp::TraceEntry> traceLog;

	// Pending screenshot capture
	std::mutex shotMutex;
	std::atomic<bool> hasPendingShot{false};
	uint64_t shotGeneration = 0;
	int shotMaxWidth = 800;
	std::optional<std::promise<json>> shotPromise;

	// --- McpPacing.cpp ---
	std::string SpeedModeName() const;
	pvzp::mcp::SpeedTelemetry GetSpeedTelemetry() const;
	static bool IsEmergencyDanger(Board* b);
	static bool IsCrazyDaveActive(LawnApp* app);
	static bool IsInteractiveIntro(LawnApp* app);
	static bool IsPureCutscene(LawnApp* app);
	double ComputeCutsceneSpeed() const;
	double ComputeBoardAutoSpeed(LawnApp* app) const;
	int StepSmoothedTicks(double desiredSpeed, int defaultCount, int maxAllowedTicks);
	void TouchAiActivity();
	void ApplyAiAudioPause(LawnApp* app, bool pause);
	void FinishAdvanceJob(LawnApp* app, const std::string& reason);
	bool CheckSeedReady(Board* b, const pvzp::mcp::SeedBankQuery& q, int slot);
	int ComputeUpdateCount(LawnApp* app, int theDefaultCount);
	void OnManualSpeedChanged(LawnApp* app);
	bool OnAfterGameTick(LawnApp* app);

	// --- McpToolsControl.cpp ---
	json RunOnMainThread(std::function<json()> fn, int timeoutMs = 15000);
	void CancelPendingJobsOnShutdown();
	void PollMainThread();
	json ExecuteToolSync(LawnApp* app, const std::string& name, const json& args);
	json HandleAdvanceTool(LawnApp* app, const json& args);
	json HandleScreenshotTool(LawnApp* app, const json& args);
	void OnFramebufferCaptured(const uint8_t* theRgbData, int theWidth, int theHeight);

	// --- McpToolsGameplay.cpp ---
	json ExecuteGameplayToolSync(LawnApp* app, const std::string& name, const json& args);

	// --- McpReflex.cpp ---
	void RunStandingReflexes(LawnApp* app);
	void ResetReflexQueueForNewLevel(Board* b);
	json ExecuteSetReflexesTool(LawnApp* app, const json& args);
	void RecordTrace(const std::string& kind, const std::string& name, const json& args, int durationMs, bool isError, const std::string& summary);
	json BuildTraceJson(size_t limit, bool clearAfter);

	// --- McpProtocol.cpp ---
	json HandleJsonRpc(LawnApp* app, const json& req, bool& isNotification);
	bool StartHttpServer(LawnApp* app, uint16_t thePort, std::atomic<bool>& runningFlag, uint16_t& outPort);
	void StopHttpServer(std::atomic<bool>& runningFlag);
};

#else

struct McpServer::Impl {};

#endif // PVZP_ENABLE_MCP

#endif // PVZP_MCP_INTERNAL_H
