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

#include <jsmodules/JSCModuleExtension.h>
#include <jquick_config.h>

#include "AI/JSAI.hpp"
#include "Anki/JSAnki.hpp"
#include "Brightness/JSBrightness.hpp"
#include "IME/JSIME.hpp"
#include "ScanInput/JSScanInput.hpp"

using namespace JQUTIL_NS;

static std::vector<std::string> exportList = {"AI", "Anki", "Brightness", "IME", "ScanInput"};
static int module_init(JSContext *ctx, JSModuleDef *m)
{
    auto env = JQUTIL_NS::JQModuleEnv::CreateModule(ctx, m, "langningchen");
    env->setModuleExport("AI", createAI(env.get()));
    // Anki 背诵：牌组/卡片/排期/同步。耗时操作全部走 Promise，
    // 与 AI 模块同一套约定，JS 线程不会被阻塞。
    env->setModuleExport("Anki", createAnki(env.get()));
    // 极暗模式：直接读写 sysfs 背光亮度，绕开系统亮度下限。
    env->setModuleExport("Brightness", createBrightness(env.get()));
    env->setModuleExport("IME", createIME(env.get()));
    env->setModuleExport("ScanInput", createScanInput(env.get()));
    env->setModuleExportDone(JS_UNDEFINED, exportList);
    return 0;
}
DEF_MODULE_LOAD_FUNC_EXPORT(langningchen, module_init, exportList)

extern "C" JQUICK_EXPORT void custom_init_jsapis()
{
    registerCModuleLoader("langningchen", &langningchen_module_load);
}
