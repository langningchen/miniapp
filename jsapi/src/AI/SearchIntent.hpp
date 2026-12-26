// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// Licensed under GPL-3.0-or-later.

#pragma once

#include <string>

// 判断用户最新一句话是否明确需要联网搜索。
//
// 为什么需要它：DeepSeek 的 Messages 兼容接口在多轮对话里同时声明
// deepseek_web_search 和客户端工具时，会把联网搜索工具从模型可见的
// 工具列表里拿掉（实测：单轮可用，多轮 + 客户端工具就只剩客户端工具，
// 模型会回答“我没有联网搜索功能”）。
//
// 因此带搜索意图的回合改为只声明 deepseek_web_search，客户端工具
// 这一轮不声明；其余回合照常声明客户端工具。宁可少一次工具能力，
// 也不能让“搜一下”变成模型声称自己不会搜索。
bool needsWebSearch(const std::string &text);
