/*
 * Copyright (C) 2026 Zhou Qiankang <wszqkzqk@qq.com>
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This file is part of PvZ-Portable.
 */

#ifndef PVZP_MCPSERVER_H
#define PVZP_MCPSERVER_H

#include <atomic>
#include <cstdint>
#include <memory>

class LawnApp;

class McpServer
{
public:
	explicit McpServer(LawnApp* theApp);
	~McpServer();

	bool Start(uint16_t thePort = 28765);
	void Stop();

	bool IsRunning() const { return mRunning.load(); }
	uint16_t GetPort() const { return mPort; }

	// Run queued MCP tool calls on the game's main thread.
	void PollMainThread();

	// Control how many logic ticks execute in LawnApp::UpdateFrames().
	int ComputeUpdateCount(int theDefaultCount);
	void OnManualSpeedChanged();

	// Called right after each logic tick inside LawnApp::UpdateFrames().
	// Returns false if remaining ticks in this frame should stop immediately (e.g. early-stop triggered).
	bool OnAfterGameTick();

	// Framebuffer capture hook called from GLInterface::Flush() before SwapWindow.
	bool HasPendingScreenshot() const;
	void OnFramebufferCaptured(const uint8_t* theRgbData, int theWidth, int theHeight);

private:
	struct Impl;
	std::unique_ptr<Impl> mImpl;
	LawnApp* mApp;
	std::atomic<bool> mRunning{false};
	uint16_t mPort{0};
};

#endif
