#define _CRT_SECURE_NO_WARNINGS
#include "../Common/HardwareAbstraction.h"
#include "../Common/MenuMgr.h"
#include "../Common/CentralHeatingMenus.h"




void BuildCentralHeatingMenuDefinitions()
{
    
    InitialiseMenuDefinitions();

    AddMenuDefinition("Boost", 0, MENUID_BOOST);
        AddMenuDefinition("Hot Water", MENUID_BOOST, MENUID_BOOST_HW);
            AddMenuDefinition("15 Min", MENUID_BOOST_HW, MENUID_BOOST_HW15);
            AddMenuDefinition("30 Min", MENUID_BOOST_HW, MENUID_BOOST_HW30);
            AddMenuDefinition("Cancel", MENUID_BOOST_HW, MENUID_BOOST_HWCANCEL);
            AddMenuDefinition("Return", MENUID_BOOST_HW, MENU_END_SENTINEL);
        AddMenuDefinition("Living",  MENUID_BOOST, MENUID_BOOST_LIVING);
            AddMenuDefinition("15 Min", MENUID_BOOST_LIVING, MENUID_BOOST_LIVING15);
            AddMenuDefinition("30 Min", MENUID_BOOST_LIVING, MENUID_BOOST_LIVING30);
            AddMenuDefinition("Cancel", MENUID_BOOST_LIVING, MENUID_BOOST_LIVINGCANCEL);
            AddMenuDefinition("Return", MENUID_BOOST_LIVING, MENU_END_SENTINEL);
        AddMenuDefinition("Kiddies", MENUID_BOOST, MENUID_BOOST_KIDDIES);
            AddMenuDefinition("15 Min", MENUID_BOOST_KIDDIES, MENUID_BOOST_KIDDIES15);
            AddMenuDefinition("30 Min", MENUID_BOOST_KIDDIES, MENUID_BOOST_KIDDIES30);
            AddMenuDefinition("Cancel", MENUID_BOOST_KIDDIES, MENUID_BOOST_KIDDIESCANCEL);
            AddMenuDefinition("Return", MENUID_BOOST_KIDDIES, MENU_END_SENTINEL);
        AddMenuDefinition("Master",  MENUID_BOOST, MENUID_BOOST_MASTER);
            AddMenuDefinition("15 Min", MENUID_BOOST_MASTER, MENUID_BOOST_MASTER15);
            AddMenuDefinition("30 Min", MENUID_BOOST_MASTER, MENUID_BOOST_MASTER30);
            AddMenuDefinition("Cancel", MENUID_BOOST_MASTER, MENUID_BOOST_MASTERCANCEL);
            AddMenuDefinition("Return", MENUID_BOOST_MASTER, MENU_END_SENTINEL);
        AddMenuDefinition("Study",   MENUID_BOOST, MENUID_BOOST_STUDY);
            AddMenuDefinition("15 Min", MENUID_BOOST_STUDY, MENUID_BOOST_STUDY15);
            AddMenuDefinition("30 Min", MENUID_BOOST_STUDY, MENUID_BOOST_STUDY30);
            AddMenuDefinition("Cancel", MENUID_BOOST_STUDY, MENUID_BOOST_STUDYCANCEL);
            AddMenuDefinition("Return", MENUID_BOOST_STUDY, MENU_END_SENTINEL);
        AddMenuDefinition("Return", MENUID_BOOST, MENU_END_SENTINEL);

    AddMenuDefinition("Set Clock", 0, MENUID_SETRTC);
        AddMenuDefinition("Sync Clock",          MENUID_SETRTC, MENUID_SYNCCLOCK);
            AddMenuDefinition("Page Up",             MENUID_SYNCCLOCK, MENUID_SYNCCLOCK_PAGEUP);
            AddMenuDefinition("Page Down",           MENUID_SYNCCLOCK, MENUID_SYNCCLOCK_PAGEDOWN);
            AddMenuDefinition("Return",              MENUID_SYNCCLOCK, MENU_END_SENTINEL);

        AddMenuDefinition("Set Date",            MENUID_SETRTC, MENUID_SETDATE);
            AddMenuDefinition("Day+",                MENUID_SETDATE, MENUID_ADDDAY);
            AddMenuDefinition("Day-",                MENUID_SETDATE, MENUID_SUBDAY);
            AddMenuDefinition("Month+",              MENUID_SETDATE, MENUID_ADDMONTH);
            AddMenuDefinition("Month-",              MENUID_SETDATE, MENUID_SUBMONTH);
            AddMenuDefinition("Year+",               MENUID_SETDATE, MENUID_ADDYEAR);
            AddMenuDefinition("Year-",               MENUID_SETDATE, MENUID_SUBYEAR);
            AddMenuDefinition("Return",              MENUID_SETDATE, MENU_END_SENTINEL);
     
        AddMenuDefinition("Set Time",            MENUID_SETRTC, MENUID_SETTIME);
            AddMenuDefinition("Minute+",             MENUID_SETTIME, MENUID_ADDMINUTE);
            AddMenuDefinition("Minute-",             MENUID_SETTIME, MENUID_SUBMINUTE);
            AddMenuDefinition("Hour+",               MENUID_SETTIME, MENUID_ADDHOUR);
            AddMenuDefinition("Hour-",               MENUID_SETTIME, MENUID_SUBHOUR);
            AddMenuDefinition("Reset Seconds",       MENUID_SETTIME, MENUID_RESETSEC);
            AddMenuDefinition("Return",              MENUID_SETTIME, MENU_END_SENTINEL);
        AddMenuDefinition("Return",              MENUID_SETRTC, MENU_END_SENTINEL);
            
   
	AddMenuDefinition("Test Outputs", 0, MENUID_TESTOUTPUT);
       	AddMenuDefinition("Boiler", MENUID_TESTOUTPUT, MENUID_TEST_BOILER);
        AddMenuDefinition("Zone 1", MENUID_TESTOUTPUT, MENUID_TEST_ZONE1);
        AddMenuDefinition("Zone 2", MENUID_TESTOUTPUT, MENUID_TEST_ZONE2);
        AddMenuDefinition("Zone 3", MENUID_TESTOUTPUT, MENUID_TEST_ZONE3);
		AddMenuDefinition("Zone 4", MENUID_TESTOUTPUT, MENUID_TEST_ZONE4);
        AddMenuDefinition("Zone 5", MENUID_TESTOUTPUT, MENUID_TEST_ZONE5);
        AddMenuDefinition("Zone 6", MENUID_TESTOUTPUT, MENUID_TEST_ZONE6);
        AddMenuDefinition("HW", MENUID_TESTOUTPUT, MENUID_TEST_HW);
        AddMenuDefinition("Reset",  MENUID_TESTOUTPUT, MENUID_TEST_RESET);
        AddMenuDefinition("Return", MENUID_TESTOUTPUT, MENU_END_SENTINEL);

    AddMenuDefinition("Diagnostics", 0, MENUID_DIAGNOSTICS);
        AddMenuDefinition("Page Up",   MENUID_DIAGNOSTICS, MENUID_DIAG_PAGEUP);
        AddMenuDefinition("Page Down", MENUID_DIAGNOSTICS, MENUID_DIAG_PAGEDOWN);
        AddMenuDefinition("Return",    MENUID_DIAGNOSTICS, MENU_END_SENTINEL);

}

 
