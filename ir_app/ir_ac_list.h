#pragma once

#include <map>
#include <string>
#include <functional>

// AC Configuration Structure
struct AcConfig {
    const char* displayName;
    const char* objectId;
    const char* deleteBtnId;
    std::function<void(const char*, const char*, const char*)> registerHandler;
    std::function<void()> unregisterHandler;
};

// Global handler map - declared here, defined in ir_ac_list.cpp
extern const std::map<std::string, AcConfig> g_ir_ac_handlers;

