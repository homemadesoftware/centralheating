#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include "../Common/HardwareAbstraction.h"
#include "../Common/DateTime.h"
#include "../Common/MenuMgr.h"
#include "../Common/CentralHeatingMenus.h"
#include "../Common/StringUtils.h"
#include "../Common/OutputPins.h"
#include "../Common/StatusBuilder.h"
#include "../Common/DesiredStateParser.h"
#include "../Common/DisplayLayout.h"
#include "../Common/HeatingStatus.h"
#include "../Common/HomeScreen.h"
#include "../Common/DiagnosticScreen.h"
#include "../Common/SyncClockScreen.h"
#include "../Common/ClockSyncGuard.h"

#define COMPILED_AT "20261226"


#define TEMPERATURE_BUFFER_SIZE     16
// Bumped 384 -> 512 when zb1-zb5/hwb were added to the outbound status -
// the original 384 left only ~16 bytes of worst-case headroom once those
// 6 lines were counted (fulfilled-state-id's 48-char id plus the rest of
// the existing fields already used close to 300 of it), which was too
// tight to silently trust going forward. Matches udp-lambda-bridge's own
// UDP_MODULE_MAX_RECEIVE_BUFFER (udp_io.h), which was already 512.
#define NETWORK_BUFFER_SIZE         512
#define DESIRED_STATE_SIZE          32
#define DESIRED_STATE_ID_SIZE       64
#define ISO_DATE_SIZE               20
#define BOOT_ID_SIZE                (ISO_DATE_SIZE + 12)

// Timer cookies
#define RTCUPDATECOOKIE		    1
#define PROCESSHEATING  	    2
#define SCREENACTIVITY   	    3
#define READKEYSBUFFERCOOKIE    4
#define HEARTBEATCOOKIE         5
#define STATUSREPORTCOOKIE      6



// Screen constants
#define SCREEN_HOME         1
#define SCREEN_SETDATE      2
#define SCREEN_SETTIME      3
#define SCREEN_OUTPUTTEST   4
#define SCREEN_DIAGNOSTICS  5
#define SCREEN_SYNCCLOCK    6

// How long "Sync Clock" waits for the next UDP exchange with the hub before
// giving up - see QUACK.md's "Clock sync" section. STATUSREPORTCOOKIE's own
// send/receive cycle runs roughly once a second, so this comfortably covers
// a few retries without feeling like it hangs.
#define CLOCKSYNC_TIMEOUT_SECONDS 20

// How old the data behind "ca" may be before Sync Clock refuses to apply
// it - see QUACK.md's "Clock sync" section. Judged against uptime, not the
// RTC, since that's the clock this feature exists to fix. This is also
// what bounds the size of any single correction: real drift accumulates
// slowly, so 12 hours of it is still small - there's no separate cap on
// the delta's magnitude.
#define CLOCKSYNC_MAX_DATA_AGE_SECONDS (12UL * 60UL * 60UL)


// The boiler stops the pump 5 minutes after the boiler stops.
// We need an open valve (HOT WATER) to prevent overheat - 5 minutes and 10 seconds
#define POST_SWITCH_OFF_PUMP_OVERRUN ((5 * 60) + 10) 

    

// Globals
unsigned char screenBuffer[DISPLAY_BUFFER_SIZE + 1];
unsigned char temperatureBuffer[TEMPERATURE_BUFFER_SIZE];
float lastTemperatureValue;
unsigned char lastTemperatureValid;
unsigned char lastKeys;
unsigned char currentScreen;
unsigned char flashDateTime;
unsigned char lastInputState;
unsigned char lastOutputState;
unsigned char hotWaterNeeded;
DateTimeStruct currentDateTime;
DateTimeStruct provideHotwaterUntil;
DateTimeStruct pumpRunOffUntil;
DateTimeStruct zoneBoostUntil[DESIRED_STATE_ZONE_COUNT];
unsigned char lastDesiredStateId[DESIRED_STATE_ID_SIZE];
unsigned char bootId[BOOT_ID_SIZE];

// The desired-state document is a full snapshot (every zone-boost-N line is
// always present, whether or not that zone is actually being changed by this
// particular write - see DesiredStateDocument.Serialize()), and any write at
// all bumps the shared desired-state-id, causing the whole document to be
// reprocessed - not just the field that changed. Without tracking what's
// already been acted on, a zone that was boosted once and never explicitly
// cancelled would get silently re-armed by every later, unrelated write
// (another zone's boost, a hot-water toggle, ...), since its stored duration
// is still sitting there non-zero.
unsigned char lastAppliedDesiredState[DESIRED_STATE_SIZE];
// Only the zero/non-zero transition matters - a zone that's already boosted
// ignores further boost requests for itself (no extending/re-arming), and
// only a genuine 0 -> non-zero edge arms it. So this just tracks that edge,
// not the duration value itself.
unsigned char zoneBoostActive[DESIRED_STATE_ZONE_COUNT];

// "Sync Clock" menu state - see QUACK.md's "Clock sync" section. Armed by
// MENUID_SYNCCLOCK's MENU_SUBMENUENTER, resolved (synced or rejected) by
// ReportStatusAndProcessDesiredState/the SCREENACTIVITY tick below, and
// reset back to CLOCKSYNC_IDLE by MENUID_SYNCCLOCK's MENU_SUBMENUEXIT
// ("Return") - which also cancels a still-pending wait, since leaving the
// screen is the only cancel gesture this has.
unsigned char clockSyncState;
int clockSyncSecondsRemaining;
long clockSyncAppliedDeltaSeconds;
DateTimeStruct clockSyncBefore;
DateTimeStruct clockSyncAfter;

// DecideClockSyncAction's inputs/output - see ClockSyncGuard.h. Updated
// whenever the desired-state id actually changes (regardless of whether
// Sync Clock is even in use), so the age check reflects "how long since
// the hub last wrote anything", not just "since the menu was opened".
unsigned long lastDesiredStateIdChangedAtUptimeSeconds;
unsigned char hasSeenAnyDesiredState;
unsigned char lastSyncedDesiredStateId[DESIRED_STATE_ID_SIZE];
unsigned char clockSyncRejectReason;


// Helpers
void DisplayMenuOnHardware();
void HandleMenuCommand(int menuItem, int eventType);
void PartialWriteToScreen(int row, int col, int maxLen, char *information);
void ClearTopLine();
void ClearContentRows();
void RefreshScreen();
void PreviewDateAdjustment();
void PreviewTimeAdjustment();
void TestAndDisplay(char *description, unsigned char output);
void GetZoneActiveStates(unsigned char* zoneActive);
void BuildHeatingStatus(HeatingStatus* status);
void ProcessHeating();
void StartHotWater(int durationSeconds);
void StopHotWater();
void StartZoneBoost(int zoneIndex, int durationSeconds);
void StopZoneBoost(int zoneIndex);
unsigned char IsZoneBoostActive(int zoneIndex);
void ReadTemperatureData();
void ReportStatusAndProcessDesiredState();
void ResetDateTime(DateTimeStruct* dt);



void STDCALL UserProgram()
{
	int i;

    
	// First time initialisation
    // Initialise globals
    lastKeys = 0;
    currentScreen = 0;
    flashDateTime = 0;
    lastInputState = 0;
    lastOutputState = 0;
    clockSyncState = CLOCKSYNC_IDLE;
    hasSeenAnyDesiredState = 0;
    lastSyncedDesiredStateId[0] = 0;

    // Reset the hot water timing
    provideHotwaterUntil.day = 0;
    provideHotwaterUntil.dayOfWeek = 0;
    provideHotwaterUntil.hours = 0;
    provideHotwaterUntil.minutes = 0;
    provideHotwaterUntil.month = 0;
    provideHotwaterUntil.seconds = 0;
    provideHotwaterUntil.year = 0;

    // Reset zone boosts - year 0 is the same "already expired" sentinel
    // StopHotWater() uses, since CompareDateTime() returns on the year
    // field alone whenever the years differ.
    for (i = 0; i < DESIRED_STATE_ZONE_COUNT; ++i)
    {
        ResetDateTime(&zoneBoostUntil[i]);
        zoneBoostActive[i] = 0;
    }
    lastAppliedDesiredState[0] = 0;


    // Stuff screen with blanks
	for (i = 0; i < DISPLAY_BUFFER_SIZE; ++i)
    {
        screenBuffer[i] = ' ';
    }

    pWriteDisplayBuffer(screenBuffer);


    // Reset to home screen
    currentScreen = SCREEN_HOME;

    // Do the registrations
    pRegisterForTimer(RTCUPDATECOOKIE, 400, Callback);

    // Does the hardware support multiple key reads?
    pRegisterForTimer(READKEYSBUFFERCOOKIE, 10, Callback);
	pRegisterForTimer(PROCESSHEATING, 1000, Callback);
    pRegisterForTimer(SCREENACTIVITY, 1000, Callback);
    pRegisterForTimer(HEARTBEATCOOKIE, 330, Callback);
    pRegisterForTimer(STATUSREPORTCOOKIE, 1000, Callback);


    // Init menu defs
    BuildCentralHeatingMenuDefinitions();

    
    InitialiseMenuController();
    RefreshScreen();
    DisplayMenuOnHardware();


}


void STDCALL Callback(int cookie)
{
	int keys;
    unsigned char keysBuffer[16];
    unsigned char readCount;
    
    switch (cookie)
    {
       case RTCUPDATECOOKIE :
           if (currentScreen == SCREEN_SETDATE)
           {
               if (flashDateTime)
               {
                    ClearTopLine();
                    flashDateTime = 0;
               }
               else
               {
                   PreviewDateAdjustment(); 
                   flashDateTime = 1;
               }
               
           }
           else if (currentScreen == SCREEN_SETTIME)
           {
               if (flashDateTime)
               {
                    ClearTopLine();
                    flashDateTime = 0;
               }
               else
               {
                    PreviewTimeAdjustment();
                    flashDateTime = 1;
               }
           }
           break;

       case READKEYSBUFFERCOOKIE :
           for (unsigned char i = 0; i < 16; ++i)
           {
               keysBuffer[i] = 0;
           }
           pGetWaitingKeys(keysBuffer, &readCount);
           if (readCount != 0xff)
           {
               for (unsigned char i = 0; i < readCount; ++i)
               {
                   unsigned char keys = keysBuffer[i];
                   if (keys == KEY_LEFT)
                   {
                       MenuNavigation(NAVTYPE_LEFT);
                   }
                   else if (keys == KEY_SELECT)
                   {
                       MenuNavigation(NAVTYPE_SELECTITEM);
                   }
                   else if (keys == KEY_RIGHT)
                   {
                       MenuNavigation(NAVTYPE_RIGHT);
                   }
                   else if (keys == KEY_FIRE && currentScreen != SCREEN_OUTPUTTEST)
                   {
                       StartHotWater(30 * 60);
                   }
                   DisplayMenuOnHardware();
               }
           }
           break;
           

	   case PROCESSHEATING :
           if (currentScreen != SCREEN_OUTPUTTEST)
           {
               ProcessHeating();
           }
       	   break;

       case SCREENACTIVITY :
           if (clockSyncState == CLOCKSYNC_WAITING)
           {
               if (clockSyncSecondsRemaining > 0)
               {
                   --clockSyncSecondsRemaining;
               }
               else
               {
                   // clockSyncRejectReason already holds whatever
                   // DecideClockSyncAction last decided, from this same
                   // tick cycle in ReportStatusAndProcessDesiredState - no
                   // separate "no response at all" case, since that's
                   // already covered by hasSeenAnyDesiredState.
                   clockSyncState = CLOCKSYNC_REJECTED;
               }
           }
           RefreshScreen();
           break;

       case HEARTBEATCOOKIE: 
           pHeartBeat();
           break;

       case STATUSREPORTCOOKIE:
           ReadTemperatureData();
           ReportStatusAndProcessDesiredState();
           break;

    }
}

 

void DisplayMenuOnHardware()
{
    // Renders the menu on the buffer, included scrolling - always docked
    // onto the last row, same as every screen.
    char buffer[DISPLAY_COLS + 1];
    int i, j;
    int menuRowOffset = (DISPLAY_ROWS - 1) * DISPLAY_COLS;

    RenderMenuOnBuffer(buffer, DISPLAY_COLS);

    j = 0;
    for (i = 0; i < DISPLAY_COLS; ++i)
    {
        if (buffer[j] != 0)
        {
            screenBuffer[menuRowOffset + i] = buffer[j++];
        }
        else
        {
            screenBuffer[menuRowOffset + i] = ' ';
        }
    }

    pWriteDisplayBuffer(screenBuffer);
}



void PartialWriteToScreen(int row, int col, int maxLen, char *information)
{
    char *p = information;
    int i;
    int base = row * DISPLAY_COLS + col;
    for (i = 0; i < maxLen; ++i)
    {
        if (*p == 0)
        {
            screenBuffer[base + i] = ' ';
        }
        else
        {
            screenBuffer[base + i] = *p;
            ++p;
        }
    }
    pWriteDisplayBuffer(screenBuffer);
}



void ClearTopLine()
{
    PartialWriteToScreen(0, 0, DISPLAY_COLS, "");
}



// Blanks every row between the top (content preview) row and the bottom
// (menu) row - used when entering Set Date/Set Time/Test Outputs, which
// only ever write row 0, so the home screen's zone grid doesn't linger
// behind them.
void ClearContentRows()
{
    int row;
    for (row = 1; row < DISPLAY_ROWS - 1; ++row)
    {
        PartialWriteToScreen(row, 0, DISPLAY_COLS, "");
    }
}



// Builds the status snapshot and redraws whichever of the home/diagnostics
// screens is currently active - a no-op for the other screens, which only
// ever touch row 0 directly via PartialWriteToScreen. Called from the 1s
// SCREENACTIVITY tick and immediately after anything that should be
// reflected without waiting for that tick (paging, entering/leaving a
// screen).
void RefreshScreen()
{
    HeatingStatus status;

    if (currentScreen == SCREEN_SYNCCLOCK)
    {
        SyncClockStatus syncStatus;
        syncStatus.state = clockSyncState;
        syncStatus.secondsRemaining = clockSyncSecondsRemaining;
        syncStatus.appliedDeltaSeconds = clockSyncAppliedDeltaSeconds;
        syncStatus.before = clockSyncBefore;
        syncStatus.after = clockSyncAfter;
        syncStatus.rejectReason = clockSyncRejectReason;
        SyncClockScreen_Render(screenBuffer, &syncStatus);
        pWriteDisplayBuffer(screenBuffer);
        return;
    }

    if (currentScreen != SCREEN_HOME && currentScreen != SCREEN_DIAGNOSTICS)
    {
        return;
    }

    BuildHeatingStatus(&status);

    if (currentScreen == SCREEN_HOME)
    {
        HomeScreen_Render(screenBuffer, &status);
    }
    else
    {
        DiagnosticScreen_Render(screenBuffer, &status);
    }

    pWriteDisplayBuffer(screenBuffer);
}



// The effective state of each zone - the raw thermostat input OR'd with an
// unexpired boost. Shared between ProcessHeating()'s boiler-enable decision
// and the status snapshot the display renderers see, so the two can't drift
// apart.
void GetZoneActiveStates(unsigned char* zoneActive)
{
    unsigned char zones[DESIRED_STATE_ZONE_COUNT];
    int i;

    zones[0] = (lastInputState & INPUT_ZONE1) != 0;
    zones[1] = (lastInputState & INPUT_ZONE2) != 0;
    zones[2] = (lastInputState & INPUT_ZONE3) != 0;
    zones[3] = (lastInputState & INPUT_ZONE4) != 0;
    zones[4] = (lastInputState & INPUT_ZONE5) != 0;

    for (i = 0; i < DESIRED_STATE_ZONE_COUNT; ++i)
    {
        zoneActive[i] = zones[i] || (CompareDateTime(&currentDateTime, &zoneBoostUntil[i]) < 0);
    }
}



void BuildHeatingStatus(HeatingStatus* status)
{
    int i;
    unsigned char wifiUp;

    status->currentDateTime = currentDateTime;
    status->temperatureText = temperatureBuffer;
    status->temperatureValue = lastTemperatureValue;
    status->temperatureValid = lastTemperatureValid;

    GetZoneActiveStates(status->zoneActive);

    status->boostActive = 0;
    for (i = 0; i < DESIRED_STATE_ZONE_COUNT; ++i)
    {
        if (IsZoneBoostActive(i))
        {
            status->boostActive = 1;
        }
    }

    status->outputState = lastOutputState;
    status->hotWaterNeeded = hotWaterNeeded;

    status->version = COMPILED_AT;
    status->bootId = bootId;
    status->desiredStateId = lastDesiredStateId;
    pGetUptimeSeconds(&status->uptimeSeconds);

    pGetWifiState(&wifiUp);
    status->wifiConnected = wifiUp;
    pGetSecondsSinceLastPacket(&status->secondsSinceLastContact);
}

void HandleMenuCommand(int menuItem, int eventType)
{
    DateTimeStruct dt;
    switch (menuItem)
    {
        // Every Boost case below is guarded on MENU_COMMAND (an explicit
        // Select) - HandleMenuCommand also fires with MENU_HOVERED on
        // every scroll-past, and both StartHotWater()/StartZoneBoost()
        // always (re)arm, so an unguarded case would restart a boost just
        // by scrolling past it.
        case MENUID_BOOST_HW15 :
            if (eventType == MENU_COMMAND)
            {
                StartHotWater(15 * 60);
            }
            break;

        case MENUID_BOOST_HW30 :
            if (eventType == MENU_COMMAND)
            {
                StartHotWater(30 * 60);
            }
            break;

        case MENUID_BOOST_HWCANCEL :
            if (eventType == MENU_COMMAND)
            {
                StopHotWater();
            }
            break;

        case MENUID_BOOST_LIVING15 :
            if (eventType == MENU_COMMAND)
            {
                StartZoneBoost(0, 15 * 60);
            }
            break;

        case MENUID_BOOST_LIVING30 :
            if (eventType == MENU_COMMAND)
            {
                StartZoneBoost(0, 30 * 60);
            }
            break;

        case MENUID_BOOST_LIVINGCANCEL :
            if (eventType == MENU_COMMAND)
            {
                StopZoneBoost(0);
            }
            break;

        case MENUID_BOOST_KIDDIES15 :
            if (eventType == MENU_COMMAND)
            {
                StartZoneBoost(1, 15 * 60);
            }
            break;

        case MENUID_BOOST_KIDDIES30 :
            if (eventType == MENU_COMMAND)
            {
                StartZoneBoost(1, 30 * 60);
            }
            break;

        case MENUID_BOOST_KIDDIESCANCEL :
            if (eventType == MENU_COMMAND)
            {
                StopZoneBoost(1);
            }
            break;

        case MENUID_BOOST_MASTER15 :
            if (eventType == MENU_COMMAND)
            {
                StartZoneBoost(2, 15 * 60);
            }
            break;

        case MENUID_BOOST_MASTER30 :
            if (eventType == MENU_COMMAND)
            {
                StartZoneBoost(2, 30 * 60);
            }
            break;

        case MENUID_BOOST_MASTERCANCEL :
            if (eventType == MENU_COMMAND)
            {
                StopZoneBoost(2);
            }
            break;

        case MENUID_BOOST_STUDY15 :
            if (eventType == MENU_COMMAND)
            {
                StartZoneBoost(3, 15 * 60);
            }
            break;

        case MENUID_BOOST_STUDY30 :
            if (eventType == MENU_COMMAND)
            {
                StartZoneBoost(3, 30 * 60);
            }
            break;

        case MENUID_BOOST_STUDYCANCEL :
            if (eventType == MENU_COMMAND)
            {
                StopZoneBoost(3);
            }
            break;

        case MENUID_SETDATE :
            if (eventType == MENU_SUBMENUENTER)
            {
                currentScreen = SCREEN_SETDATE;
                flashDateTime = 0;
                ClearTopLine();
                ClearContentRows();
            }
            else if (eventType == MENU_SUBMENUEXIT)
            {
                currentScreen = SCREEN_HOME;
                RefreshScreen();
            }
            break;

        case MENUID_SETTIME :
            if (eventType == MENU_SUBMENUENTER)
            {
                currentScreen = SCREEN_SETTIME;
                flashDateTime = 0;
                ClearTopLine();
                ClearContentRows();
            }
            else if (eventType == MENU_SUBMENUEXIT)
            {
                currentScreen = SCREEN_HOME;
                RefreshScreen();
            }
            break;

        case MENUID_ADDDAY :
            if (eventType == MENU_COMMAND)
            {
                pGetRtc(&dt);
                if (dt.day == GetNumDaysInMonth(&dt))
                {
                    break;
                }
                dt.day++;
                pSetRtc(&dt);
                flashDateTime = 0;
                PreviewDateAdjustment();
            }
            break;

        case MENUID_SUBDAY :
            if (eventType == MENU_COMMAND)
            {
                pGetRtc(&dt);
                if (dt.day == 1)
                {
                    break;
                }
                dt.day--;
                pSetRtc(&dt);
                flashDateTime = 0;
                PreviewDateAdjustment();
            }
            break;

        case MENUID_ADDMONTH :
            if (eventType == MENU_COMMAND)
            {
                pGetRtc(&dt);
                if (dt.month == 12)
                {
                    break;
                }
                dt.month++;
                pSetRtc(&dt);
                flashDateTime = 0;
                PreviewDateAdjustment();
            }
            break;

        case MENUID_SUBMONTH :
            if (eventType == MENU_COMMAND)
            {
                pGetRtc(&dt);
                if (dt.month == 1)
                {
                    break;
                }
                dt.month--;
                pSetRtc(&dt);
                flashDateTime = 0;
                PreviewDateAdjustment();
            }
            break;

        case MENUID_ADDYEAR :
            if (eventType == MENU_COMMAND)
            {
                pGetRtc(&dt);
                if (dt.year == 50)
                {
                    break;
                }
                dt.year++;
                pSetRtc(&dt);
                flashDateTime = 0;
                PreviewDateAdjustment();
            }
            break;

        case MENUID_SUBYEAR :
            if (eventType == MENU_COMMAND)
            {
                pGetRtc(&dt);
                if (dt.year == 10)
                {
                    break;
                }
                dt.year--;
                pSetRtc(&dt);
                flashDateTime = 0;
                PreviewDateAdjustment();
            }
            break;

        
        case MENUID_ADDMINUTE :
            if (eventType == MENU_COMMAND)
            {
                pGetRtc(&dt);
                if (dt.minutes == 59)
                {
                    dt.minutes = 0;
                }
                else
                {
                    dt.minutes++;
                }
                pSetRtc(&dt);
                flashDateTime = 0;
                PreviewTimeAdjustment();
            }
            break;

        case MENUID_SUBMINUTE :
            if (eventType == MENU_COMMAND)
            {
                pGetRtc(&dt);
                if (dt.minutes == 0)
                {
                    dt.minutes = 59;
                }
                else
                {
                    dt.minutes--;
                }
                pSetRtc(&dt);
                flashDateTime = 0;
                PreviewTimeAdjustment();
            }
            break;


        case MENUID_ADDHOUR :
            if (eventType == MENU_COMMAND)
            {
                pGetRtc(&dt);
                if (dt.hours == 23)
                {
                    dt.hours = 0;
                }
                else
                {
                    dt.hours++;
                }
                pSetRtc(&dt);
                flashDateTime = 0;
                PreviewTimeAdjustment();
            }
            break;

        case MENUID_SUBHOUR :
            if (eventType == MENU_COMMAND)
            {
                pGetRtc(&dt);
                if (dt.hours == 0)
                {
                    dt.hours = 23;
                }
                else
                {
                    dt.hours--;
                }
                pSetRtc(&dt);
                flashDateTime = 0;
                PreviewTimeAdjustment();
            }
            break;

        case MENUID_RESETSEC :
            if (eventType == MENU_COMMAND)
            {
                pGetRtc(&dt);
                dt.seconds = 0;
                pSetRtc(&dt);
                flashDateTime = 0;
                PreviewTimeAdjustment();
            }
            break;
             
        case MENUID_TESTOUTPUT :
            if (eventType == MENU_SUBMENUENTER)
            {
               currentScreen = SCREEN_OUTPUTTEST;
               ClearTopLine();
               ClearContentRows();
               TestAndDisplay("Off", 0);
            }
            else if (eventType == MENU_SUBMENUEXIT)
            {
                currentScreen = SCREEN_HOME;
                RefreshScreen();
            }
            break;

        case MENUID_DIAGNOSTICS :
            if (eventType == MENU_SUBMENUENTER)
            {
                currentScreen = SCREEN_DIAGNOSTICS;
                DiagnosticScreen_Reset();
                RefreshScreen();
            }
            else if (eventType == MENU_SUBMENUEXIT)
            {
                currentScreen = SCREEN_HOME;
                RefreshScreen();
            }
            break;

        case MENUID_DIAG_PAGEUP :
            if (eventType == MENU_COMMAND)
            {
                DiagnosticScreen_PageUp();
                RefreshScreen();
            }
            break;

        case MENUID_DIAG_PAGEDOWN :
            if (eventType == MENU_COMMAND)
            {
                DiagnosticScreen_PageDown();
                RefreshScreen();
            }
            break;

        case MENUID_SYNCCLOCK :
            if (eventType == MENU_SUBMENUENTER)
            {
                currentScreen = SCREEN_SYNCCLOCK;
                SyncClockScreen_Reset();
                clockSyncState = CLOCKSYNC_WAITING;
                clockSyncSecondsRemaining = CLOCKSYNC_TIMEOUT_SECONDS;
                // In case the 20s countdown somehow reaches zero before
                // ReportStatusAndProcessDesiredState has run even once -
                // vanishingly unlikely (both tick every ~1s), but this
                // keeps the displayed reason sensible either way.
                clockSyncRejectReason = CLOCKSYNC_REJECT_TOOOLD;
                RefreshScreen();
            }
            else if (eventType == MENU_SUBMENUEXIT)
            {
                // Leaving the screen cancels a still-pending wait - the
                // only cancel gesture this has (see QUACK.md's "Clock
                // sync" section). A no-op if it already resolved.
                clockSyncState = CLOCKSYNC_IDLE;
                currentScreen = SCREEN_HOME;
                RefreshScreen();
            }
            break;

        case MENUID_SYNCCLOCK_PAGEUP :
            if (eventType == MENU_COMMAND)
            {
                SyncClockScreen_PageUp();
                RefreshScreen();
            }
            break;

        case MENUID_SYNCCLOCK_PAGEDOWN :
            if (eventType == MENU_COMMAND)
            {
                SyncClockScreen_PageDown();
                RefreshScreen();
            }
            break;

        case MENUID_TEST_BOILER :
            if (eventType == MENU_COMMAND)
            {
                TestAndDisplay("Boiler", OUTPUT_BOILER);
            }
            break;

        case MENUID_TEST_ZONE1 :
            if (eventType == MENU_COMMAND)
            {
                TestAndDisplay("Zone 1", OUTPUT_ACTUATOR1);
            }
            break;
        
        case MENUID_TEST_ZONE2 :
            if (eventType == MENU_COMMAND)
            {
                TestAndDisplay("Zone 2", OUTPUT_ACTUATOR2);
            }
            break;

        case MENUID_TEST_ZONE3 :
            if (eventType == MENU_COMMAND)
            {
                TestAndDisplay("Zone 3", OUTPUT_ACTUATOR3);
            }
            break;

		case MENUID_TEST_ZONE4 :
            if (eventType == MENU_COMMAND)
            {
                TestAndDisplay("Zone 4", OUTPUT_ACTUATOR4);
            }
            break;

        case MENUID_TEST_ZONE5:
            if (eventType == MENU_COMMAND)
            {
                TestAndDisplay("Zone 5", OUTPUT_ACTUATOR5);
            }
            break;

        case MENUID_TEST_ZONE6:
            if (eventType == MENU_COMMAND)
            {
                TestAndDisplay("Zone 6", OUTPUT_ACTUATOR6);
            }
            break;

        case MENUID_TEST_HW:
            if (eventType == MENU_COMMAND)
            {
                TestAndDisplay("HW Act", OUTPUT_HWACTUATOR);
            }
            break;

        case MENUID_TEST_RESET :
            if (eventType == MENU_COMMAND)
            {
                TestAndDisplay("Reset", 0);
            }
            break;


    }
    
}



void PreviewTimeAdjustment()
{
    char strBuffer[10];
    DateTimeStruct dt;
    pGetRtc(&dt);
    FormatTime(strBuffer, &dt, 1);
    PartialWriteToScreen(0, 0, DISPLAY_COLS, strBuffer);
}


void PreviewDateAdjustment()
{
    char strBuffer[10];
    DateTimeStruct dt;
    pGetRtc(&dt);
    FormatDate(strBuffer, &dt);
    PartialWriteToScreen(0, 0, DISPLAY_COLS, strBuffer);
}


void TestAndDisplay(char *description, unsigned char output)
{
    PartialWriteToScreen(0, 0, DISPLAY_COLS, description);
    pSetOutputPortValues(output);
}





void ProcessHeating()
{
    unsigned char inputs;
    unsigned char boiler;
    unsigned char output;
    unsigned char zoneActive[DESIRED_STATE_ZONE_COUNT];

    // currentDateTime is the one shared clock everything else (boost
    // expiry, display) reads between ticks - refreshed here since
    // ProcessHeating() runs every second regardless of which screen is
    // active (Test Outputs aside, where outputs are under manual control).
    pGetRtc(&currentDateTime);

    // Look at the status of inputs
    inputs = 0;
    pGetInputPortValues(&inputs);

    lastInputState = inputs;

    // A zone boost (see QUACK.md's "Zone boost" section) ORs with its
    // physical thermostat input rather than replacing it, and has to feed
    // into the boiler-enable decision below too - a boosted zone's
    // actuator opening with the boiler never firing wouldn't actually heat
    // anything.
    GetZoneActiveStates(zoneActive);

    if (zoneActive[0] || zoneActive[1] || zoneActive[2] || zoneActive[3] || zoneActive[4])
    {
        boiler = 1;
    }
    else
    {
        boiler = 0;
    }

    // check if we need hot water!
    if (CompareDateTime(&currentDateTime, &provideHotwaterUntil) < 0 )
        /* ||
        (currentDateTime.hours == 18 && currentDateTime.minutes <= 30) ||
        (currentDateTime.hours == 06 && currentDateTime.minutes <= 30))
        */
    {
        hotWaterNeeded = 1;
        boiler = 1;
    }
    else
    {
        hotWaterNeeded = 0;
    }

    if (boiler)
    {
        AddSecondsToDateTime(&currentDateTime, POST_SWITCH_OFF_PUMP_OVERRUN, &pumpRunOffUntil);
    }
    

    output = 0;
    if (boiler)
    {
        output |= OUTPUT_BOILER;
    }

    
    unsigned char extendPumpDischarge = 0;
    if (!boiler)
    {
        if (CompareDateTime(&pumpRunOffUntil, &currentDateTime) > 0)
        {
            extendPumpDischarge = 1;
        }
    }
    

    if (hotWaterNeeded || extendPumpDischarge)
    {
        output |= OUTPUT_HWACTUATOR;
    }

	if (zoneActive[0])
	{
        output |= OUTPUT_ACTUATOR1;
        output |= OUTPUT_ACTUATOR2;
	}
	if (zoneActive[1])
	{
        output |= OUTPUT_ACTUATOR3;
	}
	if (zoneActive[2])
	{
        output |= OUTPUT_ACTUATOR4;
	}
    if (zoneActive[3])
    {
        output |= OUTPUT_ACTUATOR5;
    }
    if (zoneActive[4])
    {
        output |= OUTPUT_ACTUATOR6;
    }
    
    pSetOutputPortValues(output);
    lastOutputState = output;
}


void StartHotWater(int durationSeconds)
{
    AddSecondsToDateTime(&currentDateTime, durationSeconds, &provideHotwaterUntil);
}

void StopHotWater()
{
    provideHotwaterUntil.year = 0;
}

// Always (re)arms, regardless of whether the zone is already boosted -
// unlike the network path's "ignore if already boosted, no re-arming"
// rule (see ReportStatusAndProcessDesiredState()), a deliberate button
// press on the physical menu is unambiguous intent to (re)start exactly
// this long, so it always takes effect.
void StartZoneBoost(int zoneIndex, int durationSeconds)
{
    AddSecondsToDateTime(&currentDateTime, durationSeconds, &zoneBoostUntil[zoneIndex]);
    zoneBoostActive[zoneIndex] = 1;
}

void StopZoneBoost(int zoneIndex)
{
    ResetDateTime(&zoneBoostUntil[zoneIndex]);
    zoneBoostActive[zoneIndex] = 0;
}

// zoneBoostActive alone only means "a boost was started and never
// explicitly cancelled" - it doesn't self-clear when the boost's time
// runs out, so it can stay 1 long after the boost has actually finished.
// Anything that needs to know whether a boost is in effect right now
// (as opposed to "was ever armed") must also check the time.
unsigned char IsZoneBoostActive(int zoneIndex)
{
    return zoneBoostActive[zoneIndex] && CompareDateTime(&currentDateTime, &zoneBoostUntil[zoneIndex]) < 0;
}

// Zeroes every field, not just year - CompareDateTime() only needs year
// zeroed to treat this as "already expired" (it short-circuits on year
// alone whenever years differ), but a fully zeroed struct leaves no stale
// seconds/minutes/hours/day/month/dayOfWeek sitting around either.
void ResetDateTime(DateTimeStruct* dt)
{
    dt->seconds = 0;
    dt->minutes = 0;
    dt->hours = 0;
    dt->dayOfWeek = 0;
    dt->day = 0;
    dt->month = 0;
    dt->year = 0;
}

void ReadTemperatureData()
{
    float value;
    pReadHotWaterTemperature(&value);
    lastTemperatureValue = value;
    if (value >= -55 && value <= 125)
    {
        lastTemperatureValid = 1;
        FloatToString(temperatureBuffer, TEMPERATURE_BUFFER_SIZE, (float)value);
    }
    else
    {
        lastTemperatureValid = 0;
        strcpy(temperatureBuffer, "NO_READING");
    }
}

void ReportStatusAndProcessDesiredState()
{
    unsigned char networkBuffer[NETWORK_BUFFER_SIZE];
    unsigned char isoTimeBuffer[ISO_DATE_SIZE];
    unsigned long uptimeSeconds;
    DateTimeStruct rtcNow;

    pGetRtc(&rtcNow);
    FormatIso8601DateTime(isoTimeBuffer, sizeof(isoTimeBuffer), &rtcNow);
    if (*bootId == 0)
    {
        snprintf(bootId, BOOT_ID_SIZE, "boot-id-%s", isoTimeBuffer);
    }

    pGetUptimeSeconds(&uptimeSeconds);

    long zoneBoostRemainingMs[DESIRED_STATE_ZONE_COUNT];
    for (int i = 0; i < DESIRED_STATE_ZONE_COUNT; ++i)
    {
        long remainingSeconds = IsZoneBoostActive(i) ? SecondsBetweenDateTimes(&currentDateTime, &zoneBoostUntil[i]) : 0;
        zoneBoostRemainingMs[i] = (remainingSeconds > 0 ? remainingSeconds : 0) * 1000L;
    }

    long hotWaterBoostRemainingSeconds = hotWaterNeeded ? SecondsBetweenDateTimes(&currentDateTime, &provideHotwaterUntil) : 0;
    long hotWaterBoostRemainingMs = (hotWaterBoostRemainingSeconds > 0 ? hotWaterBoostRemainingSeconds : 0) * 1000L;

    BuildStatus(networkBuffer, NETWORK_BUFFER_SIZE, bootId, uptimeSeconds, isoTimeBuffer, lastInputState, lastOutputState, hotWaterNeeded != 0, COMPILED_AT, temperatureBuffer, lastDesiredStateId, zoneBoostRemainingMs, hotWaterBoostRemainingMs);
    pSendNetworkPacket(networkBuffer);
    pReadLastNetworkPacket(networkBuffer, NETWORK_BUFFER_SIZE);

    unsigned char parsedDesiredStateId[DESIRED_STATE_ID_SIZE];
    unsigned char parsedDesiredState[DESIRED_STATE_SIZE];
    long parsedZoneBoostDurationsMs[DESIRED_STATE_ZONE_COUNT];
    long parsedHotWaterDurationMs;
    long parsedClockAdjustSeconds;
    unsigned char isNewDesiredState = ParseDesiredStateBlock(
        networkBuffer, bootId, lastDesiredStateId,
        parsedDesiredStateId,
        DESIRED_STATE_ID_SIZE,
        parsedDesiredState,
        DESIRED_STATE_SIZE,
        parsedZoneBoostDurationsMs,
        &parsedHotWaterDurationMs,
        &parsedClockAdjustSeconds);

    // Tracks "how long since the hub last actually wrote anything", for
    // DecideClockSyncAction's staleness check below - kept separate from
    // the isNewDesiredState block further down (which is about applying
    // hot water/zone boosts) since this needs to run before the Sync Clock
    // check that follows, regardless of whether anything in that block
    // applies this time round.
    if (isNewDesiredState)
    {
        lastDesiredStateIdChangedAtUptimeSeconds = uptimeSeconds;
        hasSeenAnyDesiredState = 1;
    }

    // "Sync Clock" - see QUACK.md's "Clock sync" section. Evaluated on
    // every tick while waiting, against whatever the most recent exchange
    // parsed - there's no separate "has a packet actually arrived since
    // arming" gate, since that turned out to be unreliable (packets arrive
    // roughly once a second continuously regardless of content, so "has it
    // gone down since arming" was really just comparing two numbers that
    // are almost always both ~0) and also unnecessary: hasSeenAnyDesiredState
    // already covers "nothing's ever come through at all", and the id/age
    // checks already cover staleness, without needing a fresh-packet signal
    // on top. A rejection doesn't end the wait immediately - it keeps
    // retrying, so an unrelated write landing mid-wait (e.g. a zone boost
    // toggled elsewhere while this screen is open) can still flip the
    // result to PROCEED before the 20s is up. If it never does, the
    // SCREENACTIVITY tick below shows whatever reason was last recorded
    // here once the countdown runs out.
    if (clockSyncState == CLOCKSYNC_WAITING)
    {
        unsigned char decision = DecideClockSyncAction(
            uptimeSeconds,
            lastDesiredStateIdChangedAtUptimeSeconds,
            hasSeenAnyDesiredState,
            CLOCKSYNC_MAX_DATA_AGE_SECONDS,
            parsedDesiredStateId,
            lastSyncedDesiredStateId);

        if (decision == CLOCKSYNC_PROCEED)
        {
            clockSyncBefore = currentDateTime;
            AddSecondsToDateTime(&currentDateTime, (int)parsedClockAdjustSeconds, &clockSyncAfter);
            pSetRtc(&clockSyncAfter);
            clockSyncAppliedDeltaSeconds = parsedClockAdjustSeconds;
            strcpy(lastSyncedDesiredStateId, parsedDesiredStateId);
            clockSyncState = CLOCKSYNC_SYNCED;
        }
        else
        {
            clockSyncRejectReason = decision;
        }
    }

    if (isNewDesiredState)
    {
        // "none" is the hub not overriding anything - local state (physical
        // button, existing boost timer) is left exactly as it is. Only act
        // when this differs from what was last actually applied - the whole
        // document gets reprocessed on every write, including ones that
        // didn't touch this field at all, so without this check an
        // unrelated write would keep re-arming a fresh dose of hot water.
        if (strcmp(parsedDesiredState, lastAppliedDesiredState) != 0)
        {
            if (strcmp(parsedDesiredState, "on") == 0)
            {
                // parsedHotWaterDurationMs of 0 means the hub didn't send an
                // "hwd" line at all (an older/un-upgraded document) - fall
                // back to the same 30 minutes this always used before "hwd"
                // existed, rather than arming for zero seconds.
                StartHotWater(parsedHotWaterDurationMs > 0 ? (int)(parsedHotWaterDurationMs / 1000) : 30 * 60);
            }
            else if (strcmp(parsedDesiredState, "off") == 0)
            {
                StopHotWater();
            }
            strcpy(lastAppliedDesiredState, parsedDesiredState);
        }

        // Each zone-boost-N is a duration applied once, right now, off this
        // device's own clock - not an absolute timestamp - precisely so
        // this never has to compare against a clock minted elsewhere (see
        // QUACK.md's "Zone boost" section). Only the 0 -> non-zero edge
        // arms it, and only non-zero -> 0 cancels it; a boost request for a
        // zone that's currently boosted is a deliberate no-op (it doesn't
        // extend or re-arm), and the whole document being reprocessed on
        // every unrelated write can't silently re-arm a zone either, since
        // that's not an edge. This checks IsZoneBoostActive(), not the raw
        // zoneBoostActive[i] flag - the flag alone stays 1 long after a
        // boost's time has actually run out, which used to make a fresh
        // boost request silently do nothing until an explicit cancel reset
        // the flag.
        for (int i = 0; i < DESIRED_STATE_ZONE_COUNT; ++i)
        {
            if (parsedZoneBoostDurationsMs[i] > 0 && !IsZoneBoostActive(i))
            {
                StartZoneBoost(i, (int)(parsedZoneBoostDurationsMs[i] / 1000));
            }
            else if (parsedZoneBoostDurationsMs[i] == 0 && zoneBoostActive[i])
            {
                StopZoneBoost(i);
            }
        }

        strcpy(lastDesiredStateId, parsedDesiredStateId);
    }
}

