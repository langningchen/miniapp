// Copyright (C) 2025 Langning Chen
//
// This file is part of miniapp.
//
// miniapp is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// miniapp is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with miniapp.  If not, see <https://www.gnu.org/licenses/>.

#pragma once

struct SettingsResponse
{
    std::string apiKey;
    std::string baseUrl;
    std::string modelName;
    int maxTokens;
    double temperature;
    double topP;
    std::string systemPrompt;
    bool webSearchEnabled;
    bool injectTime;
    int thinkingEffort;
    int protocol;
    bool askUserEnabled;

    SettingsResponse(std::string apiKey, std::string baseUrl,
                     std::string modelName, int maxTokens,
                     double temperature, double topP, std::string systemPrompt,
                     bool webSearchEnabled, bool injectTime, int thinkingEffort, int protocol,
                     bool askUserEnabled)
        : apiKey(apiKey), baseUrl(baseUrl), modelName(modelName),
          maxTokens(maxTokens), temperature(temperature), topP(topP),
          systemPrompt(systemPrompt), webSearchEnabled(webSearchEnabled),
          injectTime(injectTime), thinkingEffort(thinkingEffort), protocol(protocol),
          askUserEnabled(askUserEnabled) {}
};
