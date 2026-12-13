#pragma once
#include "dsp/Effects.h"
#include <vector>
#include <cmath>

struct PresetSlot
{
    int type = oc::FxNone;
    float mix = NAN;              // % (NAN = effect's default mix)
    float level = 0.0f;           // dB
    std::vector<float> values;    // real values in parameter order; NAN or missing = default
    bool bypass = false;
    const char* file = nullptr;   // NAM / IR file, relative to the OmniChain Library folder
    const char* fileB = nullptr;  // Cab IR Loader: second IR to blend with
};

struct PresetDef
{
    const char* name;
    std::vector<PresetSlot> slots;
    float inDb = 0.0f, outDb = 0.0f;
    // parallel routing: slots [split, merge) run as paths A / B (bit per slot in lanes = path B); split < 0 = serial
    int split = -1, merge = 0;
    unsigned lanes = 0;
    float levelA = -3.0f, levelB = -3.0f, panA = 0.0f, panB = 0.0f;
    float xoverHz = 0.0f;         // > 0: split by frequency (path A = lows, path B = highs)
};

const std::vector<PresetDef>& getFactoryPresets();
