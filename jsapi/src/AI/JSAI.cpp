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

#include "JSAI.hpp"
#include "../DebugLog.hpp"
#include <fstream>
#include <sstream>
#include <iostream>

JSAI::JSAI() : AIObject(nullptr) {}

JSAI::~JSAI() {}

void JSAI::initialize(JQFunctionInfo &info)
{
    try
    {
        ASSERT(info.Length() == 0);
        std::lock_guard<std::mutex> lock(aiObjectMutex);

        // 每个页面都会调用 initialize()；重复重建会销毁仍被流式线程引用的
        // AI 实例（含数据库连接），表现为发消息或切换页面时闪退。
        // 这里做成幂等：已初始化时直接返回。
        if (AIObject)
        {
            info.GetReturnValue().Set(true);
            return;
        }

        AIObject = std::make_unique<AI>();
        info.GetReturnValue().Set(true);
    }
    catch (const std::exception &e)
    {
        info.GetReturnValue().ThrowInternalError(e.what());
    }
    catch (...)
    {
        info.GetReturnValue().ThrowInternalError("未知原生错误");
    }
}
void JSAI::getCurrentPath(JQFunctionInfo &info)
{
    try
    {
        AI *ai = getAIObject();
        ASSERT(ai != nullptr);
        ASSERT(info.Length() == 0);
        std::vector<ConversationNode> path = ai->getCurrentPath();
        Bson::array result;
        for (const auto &msg : path)
        {
            Bson::object msgObj = {
                {"id", msg.id},
                {"role", msg.role},
                {"stopReason", msg.stopReason},
                {"content", msg.content},
                {"reasoning", msg.reasoning},
                {"toolCalls", msg.toolCalls},
                {"citations", msg.citations},
                {"usage", msg.usage},
                {"parentId", msg.parentId},
                {"timestamp", std::to_string(msg.timestamp)}};
            Bson::array childIds;
            for (const auto &childId : msg.childIds)
                childIds.push_back(childId);
            msgObj["childIds"] = childIds;
            result.push_back(msgObj);
        }
        info.GetReturnValue().Set(result);
    }
    catch (const std::exception &e)
    {
        info.GetReturnValue().ThrowInternalError(e.what());
    }
    catch (...)
    {
        info.GetReturnValue().ThrowInternalError("未知原生错误");
    }
}
void JSAI::getChildNodes(JQFunctionInfo &info)
{
    try
    {
        AI *ai = getAIObject();
        ASSERT(ai != nullptr);
        ASSERT(info.Length() == 1);
        JSContext *ctx = info.GetContext();
        std::string nodeId = JQString(ctx, info[0]).getString();

        std::vector<std::string> childIds = ai->getChildren(nodeId);
        Bson::array result;
        for (const auto &id : childIds)
            result.push_back(id);
        info.GetReturnValue().Set(result);
    }
    catch (const std::exception &e)
    {
        info.GetReturnValue().ThrowInternalError(e.what());
    }
    catch (...)
    {
        info.GetReturnValue().ThrowInternalError("未知原生错误");
    }
}
void JSAI::switchToNode(JQFunctionInfo &info)
{
    try
    {
        AI *ai = getAIObject();
        ASSERT(ai != nullptr);
        ASSERT(info.Length() == 1);
        JSContext *ctx = info.GetContext();
        std::string nodeId = JQString(ctx, info[0]).getString();

        info.GetReturnValue().Set(ai->switchNode(nodeId));
    }
    catch (const std::exception &e)
    {
        info.GetReturnValue().ThrowInternalError(e.what());
    }
    catch (...)
    {
        info.GetReturnValue().ThrowInternalError("未知原生错误");
    }
}
void JSAI::getCurrentNodeId(JQFunctionInfo &info)
{
    try
    {
        ASSERT(AIObject != nullptr);
        ASSERT(info.Length() == 0);
        AI *ai = getAIObject();
        ASSERT(ai != nullptr);
        info.GetReturnValue().Set(ai->getCurrentNodeId());
    }
    catch (const std::exception &e)
    {
        info.GetReturnValue().ThrowInternalError(e.what());
    }
    catch (...)
    {
        info.GetReturnValue().ThrowInternalError("未知原生错误");
    }
}
void JSAI::getRootNodeId(JQFunctionInfo &info)
{
    try
    {
        ASSERT(AIObject != nullptr);
        ASSERT(info.Length() == 0);
        AI *ai = getAIObject();
        ASSERT(ai != nullptr);
        info.GetReturnValue().Set(ai->getRootNodeId());
    }
    catch (const std::exception &e)
    {
        info.GetReturnValue().ThrowInternalError(e.what());
    }
    catch (...)
    {
        info.GetReturnValue().ThrowInternalError("未知原生错误");
    }
}

void JSAI::getCurrentConversationId(JQFunctionInfo &info)
{
    try
    {
        AI *ai = getAIObject();
        ASSERT(ai != nullptr);
        info.GetReturnValue().Set(ai->getConversationId());
    }
    catch (const std::exception &e)
    {
        info.GetReturnValue().ThrowInternalError(e.what());
    }
    catch (...)
    {
        info.GetReturnValue().ThrowInternalError("未知原生错误");
    }
}

void JSAI::addUserMessage(JQAsyncInfo &info)
{
    try
    {
        ASSERT(AIObject != nullptr);
        ASSERT(info.Length() == 1);
        ASSERT(info[0].is_string());
        std::string userMessage = info[0].string_value();
        AI *ai = getAIObject();
        ASSERT(ai != nullptr);
        ai->addNode(ConversationNode::ROLE_USER, userMessage);
        info.post(true);
    }
    catch (const std::exception &e)
    {
        info.postError(e.what());
    }
    catch (...)
    {
        info.postError("未知原生错误");
    }
}
void JSAI::generateResponse(JQAsyncInfo &info)
{
    try
    {
        ASSERT(AIObject != nullptr);
        ASSERT(info.Length() == 0);
        // 两个事件分开推送：ai_reasoning_stream 是思考过程，ai_stream 是正文。
        AIStreamCallback callback = [this](const std::string &messageDelta, AIStreamChannel channel)
        {
            if (channel == AIStreamChannel::REASONING)
                publish("ai_reasoning_stream", messageDelta);
            else if (channel == AIStreamChannel::TOOL)
                publish("ai_tool_stream", messageDelta);
            else if (channel == AIStreamChannel::ASK_USER)
                publish("ai_ask_user", messageDelta);
            else if (channel == AIStreamChannel::CLIENT_TOOL)
                publish("ai_client_tool", messageDelta);
            else
                publish("ai_stream", messageDelta);
        };
        AI *ai = getAIObject();
        ASSERT(ai != nullptr);
        info.post(ai->generateResponse(callback));
    }
    catch (const std::exception &e)
    {
        DebugLog::kv("generate: exception", e.what());
        info.postError(e.what());
    }
    catch (...)
    {
        DebugLog::line("generate: exception=unknown");
        info.postError("未知原生错误");
    }
}
void JSAI::stopGeneration(JQFunctionInfo &info)
{
    try
    {
        AI *ai = getAIObject();
        ASSERT(ai != nullptr);
        ASSERT(info.Length() == 0);
        ai->stopGeneration();
        info.GetReturnValue().Set(true);
    }
    catch (const std::exception &e)
    {
        info.GetReturnValue().ThrowInternalError(e.what());
    }
    catch (...)
    {
        info.GetReturnValue().ThrowInternalError("未知原生错误");
    }
}
void JSAI::getModels(JQAsyncInfo &info)
{
    try
    {
        ASSERT(AIObject != nullptr);
        ASSERT(info.Length() == 0);
        AI *ai = getAIObject();
        ASSERT(ai != nullptr);
        Bson::array modelsArray;
        for (const auto &model : ai->getModels())
            modelsArray.push_back(model);
        info.post(modelsArray);
    }
    catch (const std::exception &e)
    {
        info.postError(e.what());
    }
    catch (...)
    {
        info.postError("未知原生错误");
    }
}
void JSAI::getUserBalance(JQAsyncInfo &info)
{
    try
    {
        ASSERT(AIObject != nullptr);
        ASSERT(info.Length() == 0);
        AI *ai = getAIObject();
        ASSERT(ai != nullptr);
        info.post(static_cast<double>(ai->getUserBalance()));
    }
    catch (const std::exception &e)
    {
        info.postError(e.what());
    }
    catch (...)
    {
        info.postError("未知原生错误");
    }
}

void JSAI::getConversationList(JQAsyncInfo &info)
{
    try
    {
        ASSERT(AIObject != nullptr);
        ASSERT(info.Length() == 0);
        Bson::array conversationsArray;
        AI *ai = getAIObject();
        ASSERT(ai != nullptr);
        auto response = ai->getConversationList();
        for (const auto &conv : response)
        {
            conversationsArray.push_back(Bson::object{
                {"id", conv.id},
                {"title", conv.title},
                {"createdAt", std::to_string(conv.createdAt)},
                {"updatedAt", std::to_string(conv.updatedAt)}});
        }
        info.post(conversationsArray);
    }
    catch (const std::exception &e)
    {
        info.postError(e.what());
    }
    catch (...)
    {
        info.postError("未知原生错误");
    }
}

void JSAI::createConversation(JQAsyncInfo &info)
{
    try
    {
        ASSERT(AIObject != nullptr);
        ASSERT(info.Length() <= 1);
        std::string title = "新对话";
        if (info.Length() == 1 && !info[0].string_value().empty())
            title = info[0].string_value();
        ASSERT(!title.empty());
        AI *ai = getAIObject();
        ASSERT(ai != nullptr);
        ai->createConversation(title);
        info.post(true);
    }
    catch (const std::exception &e)
    {
        info.postError(e.what());
    }
    catch (...)
    {
        info.postError("未知原生错误");
    }
}

void JSAI::loadConversation(JQAsyncInfo &info)
{
    try
    {
        ASSERT(AIObject != nullptr);
        ASSERT(info.Length() == 1);
        ASSERT(info[0].is_string());
        std::string conversationId = info[0].string_value();
        AI *ai = getAIObject();
        ASSERT(ai != nullptr);
        ai->loadConversation(conversationId);
        info.post(true);
    }
    catch (const std::exception &e)
    {
        info.postError(e.what());
    }
    catch (...)
    {
        info.postError("未知原生错误");
    }
}

void JSAI::deleteConversation(JQAsyncInfo &info)
{
    try
    {
        ASSERT(AIObject != nullptr);
        ASSERT(info.Length() == 1);
        ASSERT(info[0].is_string());
        std::string conversationId = info[0].string_value();
        AI *ai = getAIObject();
        ASSERT(ai != nullptr);
        ai->deleteConversation(conversationId);
        info.post(true);
    }
    catch (const std::exception &e)
    {
        info.postError(e.what());
    }
    catch (...)
    {
        info.postError("未知原生错误");
    }
}

void JSAI::updateConversationTitle(JQAsyncInfo &info)
{
    try
    {
        ASSERT(AIObject != nullptr);
        ASSERT(info.Length() == 2);
        ASSERT(info[0].is_string());
        ASSERT(info[1].is_string());
        std::string conversationId = info[0].string_value();
        std::string title = info[1].string_value();
        AI *ai = getAIObject();
        ASSERT(ai != nullptr);
        ai->updateConversationTitle(conversationId, title);
        info.post(true);
    }
    catch (const std::exception &e)
    {
        info.postError(e.what());
    }
    catch (...)
    {
        info.postError("未知原生错误");
    }
}

void JSAI::submitToolResults(JQAsyncInfo &info)
{
    // 自动工具执行完成后调用。参数是一个数组：
    // [{toolUseId, content, isError}, ...]
    try
    {
        ASSERT(AIObject != nullptr);
        ASSERT(info.Length() == 1);
        std::vector<BuiltinTools::ToolResult> results;
        if (info[0].is_array())
            for (const auto &item : info[0].array_items())
                if (item.is_object())
                {
                    BuiltinTools::ToolResult result;
                    result.toolUseId = item["toolUseId"].string_value();
                    result.content = item["content"].string_value();
                    result.isError = item["isError"].bool_value();
                    if (!result.toolUseId.empty())
                        results.push_back(result);
                }

        AI *ai = getAIObject();
        ASSERT(ai != nullptr);
        ai->submitToolResults(results);
        info.post(true);
    }
    catch (const std::exception &e)
    {
        DebugLog::kv("client_tool: exception", e.what());
        info.postError(e.what());
    }
    catch (...)
    {
        DebugLog::kv("client_tool: exception", "unknown");
        info.postError("未知原生错误");
    }
}

void JSAI::submitAskUser(JQAsyncInfo &info)
{
    // 用户在 ask_user 面板里选完（或输入完）后调用。
    // 原生层只负责把这次交互写进历史，真正的续答由界面接着调
    // generateResponse()——这样“追问”和普通一轮问答走同一条链路。
    try
    {
        ASSERT(AIObject != nullptr);
        ASSERT(info.Length() >= 3 && info.Length() <= 4);
        ASSERT(info[0].is_string());
        std::string toolUseId = info[0].string_value();

        // JQAsyncInfo 的参数已经是 Bson，不能再按 JSValue 处理
        // （它没有 GetContext，也没有 JQBson/JQString 那套包装）。
        std::vector<std::string> values;
        const Bson &valuesParam = info[1];
        if (valuesParam.is_array())
            for (const auto &item : valuesParam.array_items())
                if (item.is_string())
                    values.push_back(item.string_value());

        std::string freeText;
        if (info[2].is_string())
            freeText = info[2].string_value();

        std::vector<BuiltinTools::ToolResult> extraResults;
        if (info.Length() == 4 && info[3].is_array())
            for (const auto &item : info[3].array_items())
                if (item.is_object())
                {
                    BuiltinTools::ToolResult result;
                    result.toolUseId = item["toolUseId"].string_value();
                    result.content = item["content"].string_value();
                    result.isError = item["isError"].bool_value();
                    if (!result.toolUseId.empty())
                        extraResults.push_back(result);
                }

        AI *ai = getAIObject();
        ASSERT(ai != nullptr);
        ai->submitAskUser(toolUseId, values, freeText, extraResults);
        info.post(true);
    }
    catch (const std::exception &e)
    {
        DebugLog::kv("ask_user: exception", e.what());
        info.postError(e.what());
    }
    catch (...)
    {
        info.postError("未知原生错误");
    }
}

void JSAI::readDebugLog(JQFunctionInfo &info)
{
    // 日志只有设备上才有，界面上给一个“一键复制/查看”的入口，
    // 省得每次都要连 adb pull。只返回末尾一段，避免一次塞满 QuickJS 内存。
    try
    {
        int maxLines = 200;
        if (info.Length() >= 1)
        {
            JSContext *ctx = info.GetContext();
            maxLines = static_cast<int>(JQNumber(ctx, info[0]).getInt32());
        }
        if (maxLines <= 0)
            maxLines = 200;

        std::ifstream file(DebugLog::PATH);
        if (!file.is_open())
        {
            info.GetReturnValue().Set(std::string());
            return;
        }

        std::vector<std::string> lines;
        std::string line;
        while (std::getline(file, line))
            lines.push_back(line);

        const size_t begin = lines.size() > static_cast<size_t>(maxLines)
                                 ? lines.size() - static_cast<size_t>(maxLines)
                                 : 0;
        std::string joined;
        for (size_t index = begin; index < lines.size(); ++index)
        {
            joined += lines[index];
            joined += '\n';
        }
        info.GetReturnValue().Set(joined);
    }
    catch (const std::exception &e)
    {
        info.GetReturnValue().ThrowInternalError(e.what());
    }
    catch (...)
    {
        info.GetReturnValue().ThrowInternalError("未知原生错误");
    }
}

void JSAI::clearDebugLog(JQFunctionInfo &info)
{
    try
    {
        std::ofstream file(DebugLog::PATH, std::ios::trunc);
        file.close();
        info.GetReturnValue().Set(true);
    }
    catch (...)
    {
        info.GetReturnValue().Set(false);
    }
}

void JSAI::setSettings(JQFunctionInfo &info)
{
    try
    {
        ASSERT(AIObject != nullptr);
        ASSERT(info.Length() == 12);
        JSContext *ctx = info.GetContext();
        std::string apiKey = JQString(ctx, info[0]).getString();
        std::string baseUrl = JQString(ctx, info[1]).getString();
        std::string modelName = JQString(ctx, info[2]).getString();
        int maxTokens = JQNumber(ctx, info[3]).getInt32();
        double temperature = JQNumber(ctx, info[4]).getDouble();
        double topP = JQNumber(ctx, info[5]).getDouble();
        std::string systemPrompt = JQString(ctx, info[6]).getString();
        bool webSearchEnabled = JQBool(ctx, info[7]).getBool();
        bool injectTime = JQBool(ctx, info[8]).getBool();
        int thinkingEffort = JQNumber(ctx, info[9]).getInt32();
        int protocol = JQNumber(ctx, info[10]).getInt32();
        bool askUserEnabled = JQBool(ctx, info[11]).getBool();

        AI *ai = getAIObject();
        ASSERT(ai != nullptr);
        ai->setSettings(apiKey, baseUrl, modelName, maxTokens, temperature, topP, systemPrompt, webSearchEnabled, injectTime, thinkingEffort, protocol, askUserEnabled);
        info.GetReturnValue().Set(true);
    }
    catch (const std::exception &e)
    {
        info.GetReturnValue().ThrowInternalError(e.what());
    }
    catch (...)
    {
        info.GetReturnValue().ThrowInternalError("未知原生错误");
    }
}
void JSAI::getSettings(JQFunctionInfo &info)
{
    try
    {
        ASSERT(AIObject != nullptr);
        ASSERT(info.Length() == 0);
        AI *ai = getAIObject();
        ASSERT(ai != nullptr);
        SettingsResponse settings = ai->getSettings();
        info.GetReturnValue().Set(Bson::object{
            {"apiKey", settings.apiKey},
            {"baseUrl", settings.baseUrl},
            {"modelName", settings.modelName},
            {"maxTokens", settings.maxTokens},
            {"temperature", settings.temperature},
            {"topP", settings.topP},
            {"systemPrompt", settings.systemPrompt},
            {"webSearchEnabled", settings.webSearchEnabled},
            {"injectTime", settings.injectTime},
            {"thinkingEffort", settings.thinkingEffort},
            {"protocol", settings.protocol}});
    }
    catch (const std::exception &e)
    {
        info.GetReturnValue().ThrowInternalError(e.what());
    }
    catch (...)
    {
        info.GetReturnValue().ThrowInternalError("未知原生错误");
    }
}

extern JSValue createAI(JQModuleEnv *env)
{
    JQFunctionTemplateRef tpl = JQFunctionTemplate::New(env, "AI");
    tpl->InstanceTemplate()->setObjectCreator([]()
                                              { return new JSAI(); });

    tpl->SetProtoMethod("initialize", &JSAI::initialize);
    tpl->SetProtoMethod("getCurrentPath", &JSAI::getCurrentPath);
    tpl->SetProtoMethod("getChildNodes", &JSAI::getChildNodes);
    tpl->SetProtoMethod("switchToNode", &JSAI::switchToNode);
    tpl->SetProtoMethod("getCurrentNodeId", &JSAI::getCurrentNodeId);
    tpl->SetProtoMethod("getRootNodeId", &JSAI::getRootNodeId);
    tpl->SetProtoMethod("getCurrentConversationId", &JSAI::getCurrentConversationId);

    tpl->SetProtoMethodPromise("addUserMessage", &JSAI::addUserMessage);
    tpl->SetProtoMethodPromise("generateResponse", &JSAI::generateResponse);
    tpl->SetProtoMethodPromise("submitAskUser", &JSAI::submitAskUser);
    tpl->SetProtoMethodPromise("submitToolResults", &JSAI::submitToolResults);
    tpl->SetProtoMethod("stopGeneration", &JSAI::stopGeneration);
    tpl->SetProtoMethodPromise("getModels", &JSAI::getModels);
    tpl->SetProtoMethodPromise("getUserBalance", &JSAI::getUserBalance);

    tpl->SetProtoMethodPromise("getConversationList", &JSAI::getConversationList);
    tpl->SetProtoMethodPromise("createConversation", &JSAI::createConversation);
    tpl->SetProtoMethodPromise("loadConversation", &JSAI::loadConversation);
    tpl->SetProtoMethodPromise("deleteConversation", &JSAI::deleteConversation);
    tpl->SetProtoMethodPromise("updateConversationTitle", &JSAI::updateConversationTitle);

    tpl->SetProtoMethod("setSettings", &JSAI::setSettings);
    tpl->SetProtoMethod("getSettings", &JSAI::getSettings);
    tpl->SetProtoMethod("readDebugLog", &JSAI::readDebugLog);
    tpl->SetProtoMethod("clearDebugLog", &JSAI::clearDebugLog);

    JSAI::InitTpl(tpl);
    return tpl->CallConstructor();
}
