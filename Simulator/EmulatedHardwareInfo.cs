using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using System.Runtime.InteropServices;

namespace CentralHeatingEmulator
{
    /// <summary>
    /// Defines the callback
    /// </summary>
    public delegate void CallbackDelegate(int cookie);

    /// <summary>
    /// Registers for a callback of timer
    /// </summary>
    public delegate void RegisterForTimerDelegate(int cookie, int milliSeconds, CallbackDelegate callback);

    /// <summary>
    /// Enables/Disables a timer
    /// </summary>
    public delegate void EnableTimerDelegate(int cookie, bool enabled);

    /// <summary>
    /// Gets RTC
    /// </summary>
    public delegate void GetRtcDelegate(ref DateTimeStruct dts);

    /// <summary>
    /// Sets RTC
    /// </summary>
    public delegate void SetRtcDelegate(ref DateTimeStruct dts);
    
    /// <summary>
    /// Directly writes the buffer to display - 154 bytes is
    /// DISPLAY_ROWS*DISPLAY_COLS (7x22) from Common/DisplayLayout.h.
    /// </summary>
    public delegate void WriteDisplayBufferDelegate(
        [MarshalAs(UnmanagedType.LPArray, SizeConst = 154)]
        byte[] buffer);

    
    public delegate void GetWaitingKeysDelegate(
        [In, Out][MarshalAs(UnmanagedType.LPArray, SizeConst = 16)]
        byte[] buffer, ref byte readCount);

    /// <summary>
    /// Uses 5 bits to read the status of the inputs
    /// </summary>
    public delegate void GetInputPortValuesDelegate(ref byte value);

    /// <summary>
    /// Uses 8 bytes to set port values
    /// </summary>
    public delegate void SetOutputPortValuesDelegate(byte value);


    /// <summary>
    /// Reads the hotwater temp if possible
    /// </summary>
    /// <param name="value"></param>
    public delegate void ReadHotWaterTemperatureDelegate(ref float value);


    // Delegate for Heart beat
    public delegate void HeartBeatDelegate();


    /// <summary>
    /// Read the last network packet from the host/
    /// Unmanaged allocates the buffer, with fixed length, and hands over to managed to fill in as needed
    /// </summary>
    public delegate void ReadLastNetworkPacketDelegate(IntPtr data, int maxLength);


    /// <summary>
    /// Sends a new null terminated string on to the network interface.
    /// </summary>
    /// <param name="data"></param>
    public delegate void SendNetworkPacketDelegate([In][MarshalAs(UnmanagedType.LPStr)]string data);

    /// <summary>
    /// Displays a message and dies
    /// </summary>
    public delegate void CrashDumpDelegate(
        [MarshalAs(UnmanagedType.LPStr)]
        string message);

    /// <summary>
    /// Wifi connect state - 1 if connected, 0 if still (re)connecting (a
    /// plain byte out-param, same as GetInputPortValuesDelegate, to match
    /// the native side's unsigned char* exactly rather than marshaling a
    /// 4-byte Win32 BOOL). Not real on the Pico yet (see
    /// HardwareAbstraction.h) - this is the one platform where it's backed
    /// by something a person can actually toggle.
    /// </summary>
    public delegate void GetWifiStateDelegate(ref byte isConnected);

    /// <summary>
    /// Seconds since a network packet was actually received - not whether
    /// its content changed, a real "did anything arrive" signal,
    /// independent of GetWifiStateDelegate above.
    /// </summary>
    public delegate void GetSecondsSinceLastPacketDelegate(ref uint seconds);


    public struct EmulatedHardwareInfo
    {
        
        /// <summary>
        /// Call this to register a timer
        /// </summary>
        public RegisterForTimerDelegate RegisterForTimer;

        /// <summary>
        /// Enables/disables timer
        /// </summary>
        public EnableTimerDelegate EnableTimer;

        /// <summary>
        /// Access RTC
        /// </summary>
        public GetRtcDelegate GetRtc;

        /// <summary>
        /// Set RTC
        /// </summary>
        public SetRtcDelegate SetRtc;

        /// <summary>
        /// Blat the buffer
        /// </summary>
        public WriteDisplayBufferDelegate WriteDisplayBuffer;

        /// <summary>
        /// Get Key state
        /// </summary>
        public GetWaitingKeysDelegate GetWaitingKeys;

        /// <summary>
        /// Gets the input
        /// </summary>
        public GetInputPortValuesDelegate GetInputPortValues;


        /// <summary>
        /// Sets output
        /// </summary>
        public SetOutputPortValuesDelegate SetOutputPortValues;


        /// <summary>
        /// Reads hot water temp
        /// </summary>
        public ReadHotWaterTemperatureDelegate ReadHotWaterTemperature;


        /// Provides a heart beat
        public HeartBeatDelegate HeartBeat;

        /// <summary>
        /// Reads last network packet
        /// </summary>
        public ReadLastNetworkPacketDelegate ReadLastNetworkPacket;


        /// <summary>
        /// Send a network packet to the host
        /// </summary>
        /// <param name="data"></param>
        public SendNetworkPacketDelegate SendNetworkPacket;


        /// <summary>
        /// Provides a crash dump
        /// </summary>
        public CrashDumpDelegate CrashDump;

        /// <summary>
        /// Wifi connect state
        /// </summary>
        public GetWifiStateDelegate GetWifiState;

        /// <summary>
        /// Seconds since a network packet was actually received
        /// </summary>
        public GetSecondsSinceLastPacketDelegate GetSecondsSinceLastPacket;
    }
}
