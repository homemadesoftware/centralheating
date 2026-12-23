#ifndef HEATINGSTATUS_H
#define HEATINGSTATUS_H

#include "HardwareAbstraction.h"
#include "DesiredStateParser.h"

// Everything HomeScreen/DiagnosticScreen need to render a frame, built once
// per refresh from CentralHeating.c's own state - keeps those two renderers
// as plain "status in, buffer out" functions with no reach-back into
// CentralHeating.c's globals.
typedef struct tagHeatingStatus
{
    DateTimeStruct currentDateTime;

    // Row 0 temperature. temperatureText is the existing full-precision
    // string (e.g. "44.31" or "NO_READING") for the Diagnostics screen;
    // temperatureValue/temperatureValid are the raw reading HomeScreen
    // reformats into its own compact 5-char field.
    const char* temperatureText;
    float temperatureValue;
    unsigned char temperatureValid;

    // zoneActive[i] is the effective state of zone i+1 - the raw thermostat
    // input OR'd with an unexpired boost, same formula ProcessHeating() uses
    // for the boiler-enable decision. Index 4 (zone 5) is only consulted by
    // the Diagnostics screen - the home screen has no mnemonic for it.
    unsigned char zoneActive[DESIRED_STATE_ZONE_COUNT];

    // Set when any zone is boost-active and still within its window - drives
    // the single home-screen BOOST flag.
    unsigned char boostActive;

    unsigned char outputState; // raw OUTPUT_* bitmask
    unsigned char hotWaterNeeded;

    const char* version;
    const char* bootId;
    const char* desiredStateId;
    unsigned long uptimeSeconds;

    // Not real yet - wifiConnected comes from a stubbed-on-Pico, real-in-
    // Simulator delegate; secondsSinceLastContact is tracked in
    // CentralHeating.c off whether the last-read network packet changed.
    unsigned char wifiConnected;
    unsigned long secondsSinceLastContact;
} HeatingStatus;

#endif
