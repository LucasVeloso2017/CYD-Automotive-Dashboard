// NVS em memoria: sobrevive ao bt_test_reboot, como a flash de verdade.
#pragma once
#include <map>
#include "Arduino.h"
extern std::map<std::string, std::string> g_nvs;
struct Preferences {
    bool begin(const char *, bool) { return true; }
    void end() {}
    String getString(const char *k, const char *def) {
        auto it = g_nvs.find(k);
        return it == g_nvs.end() ? String(def) : String(it->second.c_str());
    }
    void putString(const char *k, const char *v) { g_nvs[k] = v; }
};
