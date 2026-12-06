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

#define COMPILED_AT "20261206"


#define SCREEN_BUFFER_SIZE          32
#define TEMPERATURE_BUFFER_SIZE     16
#define NETWORK_BUFFER_SIZE         384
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


#define ANIMATE_INPUTS      (0)
#define ANIMATE_OUTPUTS     (1)
#define ANIMATE_HW          (2)
#define ANIMATE_VERSION     (3)
#define ANIMATE_TEMPERATURE (4)


// The boiler stops the pump 5 minutes after the boiler stops. 
// We need an open valve (HOT WATER) to prevent overheat - 5 minutes and 10 seconds
#define POST_SWITCH_OFF_PUMP_OVERRUN ((5 * 60) + 10) 

    

// Globals
unsigned char screenBuffer[SCREEN_BUFFER_SIZE + 1];
unsigned char temperatureBuffer[TEMPERATURE_BUFFER_SIZE];
unsigned char lastKeys;
unsigned char currentScreen;
unsigned char flashDateTime;
unsigned char lastInputState;
unsigned char lastOutputState;
unsigned char animationType;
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


// Helpers
void DisplayMenuOnHardware();
void HandleMenuCommand(int menuItem, int eventType);
void PartialWriteToScreen(int screenPosition, int maxLen, char *information);
void ClearTopLine();
void PreviewDateAdjustment();
void PreviewTimeAdjustment();
void TestAndDisplay(char *description, unsigned char output);
void WriteCurrentTime();
void AnimateScreen();
void ProcessHeating();
void StartHotWater();
void StopHotWater();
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
    animationType = ANIMATE_INPUTS;
    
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
	for (i = 0; i < SCREEN_BUFFER_SIZE; ++i)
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
           if (currentScreen == SCREEN_HOME)
           {
		       WriteCurrentTime();
           }
           else if (currentScreen == SCREEN_SETDATE)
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
                       StartHotWater();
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
           if (currentScreen == SCREEN_HOME)
           {
               AnimateScreen();
           }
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
    // Renders the menu on the buffer, included scrolling
    char buffer[SCREEN_BUFFER_SIZE / 2 + 1];
    int i, j;

    RenderMenuOnBuffer(buffer, SCREEN_BUFFER_SIZE / 2);
    
    j = 0;
    for (i = 0; i < SCREEN_BUFFER_SIZE / 2; ++i)
    {
        if (buffer[j] != 0)
        {
            screenBuffer[i + SCREEN_BUFFER_SIZE / 2] = buffer[j++];
        }
        else
        {
            screenBuffer[i + SCREEN_BUFFER_SIZE / 2] = ' ';
        }
    }

    pWriteDisplayBuffer(screenBuffer);    
}



void PartialWriteToScreen(int screenPosition, int maxLen, char *information)
{
    char *p = information;
    int i;
    for (i = screenPosition; i < (screenPosition + maxLen); ++i)
    {
        if (*p == 0)
        {
            screenBuffer[i] = ' ';
        }
        else
        {
            screenBuffer[i] = *p;
            ++p;
        }
    }
    pWriteDisplayBuffer(screenBuffer);    
}



void ClearTopLine()
{
    PartialWriteToScreen(0, 16, "");
}

void HandleMenuCommand(int menuItem, int eventType)
{
    DateTimeStruct dt;
    switch (menuItem)
    {
        case MENUID_HOTWATER1HR :
            StartHotWater();
            break;

        case MENUID_HOTWATERRST :
            StopHotWater();
            break;

        case MENUID_SETDATE :
            if (eventType == MENU_SUBMENUENTER)
            {
                currentScreen = SCREEN_SETDATE;
                flashDateTime = 0;
                ClearTopLine();
            }
            else if (eventType == MENU_SUBMENUEXIT)
            {
                currentScreen = SCREEN_HOME;
                ClearTopLine();
            }
            break;

        case MENUID_SETTIME :
            if (eventType == MENU_SUBMENUENTER)
            {
                currentScreen = SCREEN_SETTIME;
                flashDateTime = 0;
                ClearTopLine();
            }
            else if (eventType == MENU_SUBMENUEXIT)
            {
                currentScreen = SCREEN_HOME;
                ClearTopLine();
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
               TestAndDisplay("Off", 0);
            }
            else if (eventType == MENU_SUBMENUEXIT)
            {
                currentScreen = SCREEN_HOME;
                ClearTopLine();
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



void WriteCurrentTime()
{
    char strBuffer[10];
    
    pGetRtc(&currentDateTime);
    FormatTime(strBuffer, &currentDateTime, 0);
    PartialWriteToScreen(11, 5, strBuffer);
}


void PreviewTimeAdjustment()
{
    char strBuffer[10];
    DateTimeStruct dt;
    pGetRtc(&dt);
    FormatTime(strBuffer, &dt, 1);
    PartialWriteToScreen(0, 16, strBuffer);
}


void PreviewDateAdjustment()
{
    char strBuffer[10];
    DateTimeStruct dt;
    pGetRtc(&dt);
    FormatDate(strBuffer, &dt);
    PartialWriteToScreen(0, 16, strBuffer);
}


void TestAndDisplay(char *description, unsigned char output)
{
    PartialWriteToScreen(0, 16, description);
    pSetOutputPortValues(output);
}





void ProcessHeating()
{
    unsigned char inputs;
    unsigned char zones[5];
    unsigned char boiler;
    unsigned char output;


    // Look at the status of inputs
    inputs = 0;
    pGetInputPortValues(&inputs);

    lastInputState = inputs;

    zones[0] = inputs & INPUT_ZONE1;
    zones[1] = inputs & INPUT_ZONE2;
    zones[2] = inputs & INPUT_ZONE3;
    zones[3] = inputs & INPUT_ZONE4;
    zones[4] = inputs & INPUT_ZONE5;

    // A zone boost (see QUACK.md's "Zone boost" section) ORs with its
    // physical thermostat input rather than replacing it, and has to feed
    // into the boiler-enable decision below too - a boosted zone's
    // actuator opening with the boiler never firing wouldn't actually heat
    // anything.
    unsigned char zoneActive[DESIRED_STATE_ZONE_COUNT];
    for (int i = 0; i < DESIRED_STATE_ZONE_COUNT; ++i)
    {
        zoneActive[i] = zones[i] || (CompareDateTime(&currentDateTime, &zoneBoostUntil[i]) < 0);
    }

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


void AnimateScreen()
{
    unsigned char strBuffer[11];
    unsigned char numericValue[2];
    unsigned char zones[5];
    unsigned char outputs[6];
    unsigned char index;

    if (animationType == ANIMATE_INPUTS)
    {
        zones[0] = lastInputState & INPUT_ZONE1;
        zones[1] = lastInputState & INPUT_ZONE2;
        zones[2] = lastInputState & INPUT_ZONE3;
        zones[3] = lastInputState & INPUT_ZONE4;
        zones[4] = lastInputState & INPUT_ZONE5;


        strcpy(strBuffer, "Z ");
        for (index = 0; index < 5; ++index)
        {
            if (zones[index])
            {
                numericValue[0] = '1' + index;
                numericValue[1] = 0;
                strcat(strBuffer, numericValue);
            }
            else
            {
                strcat(strBuffer, "_");
            }
        }
    }
    else if (animationType == ANIMATE_OUTPUTS)
    {
        outputs[0] = lastOutputState & OUTPUT_ACTUATOR1;
        outputs[1] = lastOutputState & OUTPUT_ACTUATOR2;
        outputs[2] = lastOutputState & OUTPUT_ACTUATOR3;
        outputs[3] = lastOutputState & OUTPUT_ACTUATOR4;
        outputs[4] = lastOutputState & OUTPUT_ACTUATOR5;
        outputs[5] = lastOutputState & OUTPUT_ACTUATOR6;
        
        strcpy(strBuffer, "O ");
        for (index = 0; index < 6; ++index)
        {
            if (outputs[index])
            {
                numericValue[0] = '1' + index;
                numericValue[1] = 0;
                strcat(strBuffer, numericValue);
            }
            else
            {
                strcat(strBuffer, "_");
            }
        }

        if (lastOutputState & OUTPUT_HWACTUATOR)
        {
            strcat(strBuffer, "H");
        }
        else
        {
            strcat(strBuffer, "_");
        }

        if (lastOutputState & OUTPUT_BOILER)
        {
            strcat(strBuffer, "B");
        }
        else
        {
            strcat(strBuffer, "_");
        }
    }
    else if (animationType == ANIMATE_HW)
    {
        strcpy(strBuffer, "HW ");
        if (hotWaterNeeded)
        {
            strcat(strBuffer, "On");
        }
        else
        {
            strcat(strBuffer, "Off");
        }
    }
    else if (animationType == ANIMATE_VERSION)
    {
        strcpy(strBuffer, COMPILED_AT);
    }
    else if (animationType == ANIMATE_TEMPERATURE)
    {
        strcpy(strBuffer, temperatureBuffer);
    }

    PartialWriteToScreen(0, 10, strBuffer);
    animationType++;
    if (animationType > ANIMATE_TEMPERATURE)
    {
        animationType = ANIMATE_INPUTS;
    }
}


void StartHotWater()
{
    AddSecondsToDateTime(&currentDateTime, 3600, &provideHotwaterUntil);
}

void StopHotWater()
{
    provideHotwaterUntil.year = 0;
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
    if (value >= -55 && value <= 125)
    {
        FloatToString(temperatureBuffer, TEMPERATURE_BUFFER_SIZE, (float)value);
    }
    else
    {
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
    BuildStatus(networkBuffer, NETWORK_BUFFER_SIZE, bootId, uptimeSeconds, isoTimeBuffer, lastInputState, lastOutputState, hotWaterNeeded != 0, COMPILED_AT, temperatureBuffer, lastDesiredStateId);
    pSendNetworkPacket(networkBuffer);
    pReadLastNetworkPacket(networkBuffer, NETWORK_BUFFER_SIZE);

    unsigned char parsedDesiredStateId[DESIRED_STATE_ID_SIZE];
    unsigned char parsedDesiredState[DESIRED_STATE_SIZE];
    long parsedZoneBoostDurationsMs[DESIRED_STATE_ZONE_COUNT];
    if (ParseDesiredStateBlock(
        networkBuffer, bootId, lastDesiredStateId,
        parsedDesiredStateId,
        DESIRED_STATE_ID_SIZE,
        parsedDesiredState,
        DESIRED_STATE_SIZE,
        parsedZoneBoostDurationsMs))
    {
        // "none" is the hub not overriding anything - local state (physical
        // button, existing boost timer) is left exactly as it is. Only act
        // when this differs from what was last actually applied - the whole
        // document gets reprocessed on every write, including ones that
        // didn't touch this field at all, so without this check an
        // unrelated write would keep re-arming a fresh hour of hot water.
        if (strcmp(parsedDesiredState, lastAppliedDesiredState) != 0)
        {
            if (strcmp(parsedDesiredState, "on") == 0)
            {
                StartHotWater();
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
        // zone that's already boosted is a deliberate no-op (it doesn't
        // extend or re-arm), and the whole document being reprocessed on
        // every unrelated write can't silently re-arm a zone either, since
        // that's not an edge.
        for (int i = 0; i < DESIRED_STATE_ZONE_COUNT; ++i)
        {
            if (parsedZoneBoostDurationsMs[i] > 0 && !zoneBoostActive[i])
            {
                AddSecondsToDateTime(&currentDateTime, (int)(parsedZoneBoostDurationsMs[i] / 1000), &zoneBoostUntil[i]);
                zoneBoostActive[i] = 1;
            }
            else if (parsedZoneBoostDurationsMs[i] == 0 && zoneBoostActive[i])
            {
                ResetDateTime(&zoneBoostUntil[i]);
                zoneBoostActive[i] = 0;
            }
        }

        strcpy(lastDesiredStateId, parsedDesiredStateId);
    }
}

