#ifndef OPENKNX_LOGIC_IGNORE
#pragma once
#include "LogicValue.h"
#include "OpenKNX.h"
#include "Timer.h"
#include "TimerRestore.h"
#include "knxprod.h"
#include <Wire.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#define LOAD_COUNTER_MAX 50 // number of call per second allowed per logic channel

#define SAVE_BUFFER_START_PAGE 0 // All stored KO data begin at this page and takes 40 pages,
#define SAVE_BUFFER_NUM_PAGES 41 // so next store should start at page 41

// enum gate transitions
#define VAL_Gate_Closed_Close 0
#define VAL_Gate_Closed_Open 1
#define VAL_Gate_Open_Close 2
#define VAL_Gate_Open_Open 3
#define VAL_Gate_Init_Close 4
#define VAL_Gate_Init_Open 5

// flags for in- and output
#define BIT_EXT_INPUT_1 0x01
#define BIT_EXT_INPUT_2 0x02
#define BIT_INT_INPUT_1 0x04
#define BIT_INT_INPUT_2 0x08
#define BIT_INPUT_MASK 0x0F
#define BIT_FIRST_PROCESSING 0x20
#define BIT_PREVIOUS_GATE 0x40
#define BIT_INITIAL_GATE 0x80

#define BIT_OUTPUT_LOGIC 0x01
#define BIT_OUTPUT_BLINK 0x02
#define BIT_OUTPUT_PREVIOUS 0x04
#define BIT_OUTPUT_INITIAL 0x08
#define BIT_OUTPUT_DEBUG 0x10

// enum fo IOIndex
#define IO_Absolute 0
#define IO_Input1 BIT_EXT_INPUT_1 // 1
#define IO_Input2 BIT_EXT_INPUT_2 // 2
#define IO_Output 3

// pipeline steps
#define PIP_STARTUP 0x00000001                 // startup delay for each channel
#define PIP_REPEAT_INPUT1 0x00000002           // send read requests for input 1
#define PIP_REPEAT_INPUT2 0x00000004           // send read requests for input 2
#define PIP_CONVERT_INPUT1 0x00000008          // convert input value 1 to bool
#define PIP_CONVERT_INPUT2 0x00000010         // convert input value 2 to bool
#define PIP_LOGIC_EXECUTE 0x00000020          // do logical step
#define PIP_STAIRLIGHT 0x00000040             // do stairlight delay
#define PIP_BLINK 0x00000080                 // do blinking during stairlight
#define PIP_ON_DELAY 0x00000100              // delay on signal
#define PIP_OFF_DELAY 0x00000200             // delay off signal
#define PIP_OUTPUT_FILTER_ON 0x00000400     // Filter repeated signals
#define PIP_OUTPUT_FILTER_OFF 0x00000800    // Filter repeated signals
#define PIP_ON_REPEAT 0x00001000            // repeat on signal
#define PIP_OFF_REPEAT 0x00002000           // repeat off signal
#define PIP_TIMER_INPUT 0x0004000         // process timer as input signal
#define PIP_RUNNING 0x0008000             // is a currently running channel
#define PIP_TIMER_RESTORE_STATE 0x0010000 // timer restore is active for this channel
#define PIP_TIMER_RESTORE_STEP 0x0020000 // timer restore for this channel was processed an other day back
#define PIP_LOCK_ACTIVE 0x0040000             // is a lock active for this channel

#define TIMD_WEEKDAY_MASK 0x0007
#define TIMD_WEEKDAY_SHIFT 0
#define TIMD_MINUTE_MASK 0x01F8
#define TIMD_MINUTE_SHIFT 3
#define TIMD_HOUR_MASK 0x3E00
#define TIMD_HOUR_SHIFT 9
#define TIMD_VALUE_MASK 0x8000
#define TIMD_VALUE_SHIFT 15

#define TIMY_MONTH_MASK 0x00F8
#define TIMY_MONTH_SHIFT 3
#define TIMY_ISWEEKDAY_MASK 0x0100
#define TIMY_ISWEEKDAY_SHIFT 8
#define TIMY_DAY_MASK 0xFE00
#define TIMY_DAY_SHIFT 9
#define TIMY_MONDAY_MASK 0x8000
#define TIMY_MONDAY_SHIFT 15
#define TIMY_TUESDAY_MASK 0x4000
#define TIMY_TUESDAY_SHIFT 14
#define TIMY_WEDNESDAY_MASK 0x2000
#define TIMY_WEDNESDAY_SHIFT 13
#define TIMY_THURSDAY_MASK 0x1000
#define TIMY_THURSDAY_SHIFT 12
#define TIMY_FRIDAY_MASK 0x0800
#define TIMY_FRIDAY_SHIFT 11
#define TIMY_SATURDAY_MASK 0x0400
#define TIMY_SATURDAY_SHIFT 10
#define TIMY_SUNDAY_MASK 0x0200
#define TIMY_SUNDAY_SHIFT 9

#define VAL_Tim_Every_Minute 63
#define VAL_Tim_Every_Hour 31
#define VAL_Tim_Every_Weekday 0
#define VAL_Tim_Every_Day 0
#define VAL_Tim_Every_Month 0
#define VAL_Tim_Last_Day 32

#define VAL_Tim_YearTimerCount 4
#define VAL_Tim_DayTimerCount 8

class Logic;

class LogicChannel : public OpenKNX::Channel
{
  private:
    // instance
    // uint8_t mChannelId;
#if LOGIC_TRACE
    static char sFilter[30];
    static char sTimeOutputBuffer[10];
    char *logTimeBase(uint16_t iParamIndex);
    int logChannel(const char *format, ...);
    bool debugFilter();
#endif
    uint32_t calcParamIndex(uint16_t iParamIndex);
    uint16_t calcKoNumber(uint8_t iIOIndex);
    uint8_t getByteParam(uint16_t iParamIndex);
    int8_t getSByteParam(uint16_t iParamIndex);
    uint16_t getWordParam(uint16_t iParamIndex);
    int16_t getSWordParam(uint16_t iParamIndex);
    uint32_t getIntParam(uint16_t iParamIndex);
    int32_t getSIntParam(uint16_t iParamIndex);
    float getFloatParam(uint16_t iParamIndex);
    uint8_t *getStringParam(uint16_t iParamIndex);
    uint32_t getTimeDelayParam(uint16_t iParamIndex, bool iAsSeconds = false);
    GroupObject *getKo(uint8_t iIOIndex);
    Dpt &getKoDPT(uint8_t iIOIndex, bool iHandleDpt2asByte = false);
    uint16_t checkAdditionalWrite(bool iOn);
    void knxWrite(uint8_t iIOIndex, KNXValue &iValue, bool iOn, bool iAdditional = true);
    void knxWriteBool(uint8_t iIOIndex, bool iValue, bool iOn);
    void knxWriteInt(uint8_t iIOIndex, int32_t iValue, bool iOn);
    // void knxWriteRawInt(uint8_t iIOIndex, int32_t iValue, bool iOn);
    void knxWriteFloat(uint8_t iIOIndex, float iValue, bool iOn);
    void knxWriteString(uint8_t iIOIndex, const char *iValue);
    void knxRead(uint8_t iIOIndex);
    void knxResetDevice(uint16_t iParamIndex);
    LogicValue getParamForDelta(PT_LogicDpt iDpt, uint16_t iParamIndex);
    LogicValue getParamByDpt(PT_LogicDpt iDpt, uint16_t iParamIndex);
    LogicValue getInputValue(uint8_t iIOIndex, PT_LogicDpt *eDpt);
    LogicValue getKoValue(uint8_t iIOIndex, PT_LogicDpt iDpt);
    LogicValue getKoValue(GroupObject *iKo, PT_LogicDpt iDpt, bool iIsInput);
    LogicValue getOtherKoValue(uint16_t iKoNumber, uint16_t iDptParamIndex);
    void writeConstantValue(uint16_t iParamIndex, bool iOn);
    void writeParameterValue(uint8_t iIOIndex, bool iOn);
    void writeFunctionValue(uint16_t iParamIndex, bool iOn);
    void writeOtherKoValue(uint16_t iParamIndex, bool iIsRelative, uint16_t iDptIndex, bool iOn);
    void writeValue(LogicValue iValue, bool iOn);
    void setStatusLed(uint16_t iParamIndex);

    bool isInputActive(uint8_t iIOIndex);
    bool isInputValid(uint8_t iIOIndex);
    bool isInputInverted(uint8_t iIOIndex);

    void startStartup();
    void processStartup();
    void processRepeatInput1();
    void processRepeatInput2();
    void stopRepeatInput(uint8_t iIOIndex);
    void startConvert(uint8_t iIOIndex, uint8_t iStopIndex);
    bool checkConvertValues(uint16_t iParamValues, PT_LogicDpt iDpt, int32_t iValue);
    void processConvertInput(uint8_t iIOIndex);
    void startLogic(uint8_t iIOIndex, bool iValue);
    void processLogic();
    void startStairlight(bool iOutput);
    void processStairlight();
    void startBlink();
    void processBlink();
    void startOnDelay();
    void processOnDelay();
    void startOffDelay();
    void processOffDelay();
    void startOutputFilter(bool iOutput);
    void processOutputFilter();
    void startOnOffRepeat(bool iOutput);
    void processOnOffRepeat();
    void lockResetQueue(bool iLock, bool iOutput);
    void startLock(bool iOutput);
    void processLock(bool iOutput);
    bool processLockTrigger(PT_LockTrigger iTrigger);

    void saveOutput(bool iValue);
    void processOutput(bool iValue);

    bool readOneInputFromFlash(uint8_t iIOIndex);

    // Start of Timer implementation
    void processTimerInput();
    bool checkTimerAll(Timer &iTimer, bool iHandleAsSunday, bool *iValue, uint8_t *iValueNum);
    bool checkTimerToday(Timer &iTimer, uint8_t iTimerIndex, bool iHandleAsSunday);
    bool checkWeekday(Timer &iTimer, uint8_t iWeekday, bool iHandleAsSunday);
    bool checkTimerTime(Timer &iTimer, uint8_t iTimerIndex, uint16_t iBitfield, int8_t iHour, int8_t iMinute, bool iSkipWeekday, bool iHandleAsSunday, bool iWithGenericTime);
    bool checkPointInTime(Timer &iTimer, uint8_t iTimerIndex, uint16_t iBitfield, bool iSkipWeekday, bool iHandleAsSunday);
    bool checkSunAbs(Timer &iTimer, uint8_t iSunInfo, uint8_t iTimerIndex, uint16_t iBitfield, bool iSkipWeekday, bool iHandleAsSunday, bool iMinus);
    bool checkSunLimit(Timer &iTimer, uint8_t iSunInfo, uint8_t iTimerIndex, uint16_t iBitfield, bool iSkipWeekday, bool iHandleAsSunday, bool iLatest);
    bool checkSunDegree(Timer &iTimer, uint8_t iSunInfo, uint8_t iTimerIndex, uint16_t iBitfield, bool iSkipWeekday, bool iHandleAsSunday, bool iDown);
    int16_t getTimerAll(Timer &iTimer, bool iHandleAsSunday, bool *iValue, uint8_t *iValueNum);
    int16_t getTimerTime(Timer &iTimer, uint8_t iTimerIndex, uint16_t iBitfield, int8_t iHour, int8_t iMinute, bool iSkipWeekday, bool iHandleAsSunday);
    int16_t getPointInTime(Timer &iTimer, uint8_t iTimerIndex, uint16_t iBitfield, bool iSkipWeekday, bool iHandleAsSunday);
    int16_t getSunAbs(Timer &iTimer, uint8_t iSunInfo, uint8_t iTimerIndex, uint16_t iBitfield, bool iSkipWeekday, bool iHandleAsSunday, bool iMinus);
    int16_t getSunLimit(Timer &iTimer, uint8_t iSunInfo, uint8_t iTimerIndex, uint16_t iBitfield, bool iSkipWeekday, bool iHandleAsSunday, bool iLatest);
    int16_t getSunDegree(Timer &iTimer, uint8_t iSunInfo, uint8_t iTimerIndex, uint16_t iBitfield, bool iSkipWeekday, bool iHandleAsSunday, bool iDown);
    // uint32_t getTimerNow(bool iMidnight);
    void processTimerRestoreState(TimerRestore &iTimer);
    const std::string name() override;

  protected:
    union uInputProcessing
    {
        struct
        {
            uint32_t repeatInput1Delay;
            uint32_t repeatInput2Delay;
        };
        struct
        {
            uint8_t activeTimer;
            uint8_t processedTimer;
        };
    };

    // static
    static Timer &sTimer;
    static TimerRestore &sTimerRestore;

    // instance
    char pLogPrefix[4];
    virtual const std::string logPrefix() override;
    /* Runtime information per channel */
    uint8_t pTriggerIO;        // Bitfield: Which input (0-3) triggered processing, Bit 4-7 are previous input (currently just internal inputs evaluated)
    uint8_t pValidActiveIO;    // Bitfield: validity flags for input (0-3) values and active inputs (4-7)
    uint8_t pCurrentIn;        // Bitfield: current input (0-3), free (4), first processing (5), previous gate (6) and initial gate (7) values
    uint8_t pCurrentOut;       // Bitfield: logic output (0), blink output (1), previous output (2), initial output (3), debug output (4), lock output (5)
    uint32_t pCurrentPipeline; // Bitfield: indicator for current pipeline step

    uint8_t pCurrentIODebug; // Bitfield: current input (0-3), logic output (4)
    uint8_t pCurrentTimerValueNum = 0;
    LogicChannel *pLinkedTimerChannel = nullptr;
    // uint32_t pRepeatInput1Delay;  // used also for timer preparation
    // uint32_t pRepeatInput2Delay;  // used also for timer processing
    uInputProcessing pInputProcessing;
    uint32_t pStairlightDelay;
    uint32_t pBlinkDelay;
    uint32_t pOnDelay;
    uint32_t pOffDelay;
    uint32_t pRepeatOnOffDelay;
    uint32_t pLoadCounterDelay = 0;

  public:
    // Constructors
    LogicChannel(uint8_t iChannelNumber);
    ~LogicChannel();

    // static
    static uint8_t pLoadCounterMax;
    static uint8_t pLoadChannel;
    static uint16_t calcKoNumber(uint8_t iIOIndex, uint8_t iChannelId);
    static GroupObject *getKoForChannel(uint8_t iIOIndex, uint8_t iChannelId);
    static void saveEmpty();
    static void restoreEmpty();
    // static float getFloat(uint8_t *data);

    // instance
    uint8_t pLoadCounter = 0;
    bool checkDpt(uint8_t iIOIndex, PT_LogicDpt iDpt);
    void processInput(uint8_t iIOIndex);
    void processInternalInput(uint8_t iIOIndex, bool iValue);
    void processInternalInputs(uint8_t iChannelId, bool iValue);
    bool processCommand(const std::string iCmd, bool iDebugKo);
    void startTimerInput();
    void startTimerRestoreState();
    void stopTimerRestoreState();
    void restore();
    void restore(uint8_t iIOIndex);
    void save();
    uint8_t saveKoDpt(uint8_t iIOIndex);
    void saveKoValue(uint8_t iIOIndex, uint8_t *eValue);

    void prepareChannel();
    void prepareInternalInput(uint8_t iIOindex, uint16_t iParamIndex);
    void loop();
};
#endif