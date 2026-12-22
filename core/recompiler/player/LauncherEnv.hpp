#pragma once

#include "EnvFile.hpp"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace rx::launcher::env {

struct Sources {
    std::string_view stored;
    std::string_view globalText;
    std::string_view gameText;
    bool gameIsGlobal = false;
    std::string_view shaderCacheFallback;
};

struct Plan {
    std::vector<EnvEntry> set;
    std::vector<std::string> unset;
    envfile::Result global;
    envfile::Result game;
    bool gameIsGlobal = false;
    std::vector<InvalidOverride> invalidStored;
};

inline constexpr std::string_view kMoltenVkSynchronousQueueSubmits = "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS";

inline Plan ForceSynchronousQueueSubmits(Plan plan) {
    const std::string_view upscale = Info(SettingId::Upscale).env;
    const auto selected = std::find_if(plan.set.begin(), plan.set.end(), [&](const EnvEntry& entry) { return entry.name == upscale; });
    if (selected == plan.set.end() || selected->value != "metalfx") return plan;
    std::erase(plan.unset, std::string(kMoltenVkSynchronousQueueSubmits));
    const auto it = std::find_if(plan.set.begin(), plan.set.end(),
        [&](const EnvEntry& entry) { return entry.name == kMoltenVkSynchronousQueueSubmits; });
    if (it == plan.set.end()) plan.set.push_back({std::string(kMoltenVkSynchronousQueueSubmits), "1"});
    else it->value = "1";
    return plan;
}

inline Plan Compose(const Sources& in) {
    Plan plan;
    plan.gameIsGlobal = in.gameIsGlobal;
    plan.global = envfile::Parse(in.globalText, envfile::SettingsKeys{});
    plan.game = in.gameIsGlobal ? plan.global : envfile::Parse(in.gameText, envfile::SettingsKeys{});
    TextBlobStore store;
    store.setBlob("", in.stored);
    Model model(store);
    plan.invalidStored = model.table("").invalid;
    std::vector<EnvEntry> vars = model.environment("", true);
    vars = envfile::ApplyFileOverrides(plan.global, vars);
    if (!in.gameIsGlobal) vars = envfile::ApplyFileOverrides(plan.game, vars);
    if (!in.shaderCacheFallback.empty()) {
        const std::string_view name = Info(SettingId::ShaderCacheDir).env;
        const auto it = std::find_if(vars.begin(), vars.end(), [&](const EnvEntry& entry) { return entry.name == name; });
        if (it == vars.end()) vars.push_back({std::string(name), std::string(in.shaderCacheFallback)});
        else if (it->value.empty()) it->value = std::string(in.shaderCacheFallback);
    }
    for (const EnvEntry& entry : vars) {
        if (entry.value.empty()) plan.unset.push_back(entry.name);
        else plan.set.push_back(entry);
    }
    return ForceSynchronousQueueSubmits(std::move(plan));
}

inline const envfile::Result& GlobalFile(const Plan& plan) { return plan.global; }

inline const envfile::Result& GameFile(const Plan& plan) { return plan.gameIsGlobal ? plan.global : plan.game; }

inline std::size_t InvalidLineCount(const Plan& plan) {
    return plan.global.invalid.size() + (plan.gameIsGlobal ? std::size_t{0} : plan.game.invalid.size());
}

inline std::size_t WarningCount(const Plan& plan) {
    return plan.global.warnings.size() + (plan.gameIsGlobal ? std::size_t{0} : plan.game.warnings.size());
}

inline bool FileLocks(const Plan& plan, SettingId id) {
    const std::string_view name = Info(id).env;
    return envfile::FileSets(plan.global, name) || (!plan.gameIsGlobal && envfile::FileSets(plan.game, name));
}

}  // namespace rx::launcher::env
