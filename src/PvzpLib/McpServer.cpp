/*
 * Copyright (C) 2026 Zhou Qiankang <wszqkzqk@qq.com>
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This file is part of PvZ-Portable.
 */

#include "McpServer.h"
#include "mcp/McpInternal.h"

McpServer::McpServer(LawnApp* theApp)
	: mImpl(std::make_unique<Impl>())
	, mApp(theApp)
{
}

McpServer::~McpServer()
{
	Stop();
}

bool McpServer::Start(uint16_t thePort)
{
#if defined(PVZP_ENABLE_MCP) && PVZP_ENABLE_MCP
	return mImpl->StartHttpServer(mApp, thePort, mRunning, mPort);
#else
	(void)thePort;
	return false;
#endif
}

void McpServer::Stop()
{
#if defined(PVZP_ENABLE_MCP) && PVZP_ENABLE_MCP
	mImpl->StopHttpServer(mRunning);
#endif
}

void McpServer::PollMainThread()
{
#if defined(PVZP_ENABLE_MCP) && PVZP_ENABLE_MCP
	mImpl->PollMainThread();
#endif
}

int McpServer::ComputeUpdateCount(int theDefaultCount)
{
#if defined(PVZP_ENABLE_MCP) && PVZP_ENABLE_MCP
	return mImpl->ComputeUpdateCount(mApp, theDefaultCount);
#else
	return theDefaultCount;
#endif
}

void McpServer::OnManualSpeedChanged()
{
#if defined(PVZP_ENABLE_MCP) && PVZP_ENABLE_MCP
	mImpl->OnManualSpeedChanged(mApp);
#endif
}

bool McpServer::OnAfterGameTick()
{
#if defined(PVZP_ENABLE_MCP) && PVZP_ENABLE_MCP
	return mImpl->OnAfterGameTick(mApp);
#else
	return true;
#endif
}

bool McpServer::HasPendingScreenshot() const
{
#if defined(PVZP_ENABLE_MCP) && PVZP_ENABLE_MCP
	return mImpl->hasPendingShot.load();
#else
	return false;
#endif
}

void McpServer::OnFramebufferCaptured(const uint8_t* theRgbData, int theWidth, int theHeight)
{
#if defined(PVZP_ENABLE_MCP) && PVZP_ENABLE_MCP
	mImpl->OnFramebufferCaptured(theRgbData, theWidth, theHeight);
#else
	(void)theRgbData;
	(void)theWidth;
	(void)theHeight;
#endif
}
