/*
 * Copyright (C) 2026 Zhou Qiankang <wszqkzqk@qq.com>
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This file is part of PvZ-Portable.
 */

#include "McpInternal.h"

#if defined(PVZP_ENABLE_MCP) && PVZP_ENABLE_MCP

#include <png.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>

namespace pvzp::mcp
{

namespace
{
void PngWriteToVector(png_structp pngPtr, png_bytep data, png_size_t length)
{
	auto* vec = static_cast<std::vector<uint8_t>*>(png_get_io_ptr(pngPtr));
	vec->insert(vec->end(), data, data + length);
}

} // namespace

std::string Base64Encode(const uint8_t* data, size_t len)
{
	static constexpr char TABLE[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	std::string out;
	out.reserve(((len + 2) / 3) * 4);
	for (size_t i = 0; i < len; i += 3)
	{
		uint32_t v = static_cast<uint32_t>(data[i]) << 16;
		if (i + 1 < len) v |= static_cast<uint32_t>(data[i + 1]) << 8;
		if (i + 2 < len) v |= static_cast<uint32_t>(data[i + 2]);
		out.push_back(TABLE[(v >> 18) & 0x3F]);
		out.push_back(TABLE[(v >> 12) & 0x3F]);
		out.push_back(i + 1 < len ? TABLE[(v >> 6) & 0x3F] : '=');
		out.push_back(i + 2 < len ? TABLE[v & 0x3F] : '=');
	}
	return out;
}


bool EncodeRgbToPng(const uint8_t* bottomUpRgb, int srcW, int srcH, int maxWidth, std::vector<uint8_t>& outPng, int& outW, int& outH)
{
	if (!bottomUpRgb || srcW <= 0 || srcH <= 0) return false;
	outW = srcW;
	outH = srcH;
	if (maxWidth > 0 && srcW > maxWidth)
	{
		outW = maxWidth;
		outH = std::max(1, static_cast<int>(std::llround(static_cast<double>(srcH) * maxWidth / srcW)));
	}

	std::vector<uint8_t> topDown(static_cast<size_t>(outW) * outH * 3);
	for (int y = 0; y < outH; ++y)
	{
		int srcY = std::clamp(srcH - 1 - static_cast<int>((static_cast<int64_t>(y) * srcH) / outH), 0, srcH - 1);
		for (int x = 0; x < outW; ++x)
		{
			int srcX = std::clamp(static_cast<int>((static_cast<int64_t>(x) * srcW) / outW), 0, srcW - 1);
			const uint8_t* s = bottomUpRgb + (static_cast<size_t>(srcY) * srcW + srcX) * 3;
			uint8_t* d = topDown.data() + (static_cast<size_t>(y) * outW + x) * 3;
			d[0] = s[0];
			d[1] = s[1];
			d[2] = s[2];
		}
	}

	std::vector<png_bytep> rows(outH);
	for (int y = 0; y < outH; ++y)
		rows[y] = topDown.data() + static_cast<size_t>(y) * outW * 3;

	png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
	if (!png) return false;
	png_infop info = png_create_info_struct(png);
	if (!info) { png_destroy_write_struct(&png, nullptr); return false; }
	if (setjmp(png_jmpbuf(png))) { png_destroy_write_struct(&png, &info); return false; }

	outPng.clear();
	png_set_write_fn(png, &outPng, PngWriteToVector, nullptr);
	png_set_IHDR(png, info, static_cast<png_uint_32>(outW), static_cast<png_uint_32>(outH),
		8, PNG_COLOR_TYPE_RGB, PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
	png_set_compression_level(png, 3);
	png_write_info(png, info);

	png_write_image(png, rows.data());
	png_write_end(png, nullptr);
	png_destroy_write_struct(&png, &info);
	return !outPng.empty();
}


// Safe JSON field accessors (never throw json::type_error on mismatched client types)
bool JsonGetBool(const json& obj, const char* key, bool def)
{
	auto it = obj.find(key);
	return (it != obj.end() && it->is_boolean()) ? it->get<bool>() : def;
}

int64_t JsonGetInt64(const json& obj, const char* key, int64_t def)
{
	auto it = obj.find(key);
	return (it != obj.end() && it->is_number_integer()) ? it->get<int64_t>() : def;
}

double JsonGetDouble(const json& obj, const char* key, double def)
{
	auto it = obj.find(key);
	if (it != obj.end() && it->is_number())
	{
		double v = it->get<double>();
		if (std::isfinite(v)) return v;
	}
	return def;
}

std::string JsonGetString(const json& obj, const char* key, const std::string& def)
{
	auto it = obj.find(key);
	return (it != obj.end() && it->is_string()) ? it->get<std::string>() : def;
}

bool ParseStrictInt(std::string_view s, int& out)
{
	if (s.empty()) return false;
	int val = 0;
	auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), val);
	if (ec != std::errc{} || ptr != s.data() + s.size()) return false;
	out = val;
	return true;
}


bool IsAllowedLocalHost(const std::string& host, uint16_t port)
{
	if (host.empty()) return false;
	std::string lower;
	lower.reserve(host.size());
	for (char c : host) lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
	std::string p = ":" + std::to_string(port);
	return lower == "127.0.0.1" || lower == ("127.0.0.1" + p) ||
		lower == "localhost" || lower == ("localhost" + p) ||
		lower == "[::1]" || lower == ("[::1]" + p);
}

bool IsJsonContentType(const std::string& ct)
{
	std::string lower;
	lower.reserve(ct.size());
	for (char c : ct) lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
	size_t start = lower.find_first_not_of(" \t");
	if (start == std::string::npos) return false;
	return lower.compare(start, 16, "application/json") == 0;
}


json MakeToolTextResult(const json& payload, bool isError)
{
	return {
		{"content", json::array({{{"type", "text"}, {"text", payload.dump()}}})},
		{"isError", isError}
	};
}

json MakeToolError(const std::string& msg)
{
	return MakeToolTextResult({{"error", msg}}, true);
}


void ApplyLocalHeaders(httplib::Response& res)
{
	// Localhost-only MCP server: do NOT emit wildcard Access-Control-Allow-Origin headers.
	res.set_header("Mcp-Session-Id", "pvz-portable-local");
}


} // namespace pvzp::mcp

#endif // PVZP_ENABLE_MCP
