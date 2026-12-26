// Setting clock
#define MENUID_SETRTC       10
#define MENUID_SETDATE      11
#define MENUID_ADDDAY       12
#define MENUID_SUBDAY       13
#define MENUID_ADDMONTH     14
#define MENUID_SUBMONTH     15
#define MENUID_ADDYEAR      16
#define MENUID_SUBYEAR      17


#define MENUID_SETTIME      20
#define MENUID_RESETSEC     21
#define MENUID_ADDMINUTE    22
#define MENUID_SUBMINUTE    23
#define MENUID_ADDHOUR      24
#define MENUID_SUBHOUR      25


#define MENUID_TESTOUTPUT   30
#define MENUID_TEST_BOILER  31
#define MENUID_TEST_ZONE1   32
#define MENUID_TEST_ZONE2   33
#define MENUID_TEST_ZONE3   34
#define MENUID_TEST_ZONE4   35
#define MENUID_TEST_HW      36
#define MENUID_TEST_RESET   37
#define MENUID_TEST_ZONE5   38
#define MENUID_TEST_ZONE6   39

#define MENUID_DIAGNOSTICS    50
#define MENUID_DIAG_PAGEUP    51
#define MENUID_DIAG_PAGEDOWN  52

// Single unified Boost menu - hot water and every named zone, all with
// the same 15 Min/30 Min/Cancel shape.
#define MENUID_BOOST                60

#define MENUID_BOOST_HW             61
#define MENUID_BOOST_HW15           62
#define MENUID_BOOST_HW30           63
#define MENUID_BOOST_HWCANCEL       64

#define MENUID_BOOST_LIVING         65
#define MENUID_BOOST_LIVING15       66
#define MENUID_BOOST_LIVING30       67
#define MENUID_BOOST_LIVINGCANCEL   68

#define MENUID_BOOST_KIDDIES        69
#define MENUID_BOOST_KIDDIES15      70
#define MENUID_BOOST_KIDDIES30      71
#define MENUID_BOOST_KIDDIESCANCEL  72

#define MENUID_BOOST_MASTER         73
#define MENUID_BOOST_MASTER15       74
#define MENUID_BOOST_MASTER30       75
#define MENUID_BOOST_MASTERCANCEL   76

#define MENUID_BOOST_STUDY          77
#define MENUID_BOOST_STUDY15        78
#define MENUID_BOOST_STUDY30        79
#define MENUID_BOOST_STUDYCANCEL    80

// See QUACK.md's "Clock sync" section - first child of Set Clock (most
// likely one to be used), not grouped with MENUID_SETRTC's 10-17 range
// since there wasn't a contiguous gap big enough for three more ids there.
#define MENUID_SYNCCLOCK        90
#define MENUID_SYNCCLOCK_PAGEUP   91
#define MENUID_SYNCCLOCK_PAGEDOWN 92


void BuildCentralHeatingMenuDefinitions();
