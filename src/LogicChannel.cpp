#ifndef OPENKNX_LOGIC_IGNORE
#include "LogicChannel.h"
#include "Logic.h"
#include "LogicFunction.h"
#include "LogicLed.h"
#include "OpenKNX.h"

#ifndef abs
    #define abs(x) ((x) > 0 ? (x) : -(x))
#endif

Timer &LogicChannel::sTimer = Timer::instance();
TimerRestore &LogicChannel::sTimerRestore = TimerRestore::instance(); // singleton
uint8_t LogicChannel::pLoadCounterMax = 0;
uint8_t LogicChannel::pLoadChannel = 0;

#if LOGIC_TRACE
char LogicChannel::sFilter[30] = "";
char LogicChannel::sTimeOutputBuffer[10] = "";
#endif

/******************************
 * Constructors
 * ***************************/
LogicChannel::LogicChannel(uint8_t iChannelNumber)
{
    _channelIndex = iChannelNumber;
    // initialize most important runtime fields
    pCurrentPipeline = 0;
    pValidActiveIO = 0;
    pTriggerIO = 0;
    pCurrentIn = BIT_INITIAL_GATE;
    pCurrentOut = BIT_OUTPUT_INITIAL; // tri-state output, at the beginning we are undefined
    pLogPrefix[0] = 'C';
    pLogPrefix[1] = '0' + (iChannelNumber + 1) / 10;
    pLogPrefix[2] = '0' + (iChannelNumber + 1) % 10;
    pLogPrefix[3] = 0;
}

LogicChannel::~LogicChannel()
{
}

/******************************
 * Debug helper
 * ***************************/

const std::string LogicChannel::logPrefix()
{
    return std::string(pLogPrefix);
}

#if LOGIC_TRACE
char *LogicChannel::logTimeBase(uint16_t iParamIndex)
{
    uint16_t lTime = getWordParam(iParamIndex);
    switch (lTime & 0xC000)
    {
        case 0x0000:
            /* seconds */
            sprintf(sTimeOutputBuffer, "%5i s", lTime & 0x3FFF);
            break;
        case 0x4000:
            /* minutes */
            sprintf(sTimeOutputBuffer, "%5i m", lTime & 0x3FFF);
            break;
        case 0x8000:
            /* hours */
            sprintf(sTimeOutputBuffer, "%5i h", lTime & 0x3FFF);
            break;
        case 0xC000:
            /* 1/10 s*/
            sprintf(sTimeOutputBuffer, "%5.1f s", (lTime & 0x3FFF) / 10.0);
            break;
        default:
            sprintf(sTimeOutputBuffer, "(no time)");
            break;
    }
    return sTimeOutputBuffer;
}

// channel debug output
int LogicChannel::logChannel(const char *iFormat, ...)
{
    // char lBuffer[256];
    // uint8_t lBufferPos = channelIndex() * 2;
    // memset(lBuffer, ' ', lBufferPos + 1);
    // lBuffer[lBufferPos] = 'C';
    // sprintf(lBuffer + lBufferPos + 1, "%02i-", channelIndex() + 1);
    // va_list lArgs;
    // va_start(lArgs, iFormat);
    // int lResult = vsnprintf(lBuffer + lBufferPos + 4, 252 - lBufferPos, iFormat, lArgs);
    // va_end(lArgs);
    // logInfoP(lBuffer);
    // return lResult;
    // char lBuffer[255];
    // sprintf(lBuffer, "C%02i-", channelIndex() + 1);
    logIndent((channelIndex() % 20) + 1);
    va_list lArgs;
    va_start(lArgs, iFormat);
    logTraceP(iFormat, lArgs);
    va_end(lArgs);
    logIndent(0);
    return 1;
}

bool LogicChannel::debugFilter()
{
    char lChannel[3];
    bool lReturn = true;
    if (sFilter[0])
    {
        sprintf(lChannel, "%02i", channelIndex() + 1);
        lReturn = (sFilter[0] == lChannel[0]) && (sFilter[1] == lChannel[1]);
        for (uint8_t i = 2; !lReturn && sFilter[i] && i < 30; i = i + 2)
        {
            lReturn = (sFilter[i] == lChannel[0]) && (sFilter[i + 1] == lChannel[1]);
        }
    }
    return lReturn;
}
#endif

/******************************
 * Parameter helper
 * ***************************/
uint32_t LogicChannel::calcParamIndex(uint16_t iParamIndex)
{
    uint32_t lResult = iParamIndex + channelIndex() * LOG_ParamBlockSize + LOG_ParamBlockOffset;
    return lResult;
}

uint8_t LogicChannel::getByteParam(uint16_t iParamIndex)
{
    uint8_t lValue = knx.paramByte(calcParamIndex(iParamIndex));
    return lValue;
}

int8_t LogicChannel::getSByteParam(uint16_t iParamIndex)
{
    uint8_t *lRef = knx.paramData(calcParamIndex(iParamIndex));
    return lRef[0];
}

uint16_t LogicChannel::getWordParam(uint16_t iParamIndex)
{
    return knx.paramWord(calcParamIndex(iParamIndex));
}

int16_t LogicChannel::getSWordParam(uint16_t iParamIndex)
{
    uint8_t *lRef = knx.paramData(calcParamIndex(iParamIndex));
    return lRef[0] * 256 + lRef[1];
}

uint32_t LogicChannel::getIntParam(uint16_t iParamIndex)
{
    return knx.paramInt(calcParamIndex(iParamIndex));
}

int32_t LogicChannel::getSIntParam(uint16_t iParamIndex)
{
    return knx.paramInt(calcParamIndex(iParamIndex));
}

float LogicChannel::getFloatParam(uint16_t iParamIndex)
{
    uint16_t lIndex = calcParamIndex(iParamIndex);
    float lFloat = knx.paramFloat(lIndex, Float_Enc_IEEE754Single);
    return lFloat;
}

uint8_t *LogicChannel::getStringParam(uint16_t iParamIndex)
{
    uint16_t lIndex = calcParamIndex(iParamIndex);
    return knx.paramData(lIndex);
}

/*******************************
 * ComObject helper
 * ****************************/
// static
uint16_t LogicChannel::calcKoNumber(uint8_t iIOIndex, uint8_t iChannelId)
{
    // do not use iIOIndex = 0
    uint16_t lKoNumber = LOG_KoOffset + iChannelId * LOG_KoBlockSize;
    switch (iIOIndex)
    {
        case IO_Input1:
            lKoNumber += LOG_KoKOfE1;
            break;
        case IO_Input2:
            lKoNumber += LOG_KoKOfE2;
            break;
        case IO_Output:
            lKoNumber += LOG_KoKOfO;
            break;
        default:
            lKoNumber = iChannelId;
            break;
    }
    return lKoNumber;
}

// static
GroupObject *LogicChannel::getKoForChannel(uint8_t iIOIndex, uint8_t iChannelId)
{
    return &knx.getGroupObject(calcKoNumber(iIOIndex, iChannelId));
}

uint16_t LogicChannel::calcKoNumber(uint8_t iIOIndex)
{
    return LogicChannel::calcKoNumber(iIOIndex, channelIndex());
}

GroupObject *LogicChannel::getKo(uint8_t iIOIndex)
{
    // new behaviour since 4.0: We support also external KO for input
    GroupObject *lKo = nullptr;
    int16_t lExternalAccess = 0;
    PT_KORelInput lAbsRel = PT_KORelInput::None;
    if (iIOIndex == IO_Input1)
    {
        lExternalAccess = ParamLOG_fE1OtherKORel;
        lAbsRel = ParamLOG_fE1UseOtherKO;
    }
    else if (iIOIndex == IO_Input2)
    {
        lExternalAccess = ParamLOG_fE2OtherKORel;
        lAbsRel = ParamLOG_fE2UseOtherKO;
    }
    uint16_t lKoNumber = calcKoNumber(iIOIndex);
    switch (lAbsRel)
    {
        case PT_KORelInput::Absolute:
            if (lExternalAccess > 0 && lExternalAccess <= MAIN_MaxKoNumber)
                lKoNumber = lExternalAccess;
            break;

        case PT_KORelInput::Relative:
        {
            int16_t lNewKoNumber = lKoNumber + lExternalAccess;
            if (lNewKoNumber > 0 && lNewKoNumber <= MAIN_MaxKoNumber)
                lKoNumber = lNewKoNumber;
        }
        break;
        default:
            break;
    }
    lKo = &knx.getGroupObject(lKoNumber);
    return lKo;
}

Dpt &LogicChannel::getKoDPT(uint8_t iIOIndex, bool iHandleDpt2asByte /* = false */)
{
    PT_LogicDpt lDpt;
    switch (iIOIndex)
    {
        case IO_Input1:
            lDpt = ParamLOG_fE1Dpt;
            break;
        case IO_Input2:
            lDpt = ParamLOG_fE2Dpt;
            break;
        case IO_Output:
            lDpt = ParamLOG_fODpt;
            break;
        default:
            lDpt = PT_LogicDpt::DPT_1;
            break;
    }
    if (iHandleDpt2asByte && lDpt == PT_LogicDpt::DPT_2) // DPT2
        lDpt = PT_LogicDpt::DPT_5; // handle DPT2 as DPT5 for internal processing
    return Logic::getDPT(lDpt);
}

uint16_t LogicChannel::checkAdditionalWrite(bool iOn)
{
    int16_t lKoNumber = 0;
    PT_KORelInput lAbsRel = PT_KORelInput::None;
    if (iOn)
    {
        lAbsRel = ParamLOG_fOOnKOSend;
        switch (lAbsRel)
        {
            case PT_KORelInput::Absolute:
                lKoNumber = ParamLOG_fOOnKOSendNumber;
                break;
            case PT_KORelInput::Relative:
                lKoNumber = ParamLOG_fOOnKOSendNumberRel + calcKoNumber(IO_Output);
                break;
            default:
                lKoNumber = 0;
                break;
        }
    }
    else
    {
        lAbsRel = ParamLOG_fOOffKOSend;
        switch (lAbsRel)
        {
            case PT_KORelInput::Absolute:
                lKoNumber = ParamLOG_fOOffKOSendNumber;
                break;
            case PT_KORelInput::Relative:
                lKoNumber = ParamLOG_fOOffKOSendNumberRel + calcKoNumber(IO_Output);
                break;
            default:
                lKoNumber = 0;
                break;
        }
    }
    if (lKoNumber < 1 || lKoNumber > MAIN_MaxKoNumber)
        lKoNumber = 0;
    return lKoNumber;
}

void LogicChannel::knxWrite(uint8_t iIOIndex, KNXValue &iValue, bool iOn, bool iAdditional /* = true */)
{
    PT_SendOnChange lSendOnChanged = ParamLOG_fOSendOnChange;
    GroupObject *lKo = getKo(iIOIndex);
    Dpt &lDpt = getKoDPT(iIOIndex, true);
    if (lSendOnChanged == PT_SendOnChange::Nur_geaenderte_Werte_senden)
        lKo->valueCompare(iValue, lDpt);
    else
        lKo->value(iValue, lDpt);
    if (iAdditional)
    {
        uint16_t lKoNumber = checkAdditionalWrite(iOn);
        if (lKoNumber > 0)
        {
            lKo = &knx.getGroupObject(lKoNumber);
            if (lSendOnChanged == PT_SendOnChange::Nur_geaenderte_Werte_senden)
                lKo->valueCompare(iValue, lDpt);
            else
                lKo->value(iValue, lDpt);
        }
    }
}

// write value to bus
void LogicChannel::knxWriteBool(uint8_t iIOIndex, bool iValue, bool iOn)
{
#if LOGIC_TRACE
    logChannel("knxWrite KO %d bool value %d", calcKoNumber(iIOIndex), iValue);
#endif
    KNXValue lValue = iValue;
    knxWrite(iIOIndex, lValue, iOn);
}

void LogicChannel::knxWriteInt(uint8_t iIOIndex, int32_t iValue, bool iOn)
{
#if LOGIC_TRACE
    logChannel("knxWrite KO %d int value %li", calcKoNumber(iIOIndex), iValue);
#endif
    KNXValue lValue = iValue;
    knxWrite(iIOIndex, lValue, iOn);
}

// void LogicChannel::knxWriteRawInt(uint8_t iIOIndex, int32_t iValue, bool iOn)
// {
// #if LOGIC_TRACE
//     logChannel("knxWrite KO %d int value %li", calcKoNumber(iIOIndex), iValue);
// #endif
//     GroupObject *lKo = getKo(iIOIndex);
//     uint8_t *lValueRef = lKo->valueRef();
//     *lValueRef = iValue;
//     lKo->objectWritten();
//     uint16_t lKoNumber = checkAdditionalWrite(iOn);
//     if (lKoNumber > 0)
//     {
//         GroupObject &lKo = knx.getGroupObject(lKoNumber);
//         uint8_t *lValueRef = lKo.valueRef();
//         *lValueRef = iValue;
//         lKo.objectWritten();
//     }
// }

void LogicChannel::knxWriteFloat(uint8_t iIOIndex, float iValue, bool iOn)
{
#if LOGIC_TRACE
    logChannel("knxWrite KO %d float value %f", calcKoNumber(iIOIndex), iValue);
#endif
    KNXValue lValue = iValue;
    knxWrite(iIOIndex, lValue, iOn);
}

void LogicChannel::knxWriteString(uint8_t iIOIndex, const char *iValue)
{
#if LOGIC_TRACE
    logChannel("knxWrite KO %d string value %s", calcKoNumber(iIOIndex), iValue);
#endif
    KNXValue lValue = iValue;
    knxWrite(iIOIndex, lValue, false, false);
}

// send read request on bus
void LogicChannel::knxRead(uint8_t iIOIndex)
{
#if LOGIC_TRACE
    logChannel("knxReadRequest send from KO %d", calcKoNumber(iIOIndex));
#endif
    getKo(iIOIndex)->requestObjectRead();
}

// send reset device to bus
void LogicChannel::knxResetDevice(uint16_t iParamIndex)
{
    uint16_t lAddress = getWordParam(iParamIndex);
    uint16_t lLocalAddress = knx.individualAddress();
#if LOGIC_TRACE
    uint8_t lHigh = lAddress >> 8;
    logChannel("knxResetDevice with PA %d.%d.%d", lHigh >> 4, lHigh & 0xF, lAddress & 0xFF);
#endif
    if (lAddress == lLocalAddress)
    {
        // here we have to do a local restart (restart own device)
        if (knx.beforeRestartCallback() != 0)
            knx.beforeRestartCallback()();
        // Flush the Flash before resetting
        knx.writeMemory();
        knx.platform().restart();
    }
    else
        knx.restart(lAddress);
}

void LogicChannel::setStatusLed(uint16_t iParamIndex)
{
    uint8_t lStatusChannel = getByteParam(iParamIndex + 4) & LOG_fOOnLedProviderMask;
    OpenKNX::Led::FunctionGroup *lLed = openknx.ledFunctions.get(90 + lStatusChannel);
    if (!lLed->active()) return;

    uint32_t lRGBColor = getIntParam(iParamIndex) >> 8;
    uint8_t lEffect = getByteParam(iParamIndex + 5) & LOG_fOOnLedEffectMask;
    uint16_t lDuration = getWordParam(iParamIndex + 6);
    switch (lEffect)
    {
        case 1: 
            lLed->color(lRGBColor);
            lLed->on();
            break;
        
        case 2: 
            lLed->color(lRGBColor);
            lLed->blinking(lDuration);
            break;

        case 3: 
            lLed->color(lRGBColor);
            lLed->pulsing(lDuration);
            break;
        
        case 4: 
            lLed->color(lRGBColor);
            lLed->flash(lDuration);
            break;
                
        default:
            lLed->off();
            break;
    }
}

/********************************
 * Logic helper functions
 * *****************************/

// we get an dpt dependant parameter value for different
// input evaluation
LogicValue LogicChannel::getParamForDelta(PT_LogicDpt iDpt, uint16_t iParamIndex)
{
    if (iDpt == PT_LogicDpt::DPT_9 || iDpt == PT_LogicDpt::DPT_14)
    {
        LogicValue lValue = getFloatParam(iParamIndex);
        return lValue;
    }
    else
    {
        LogicValue lValue = (int32_t)getIntParam(iParamIndex);
        return lValue;
    }
}

// we get here numeric params by their DPT
// DPT1,2,5,6,7,8,17,232 => straight forward int values
// DPT2,17 => straight forward byte values
// DPT5001 => scale down to [0..100]
// DPT9 => transport as float
LogicValue LogicChannel::getParamByDpt(PT_LogicDpt iDpt, uint16_t iParamIndex)
{
    switch (iDpt)
    {
        case PT_LogicDpt::DPT_1:
        {
            LogicValue lValue = getByteParam(iParamIndex) != 0;
            return lValue;
        }
        case PT_LogicDpt::DPT_2:
        case PT_LogicDpt::DPT_3:
        case PT_LogicDpt::DPT_5:
        case PT_LogicDpt::DPT_17:
        case PT_LogicDpt::DPT_5001:
        {
            LogicValue lValue = getByteParam(iParamIndex);
            return lValue;
        }
        case PT_LogicDpt::DPT_6:
        {
            LogicValue lValue = getSByteParam(iParamIndex);
            return lValue;
        }
        case PT_LogicDpt::DPT_7:
        {
            LogicValue lValue = getWordParam(iParamIndex);
            return lValue;
        }
        case PT_LogicDpt::DPT_8:
        {
            LogicValue lValue = getSWordParam(iParamIndex);
            return lValue;
        }
        case PT_LogicDpt::DPT_232:
        {
            LogicValue lValue = getIntParam(iParamIndex);
            return lValue;
        }
        case PT_LogicDpt::DPT_9:
        case PT_LogicDpt::DPT_14:
        {
            LogicValue lValue = getFloatParam(iParamIndex);
            return lValue;
        }
        case PT_LogicDpt::DPT_12:
        {
            LogicValue lValue = getIntParam(iParamIndex);
            return lValue;
        }
        case PT_LogicDpt::DPT_13:
        {
            LogicValue lValue = getSIntParam(iParamIndex);
            return lValue;
        }
        default:
        {
            LogicValue lValue = getIntParam(iParamIndex);
            return lValue;
        }
    }
}

// on input level, we have just numeric values, so all DPT are converted to int:
// DPT1,2,5,6,7,8,17,232 => straight forward
// DPT5001 => scale down to [0..100]
// DPT9 => transport as float
LogicValue LogicChannel::getInputValue(uint8_t iIOIndex, PT_LogicDpt *eDpt)
{
    // check for timer
    if (ParamLOG_fLogic == PT_Logic::ZEITSCHALTUHR && iIOIndex == IO_Input1)
    {
        // timer value is handled as scene, of output type is scene
        if (ParamLOG_fODpt == PT_LogicDpt::DPT_17)
        {
            *eDpt = PT_LogicDpt::DPT_17;
            LogicValue lValue = (uint8_t)(pCurrentTimerValueNum > 0 ? pCurrentTimerValueNum - 1 : 0);
            return lValue;  
        } 
        else
        {
            *eDpt = PT_LogicDpt::DPT_5;
            LogicValue lValue = pCurrentTimerValueNum;
            return lValue;  
        }
    }
    else
    {
        // check for constant
        PT_InputConv lConvert = (iIOIndex == IO_Input1) ? ParamLOG_fE1Convert : ParamLOG_fE2Convert;
        uint16_t lParamIndex = (iIOIndex == IO_Input1) ? LOG_fE1Dpt : LOG_fE2Dpt;
        *eDpt = (PT_LogicDpt)getByteParam(lParamIndex);
        if (lConvert == PT_InputConv::Konstante)
        {
            // input value is a constant stored in param memory
            uint16_t lParamIndex = (iIOIndex == IO_Input1) ? LOG_fE1LowDelta : LOG_fE2LowDelta;
            LogicValue lValue = getParamByDpt(*eDpt, lParamIndex);
            return lValue;
        }
        else
        {
            return getKoValue(iIOIndex, *eDpt);
        }
    }
}

LogicValue LogicChannel::getOtherKoValue(uint16_t iKoNumber, uint16_t iDptParamIndex)
{
    GroupObject *lKo = &knx.getGroupObject(iKoNumber);
    PT_LogicDpt lDpt = (PT_LogicDpt)getByteParam(iDptParamIndex);
    return getKoValue(lKo, lDpt, false);
}

LogicValue LogicChannel::getKoValue(uint8_t iIOIndex, PT_LogicDpt iDpt)
{
    GroupObject *lKo = getKo(iIOIndex);
    return getKoValue(lKo, iDpt, iIOIndex < IO_Output);
}

LogicValue LogicChannel::getKoValue(GroupObject *iKo, PT_LogicDpt iDpt, bool iIsInput)
{
    LogicValue lValue = false;
    // based on dpt, we read the correct c type.
    switch (iDpt)
    {
        case PT_LogicDpt::DPT_2:
        {
            lValue = iKo->valueRef()[0];
            break;
        }
        case PT_LogicDpt::DPT_3:
        {
            lValue = (uint8_t)(iKo->valueRef()[0] & 0x0F);
            break;
        }
        case PT_LogicDpt::DPT_6:
        {
            lValue = (int8_t)iKo->value(Logic::getDPT(PT_LogicDpt::DPT_6));
            break;
        }
        case PT_LogicDpt::DPT_8:
        {
            lValue = (int16_t)iKo->value(Logic::getDPT(PT_LogicDpt::DPT_8));
            break;
        }
        case PT_LogicDpt::DPT_12:
        {
            lValue = (uint32_t)iKo->value(Logic::getDPT(PT_LogicDpt::DPT_12));
            break;
        }
        // case VAL_DPT_7:
        //     LogicValue lValue = lKo->valueRef()[0] + 256 * lKo->valueRef()[1];
        //     break;
        // case VAL_DPT_232:
        //     lValue =
        //         lKo->valueRef()[0] + 256 * lKo->valueRef()[1] + 65536 * lKo->valueRef()[2];
        //     break;
        case PT_LogicDpt::DPT_9:
        case PT_LogicDpt::DPT_14:
        {
            lValue = (float)iKo->value(Logic::getDPT(iDpt));
            break;
        } // case VAL_DPT_17:
        default:
        {
            lValue = (int32_t)iKo->value(Logic::getDPT(iDpt));
            break;
        }
    }
    bool lInitial = !iKo->initialized();
    // bool lInitial = iKo->commFlag() == ComFlag::Uninitialized;
    // // inputs might send their readRequests to the bus, in this case they are uninitialized, but in state Transmitting
    // if (!lInitial && !iKo->readEnable())
    //     lInitial = iKo->commFlag() == ComFlag::Transmitting;
    // if (!lInitial && iIsInput && !(pCurrentOut & BIT_OUTPUT_INITIAL))
    //     lInitial = iKo->commFlag() == ComFlag::Transmitting;
    // // this is the case when we restore a saved value and do not send it to the bus.
    // if (iKo->commFlag() == ComFlag::Transmitting && iIsInput && (pCurrentOut & BIT_OUTPUT_INITIAL))
    //     iKo->commFlag(ComFlag::Ok);
    lValue.isInitial(lInitial);
    return lValue;
}

void LogicChannel::writeConstantValue(uint16_t iParamIndex, bool iOn)
{
    PT_LogicDpt lDpt = ParamLOG_fODpt;
    switch (lDpt)
    {
        uint8_t lValueByte;
        case PT_LogicDpt::DPT_1:
            bool lValueBool;
            lValueBool = getByteParam(iParamIndex) != 0;
            knxWriteBool(IO_Output, lValueBool, iOn);
            break;
        case PT_LogicDpt::DPT_2:
        case PT_LogicDpt::DPT_3:
            lValueByte = getByteParam(iParamIndex);
            knxWriteInt(IO_Output, lValueByte, iOn);
            break;
        case PT_LogicDpt::DPT_5:
        case PT_LogicDpt::DPT_5001: // correct value is calculated by dpt handling
            lValueByte = getByteParam(iParamIndex);
            knxWriteInt(IO_Output, lValueByte, iOn);
            break;
        case PT_LogicDpt::DPT_17:
            lValueByte = getByteParam(iParamIndex) - 1;
            knxWriteInt(IO_Output, lValueByte, iOn);
            break;
        case PT_LogicDpt::DPT_6:
            int8_t lValueShort;
            lValueShort = getSByteParam(iParamIndex);
            knxWriteInt(IO_Output, lValueShort, iOn);
            break;
        case PT_LogicDpt::DPT_7:
            uint16_t lValueUWord;
            lValueUWord = getWordParam(iParamIndex);
            knxWriteInt(IO_Output, lValueUWord, iOn);
            break;
        case PT_LogicDpt::DPT_8:
            int16_t lValueSWord;
            lValueSWord = getSWordParam(iParamIndex);
            knxWriteInt(IO_Output, lValueSWord, iOn);
            break;
        case PT_LogicDpt::DPT_9:
        case PT_LogicDpt::DPT_14:
            float lValueFloat;
            lValueFloat = getFloatParam(iParamIndex);
            knxWriteFloat(IO_Output, lValueFloat, iOn);
            break;
        case PT_LogicDpt::DPT_12:
            uint32_t lValueInt;
            lValueInt = getIntParam(iParamIndex);
            knxWriteInt(IO_Output, lValueInt, iOn);
            break;
        case PT_LogicDpt::DPT_13:
            int32_t lValueSInt;
            lValueSInt = getSIntParam(iParamIndex);
            knxWriteInt(IO_Output, lValueSInt, iOn);
            break;
        case PT_LogicDpt::DPT_16:
            uint8_t *lValueStr;
            lValueStr = getStringParam(iParamIndex);
            knxWriteString(IO_Output, (char *)lValueStr);
            break;
        case PT_LogicDpt::DPT_232:
            int32_t lValueRGB;
            lValueRGB = getIntParam(iParamIndex) >> 8;
            knxWriteInt(IO_Output, lValueRGB, iOn);
            break;
        default:
            break;
    }
}

void LogicChannel::writeParameterValue(uint8_t iIOIndex, bool iOn)
{
    PT_LogicDpt lInputDpt;
    LogicValue lValue = getInputValue(iIOIndex, &lInputDpt);
    writeValue(lValue, iOn);
}

void LogicChannel::writeOtherKoValue(uint16_t iKoParamIndex, bool iIsRelative, uint16_t iDptIndex, bool iOn)
{
    int16_t lKoNumber = getSWordParam(iKoParamIndex);
    if (iIsRelative)
        lKoNumber += calcKoNumber(IO_Output);
    if (lKoNumber > 1 && lKoNumber <= MAIN_MaxKoNumber)
    {
        LogicValue lValue = getOtherKoValue(lKoNumber, iDptIndex);
        writeValue(lValue, iOn);
    }
}

void LogicChannel::writeFunctionValue(uint16_t iParamIndex, bool iOn)
{
    uint8_t lFunction = getByteParam(iParamIndex);
    PT_LogicDpt lDptE1;
    PT_LogicDpt lDptE2;
    LogicValue lE1 = getInputValue(BIT_EXT_INPUT_1, &lDptE1);
    LogicValue lE2 = getInputValue(BIT_EXT_INPUT_2, &lDptE2);
    PT_LogicDpt lDptOut = ParamLOG_fODpt;
    LogicValue lKoValue = getKoValue(IO_Output, lDptOut);
    LogicValue lValue = LogicFunction::callFunction(_channelIndex, lFunction, lDptE1, lE1, lDptE2, lE2, &lDptOut, lKoValue);
    if (isfinite((double)lValue))
        writeValue(lValue, iOn);
}

void LogicChannel::writeValue(LogicValue iValue, bool iOn)
{
    PT_LogicDpt lDpt = ParamLOG_fODpt;
    uint8_t lValueByte;
    switch (lDpt)
    {
        case PT_LogicDpt::DPT_1:
            knxWriteBool(IO_Output, (bool)iValue, iOn);
            break;
        case PT_LogicDpt::DPT_2:
            lValueByte = iValue;
            lValueByte &= 3;
            knxWriteInt(IO_Output, lValueByte, iOn);
            break;
        case PT_LogicDpt::DPT_3:
            lValueByte = iValue;
            lValueByte &= 0x0F;
            knxWriteInt(IO_Output, lValueByte, iOn);
            break;
        case PT_LogicDpt::DPT_5:
        case PT_LogicDpt::DPT_5001:
            knxWriteInt(IO_Output, (uint8_t)iValue, iOn);
            break;
        case PT_LogicDpt::DPT_6:
            knxWriteInt(IO_Output, (int8_t)iValue, iOn);
            break;
            // lValueByte = lValue;
            // // DPT5 means, that input value range is [0..100], output value range is
            // // [0..255]
            // lValueByte = (lValueByte / 100.0) * 255.0;
            // knxWrite(0, lValueByte);
            // break;
        case PT_LogicDpt::DPT_7:
            // iValue = (uint16_t)abs((int16_t)iValue);
            knxWriteInt(IO_Output, (uint16_t)iValue, iOn);
            break;
        case PT_LogicDpt::DPT_8:
            knxWriteInt(IO_Output, (int16_t)iValue, iOn);
            break;
        case PT_LogicDpt::DPT_9:
        case PT_LogicDpt::DPT_14:
            knxWriteFloat(IO_Output, (float)iValue, iOn);
            break;
        case PT_LogicDpt::DPT_16:
            knxWriteString(IO_Output, ((const char *)iValue));
            break;
        case PT_LogicDpt::DPT_17:
            lValueByte = abs((int8_t)iValue);
            lValueByte &= 0x3F;
            knxWriteInt(IO_Output, lValueByte, iOn);
            break;
        case PT_LogicDpt::DPT_12:
        case PT_LogicDpt::DPT_13:
        case PT_LogicDpt::DPT_232:
            knxWriteInt(IO_Output, iValue, iOn);
            break;
        default:
            break;
    }
}

/********************************
 * Logic functions
 *******************************/
bool LogicChannel::isInputActive(uint8_t iIOIndex)
{
    uint8_t lIsActive = ((uint8_t)((iIOIndex == IO_Input1) ? ParamLOG_fE1 : ParamLOG_fE2)) & BIT_INPUT_MASK;
    if (lIsActive == 0)
    {
        // input might be also activated by a delta input converter, means from the other input
        PT_InputConv lConverter = (iIOIndex == IO_Input2) ? ParamLOG_fE1Convert : ParamLOG_fE2Convert;
        lIsActive = (lConverter < PT_InputConv::Einzelwerte) && (((uint8_t)lConverter & 1) != 0);
    }
    return (lIsActive > 0);
}

bool LogicChannel::isInputValid(uint8_t iIOIndex)
{
    return (pValidActiveIO & iIOIndex);
}

// channel startup delay
void LogicChannel::startStartup()
{
    pOnDelay = millis();
    pCurrentPipeline |= PIP_STARTUP;
#if LOGIC_TRACE
    if (debugFilter())
        logChannel("startStartup: wait for %s", logTimeBase(LOG_fChannelDelayTime));
#endif
}

void LogicChannel::processStartup()
{
    if (delayCheck(pOnDelay, ParamLOG_fChannelDelayTimeMS))
    {
        // we waited enough, remove pipeline marker
#if LOGIC_TRACE
        if (debugFilter())
            logChannel("endedStartup: waited %i ms", millis() - pOnDelay);
#endif
        pCurrentPipeline &= ~PIP_STARTUP;
        pCurrentPipeline |= PIP_RUNNING;
        pOnDelay = 0;
    }
}

void LogicChannel::processInput(uint8_t iIOIndex)
{
    if (iIOIndex == IO_Absolute || iIOIndex == IO_Output)
        return;
    // we have now an event for an input, first we check, if this input is active
    uint8_t lActive = ((uint8_t)((iIOIndex == IO_Input1) ? ParamLOG_fE1 : ParamLOG_fE2)) & BIT_INPUT_MASK;
    if (lActive > 0)
    {
        // this input is we start convert for this input
        startConvert(iIOIndex, iIOIndex);
        // we also add that this input was used and is now valid
        pValidActiveIO |= iIOIndex;
    }
    // this input might also be used for delta conversion in the other input
    PT_InputConv lConverter = (iIOIndex == IO_Input2) ? ParamLOG_fE1Convert : ParamLOG_fE2Convert;
    if ((lConverter <= PT_InputConv::Konstante) && ((uint8_t)lConverter & 1))
    {
        // reading "the other" Input is just necessary, if this input was not activated by the user
        // otherwise this value is fetched by normal KO input processing
        // for constants this is always necessary
        if (lConverter == PT_InputConv::Konstante || lActive == 0)
        {
            // delta and constant conversion, we start convert for the other input
            startConvert(IO_Output - iIOIndex, iIOIndex);
            // we also add that this input was used and is now valid
            pValidActiveIO |= iIOIndex;
        }
    }
}

// we send an ReadRequest if reading from input 1 should be repeated
void LogicChannel::processRepeatInput1()
{
    uint32_t lRepeatTime = ParamLOG_fE1RepeatTimeMS;

    if (delayCheck(pInputProcessing.repeatInput1Delay, lRepeatTime))
    {
        knxRead(IO_Input1);
        pInputProcessing.repeatInput1Delay = millis();
        if (lRepeatTime == 0)
            pCurrentPipeline &= ~PIP_REPEAT_INPUT1;
    }
}

// we send an ReadRequest if reading from input 1 should be repeated
void LogicChannel::processRepeatInput2()
{
    uint32_t lRepeatTime = ParamLOG_fE2RepeatTimeMS;

    if (delayCheck(pInputProcessing.repeatInput2Delay, lRepeatTime))
    {
        knxRead(IO_Input2);
        pInputProcessing.repeatInput2Delay = millis();
        if (lRepeatTime == 0)
            pCurrentPipeline &= ~PIP_REPEAT_INPUT2;
    }
}

void LogicChannel::stopRepeatInput(uint8_t iIOIndex)
{
    // repeated read on an input KO is stopped in following cases:
    // 1. There is one single read on startup and this read was executed (is solved in processRepeatInputX())
    // 2. There is one single read on startup, the read was not yet executed (channel is not running) but
    //    nevertheless the telegram was received (i.E. through an other read of a running channel)
    // 3. There is a continuous read with condition "until telegram received"
    uint16_t lRepeatInputBit;
    uint32_t lRepeatTime;
    bool lJustOneTelegram;

    switch (iIOIndex)
    {
        case IO_Input1:
            lRepeatInputBit = PIP_REPEAT_INPUT1;
            lRepeatTime = ParamLOG_fE1RepeatTimeMS;
            lJustOneTelegram = ParamLOG_fE1DefaultRepeat;
            break;
        case IO_Input2:
            lRepeatInputBit = PIP_REPEAT_INPUT2;
            lRepeatTime = ParamLOG_fE2RepeatTimeMS;
            lJustOneTelegram = ParamLOG_fE2DefaultRepeat;
            break;
        default:
            return;
            break;
    }
    // if (!lJustOneTelegram || (pCurrentPipeline & PIP_RUNNING))
    //     return;
    if (pCurrentPipeline & lRepeatInputBit)
    {
        if (lRepeatTime == 0 || lJustOneTelegram)
            pCurrentPipeline &= ~lRepeatInputBit;
    }
}

void LogicChannel::startConvert(uint8_t iIOIndex, uint8_t iStopIndex)
{
    if (iIOIndex == IO_Input1 || iIOIndex == IO_Input2)
    {
        pCurrentPipeline |= (iIOIndex == IO_Input1) ? PIP_CONVERT_INPUT1 : PIP_CONVERT_INPUT2;
        stopRepeatInput(iStopIndex);
    }
}

bool LogicChannel::checkConvertValues(uint16_t iParamValues, PT_LogicDpt iDpt, int32_t iValue)
{
    bool lValueOut = false;
    uint8_t lValueSize = 1;
    uint8_t lNumValues = 1;
    uint8_t lValid = getByteParam(iParamValues + 7); // validity array

    switch (iDpt)
    {
        case PT_LogicDpt::DPT_2:
            lNumValues = 4;
            lValid = 0xFF;
            break;
        case PT_LogicDpt::DPT_3:
            lNumValues = 4;
            break;
        case PT_LogicDpt::DPT_5:
        case PT_LogicDpt::DPT_5001:
        case PT_LogicDpt::DPT_6:
            lNumValues = 7;
            break;
        case PT_LogicDpt::DPT_7:
        case PT_LogicDpt::DPT_8:
            lNumValues = 3;
            lValueSize = 2;
            break;
        case PT_LogicDpt::DPT_17:
            lNumValues = 8;
            lValid = 0xFF;
            break;
        default:
            break;
    }
    for (uint8_t lIndex = 0, lShift = 0x80; lIndex < lNumValues && !lValueOut; lIndex++, lShift >>= 1)
    {
        if (lValid & lShift)
        {
            // we check just valid values
            LogicValue lValue = (int32_t)getParamByDpt(iDpt, iParamValues + lIndex * lValueSize);
            lValueOut = (iValue == (int32_t)lValue);
        }
    }
    return lValueOut;
}

void LogicChannel::processConvertInput(uint8_t iIOIndex)
{
    uint16_t lParamLow = (iIOIndex == IO_Input1) ? LOG_fE1LowDelta : LOG_fE2LowDelta;
    PT_InputConv lConvert = (iIOIndex == IO_Input1) ? ParamLOG_fE1Convert : ParamLOG_fE2Convert;
    bool lValueOut = 0;
    // get input value
    PT_LogicDpt lDpt;
    LogicValue lValue1In = getInputValue(iIOIndex, &lDpt);
    LogicValue lValue2In = (int32_t)0;
    LogicValue lDiff = (int32_t)0;
    PT_LogicDpt lDptValue2 = PT_LogicDpt::DPT_1;
    // uint8_t lDptResult = 0;
    if ((lConvert < PT_InputConv::Einzelwerte) && ((uint8_t)lConvert & 1))
    {
        // in case of delta conversion get the other input value
        lValue2In = getInputValue(3 - iIOIndex, &lDptValue2);
    }
    else if (lConvert == PT_InputConv::Konstante)
    {
        pValidActiveIO |= iIOIndex;
    }
    uint8_t lUpperBound = 0;
    bool lDoDefault = lConvert == PT_InputConv::Trigger;
    if (!lDoDefault)
        switch (lDpt)
        {
            case PT_LogicDpt::DPT_1:
                lValueOut = lValue1In;
                #if LOGIC_TRACE
                if (debugFilter())
                {
                    logChannel("processConvertInput E%i DPT1: In=%i, Out=%i", iIOIndex, lValue1In, lValueOut);
                }
                #endif
                break;
            case PT_LogicDpt::DPT_17:
                // there might be 8 possible scenes to check
                lUpperBound = 8; // we start with 2
                lValue1In = (uint8_t)((uint8_t)lValue1In + 1);
            case PT_LogicDpt::DPT_2:
                // there might be 4 possible "Zwangsführung" values to check
                if (lUpperBound == 0)
                    lUpperBound = 4; // we start with 2
                // scenes or Zwangsführung have no intervals, but multiple single values
                for (size_t lScene = 0; lScene < lUpperBound && lValueOut == 0; lScene++)
                {
                    uint8_t lValue = getByteParam(lParamLow + lScene);
                    lValueOut = ((uint8_t)lValue1In == lValue);
                }
                break;
                #if LOGIC_TRACE
                if (debugFilter())
                {
                    if (lDpt == VAL_DPT_17)
                    {
                        logChannel("processConvertInput E%i DPT17: In=%i, Out=%i", iIOIndex, lValue1In, lValueOut);
                    }
                    else
                    {
                        logChannel("processConvertInput E%i DPT2: In=%i, Out=%i", iIOIndex, lValue1In, lValueOut);
                    }
                }
                #endif
            default:
                lDoDefault = true;
                break;
        }
    if (lDoDefault)
    {
        // for all remaining DPT we determine the input value by an converter module
        switch (lConvert)
        {
            case  PT_InputConv::Wertintervall:
                lValueOut = (lValue1In >= getParamByDpt(lDpt, lParamLow + 0)) && (lValue1In <= getParamByDpt(lDpt, lParamLow + 4));
                // lValueOut = uValueGreaterThanOrEquals(lValue1In, getParamByDpt(lDpt, lParamLow + 0), lDpt, lDpt) &&
                //             uValueLessThanOrEquals(lValue1In, getParamByDpt(lDpt, lParamLow + 4), lDpt, lDpt);
                #if LOGIC_TRACE
                if (debugFilter())
                {
                    logChannel("processConvertInput E%i Interval: In=%i, Out=%i", iIOIndex, lValue1In, lValueOut);
                }
                #endif
                break;
            case PT_InputConv::Differenzintervall:
                lDiff = lValue1In - lValue2In;
                // lDiff = uValueSubtract(lValue1In, lValue2In, lDpt, lDptValue2);
                // lDptResult = (lDpt == PT_LogicDpt::DPT_9 || lDptValue2 == PT_LogicDpt::DPT_9) ? PT_LogicDpt::DPT_9 : lDpt;
                if (lDpt != PT_LogicDpt::DPT_9 && lDpt != PT_LogicDpt::DPT_14)
                    lDpt = PT_LogicDpt::DPT_13;
                lValueOut = (lDiff >= getParamByDpt(lDpt, lParamLow + 0)) && (lDiff <= getParamByDpt(lDpt, lParamLow + 4));
                // lValueOut = uValueGreaterThanOrEquals(lDiff, getParamByDpt(lDpt, lParamLow + 0), lDptResult, lDpt) &&
                //             uValueLessThanOrEquals(lDiff, getParamByDpt(lDpt, lParamLow + 4), lDptResult, lDpt);
                #if LOGIC_TRACE
                if (debugFilter())
                {
                    logChannel("processConvertInput E%i DeltaInterval: In1=%i, In2=%i, Delta=%i, Out=%i", iIOIndex, lValue1In, lValue2In, lValue1In - lValue2In, lValueOut);
                }
                #endif
                break;
            case PT_InputConv::Hysterese:
                lValueOut = pCurrentIn & iIOIndex; // retrieve old result, will be send if current value is in Hysterese interval
                if (isInputInverted(iIOIndex))
                    lValueOut = !lValueOut;
                if (lValue1In <= getParamByDpt(lDpt, lParamLow + 0))
                    lValueOut = false;
                if (lValue1In >= getParamByDpt(lDpt, lParamLow + 4))
                    lValueOut = true;
                    // if (uValueLessThanOrEquals(lValue1In, getParamByDpt(lDpt, lParamLow + 0), lDpt, lDpt))
                    //     lValueOut = false;
                    // if (uValueGreaterThanOrEquals(lValue1In, getParamByDpt(lDpt, lParamLow + 4), lDpt, lDpt))
                    //     lValueOut = true;
                #if LOGIC_TRACE
                if (debugFilter())
                {
                    logChannel("processConvertInput E%i Hysterese: In=%i, Out=%i", iIOIndex, lValue1In, lValueOut);
                }
                #endif
                break;
            case PT_InputConv::Differenzhysterese:
                lValueOut = pCurrentIn & iIOIndex; // retrieve old result, will be send if current value is in Hysterese interval
                if (isInputInverted(iIOIndex))
                    lValueOut = !lValueOut;
                lDiff = lValue1In - lValue2In;
                // lDiff = uValueSubtract(lValue1In, lValue2In, lDpt, lDptValue2);
                // lDptResult = (lDpt == PT_LogicDpt::DPT_9 || lDptValue2 == PT_LogicDpt::DPT_9) ? PT_LogicDpt::DPT_9 : lDpt;
                if (lDpt != PT_LogicDpt::DPT_9 && lDpt != PT_LogicDpt::DPT_14)
                    lDpt = PT_LogicDpt::DPT_13;
                if (lDiff <= getParamByDpt(lDpt, lParamLow + 0))
                    lValueOut = false;
                if (lDiff >= getParamByDpt(lDpt, lParamLow + 4))
                    lValueOut = true;
                    // if (uValueLessThanOrEquals(lDiff, getParamByDpt(lDpt, lParamLow + 0), lDptResult, lDpt))
                    //     lValueOut = false;
                    // if (uValueGreaterThanOrEquals(lDiff, getParamByDpt(lDpt, lParamLow + 4), lDptResult, lDpt))
                    //     lValueOut = true;
                #if LOGIC_TRACE
                if (debugFilter())
                {
                    logChannel("processConvertInput E%i DeltaHysterese: In1=%i, In2=%i, Delta=%i, Out=%i", iIOIndex, lValue1In, lValue2In, lValue1In - lValue2In, lValueOut);
                }
                #endif
                break;
            case PT_InputConv::Einzelwerte:
                lValueOut = checkConvertValues(lParamLow, lDpt, lValue1In);
                #if LOGIC_TRACE
                if (debugFilter())
                {
                    logChannel("processConvertInput E%i SingleValues: In=%i, Out=%i", iIOIndex, lValue1In, lValueOut);
                }
                #endif
                break;
            case PT_InputConv::Konstante:
            case PT_InputConv::Trigger:
                lValueOut = true;
                #if LOGIC_TRACE
                if (debugFilter())
                {
                    logChannel("processConvertInput E%i Constant (%i): Out=%i", iIOIndex, lValue1In, lValueOut);
                }
                #endif
                break;
            default:
                // do nothing, wrong converter id
                #if LOGIC_TRACE
                if (debugFilter())
                {
                    logChannel("processConvertInput E%i: no Execution, wrong convert id", iIOIndex);
                }
                #endif
                break;
        }
    }
    // at this point we check behaviour of uninitialized inputs
    if (lValue1In.isInitial()) {
        PT_InputDefault lInputDefault = ParamLOG_fE1DefaultExt;
        if (lInputDefault > PT_InputDefault::None) lValueOut = (lInputDefault == PT_InputDefault::On);
    }
    // remove processing flag from pipeline
    pCurrentPipeline &= (iIOIndex == IO_Input1) ? ~PIP_CONVERT_INPUT1 : ~PIP_CONVERT_INPUT2;
    // start logic processing for this input
    startLogic(iIOIndex, lValueOut);
}

// This method checks if the input specified by iIOIndex is inverted.
// The BIT_INPUT_MASK value is used to determine the inversion status of the input.
bool LogicChannel::isInputInverted(uint8_t iIOIndex) {
    // timer input is never inverted
    if (ParamLOG_fLogic == PT_Logic::ZEITSCHALTUHR)
        return false;
    PT_InputEnable lInput = PT_InputEnable::Inactive;
    switch (iIOIndex) {
    case BIT_EXT_INPUT_1:
        lInput = ParamLOG_fE1;
        break;
    case BIT_EXT_INPUT_2:
        lInput = ParamLOG_fE2;
        break;
    case BIT_INT_INPUT_1:
        lInput = ParamLOG_fI1;
        break;
    case BIT_INT_INPUT_2:
        lInput = ParamLOG_fI2;
        break;
    default:
        break;
    }
    return lInput == PT_InputEnable::ActiveInverted;
}

void LogicChannel::startLogic(uint8_t iIOIndex, bool iValue)
{
    // try to catch endless loops caused by logic itself
    // in case, start was called to often per second, wie stop this channel
    if (pLoadCounter < LOAD_COUNTER_MAX)
    {
        // reset counter every second
        if (delayCheck(pLoadCounterDelay, 1000))
        {
            pLoadCounterDelay = delayTimerInit();
            pLoadCounter = 0;
        }
        pLoadCounter++;
        if (pLoadCounter > pLoadCounterMax)
        {
            pLoadCounterMax = pLoadCounter;
            pLoadChannel = _channelIndex + 1;
        }
        // invert input
        bool lValue = iValue;
        if (isInputInverted(iIOIndex)) {
            lValue = !iValue;
        }
        // set according input bit
        pCurrentIn &= ~iIOIndex;
        pCurrentIn |= iIOIndex * lValue;
        // // set the validity bit
        // pValidActiveIO |= iIOIndex;
        // set the trigger bit
        pTriggerIO |= iIOIndex;
        // finally set the pipeline bit
        pCurrentPipeline |= PIP_LOGIC_EXECUTE;
#if LOGIC_TRACE
        if (debugFilter())
        {
            logChannel("startLogic: Input %s%i; Value %i", (iIOIndex & (BIT_EXT_INPUT_1 | BIT_EXT_INPUT_2)) ? "E" : "I", (iIOIndex & (BIT_EXT_INPUT_1 | BIT_INT_INPUT_1)) ? 1 : 2, lValue);
        }
#endif
    }
}

// Processing parametrized logic
void LogicChannel::processLogic()
{
    /* Logic execution bit is set from any method which changes input values */
    uint8_t lValidInputs = pValidActiveIO & BIT_INPUT_MASK;
    uint8_t lActiveInputs = (pValidActiveIO >> 4) & BIT_INPUT_MASK;
    uint8_t lCurrentInputs = pCurrentIn & lValidInputs;
    bool lCurrentOutput = (pCurrentOut & BIT_OUTPUT_LOGIC);
    bool lInitialOutput = (pCurrentOut & BIT_OUTPUT_INITIAL);
    bool lNewOutput = false;
    bool lValidOutput = false;
#if LOGIC_TRACE
    bool lDebugValid = false;
    const char *lDebugLogic = "Invalid input";
#endif
    // first deactivate execution in pipeline
    pCurrentPipeline &= ~PIP_LOGIC_EXECUTE;

    PT_Logic lLogic = ParamLOG_fDisable ? PT_Logic::AUS : ParamLOG_fLogic;
    // we have to delete all trigger if output pipeline is not started
    if (ParamLOG_fCalculate == PT_Calculate::Invalid || lValidInputs == lActiveInputs)
    {
        // we process only if all inputs are valid or the user requested invalid evaluation
        // uint8_t lOnes = 0;
        switch (lLogic)
        {
            case PT_Logic::UND:
                // AND handles invalid inputs as 1
                // Check if all bits are set -> logical AND of all input bits
                lNewOutput = (lCurrentInputs == lActiveInputs);
                lValidOutput = true;
#if LOGIC_TRACE
                lDebugLogic = "AND";
#endif
                break;
            case PT_Logic::ODER:
                // Check if any bit is set -> logical OR of all input bits
                lNewOutput = (lCurrentInputs > 0);
                lValidOutput = true;
#if LOGIC_TRACE
                lDebugLogic = "OR";
#endif
                break;
            case PT_Logic::EXOR:
                // EXOR handles invalid inputs as non existing
                // // count valid bits in input mask
                // for (size_t lBit = 1; lBit < BIT_INPUT_MASK; lBit <<= 1)
                //     lOnes += (lCurrentInputs & lBit) > 0;
                // // Check if we have an odd number of bits -> logical EXOR of all input bits
                // lNewOutput = (lOnes % 2 == 1);
                // new faster EXOR algorithm (relevant vor future Matrix module)
                lCurrentInputs ^= lCurrentInputs >> 2;
                lCurrentInputs ^= lCurrentInputs >> 1;
                lNewOutput = (lCurrentInputs & 1) == 1;
                lValidOutput = true;
#if LOGIC_TRACE
                lDebugLogic = "EXOR";
#endif
                break;
            case PT_Logic::SCHALTER:
                // Switch cannot handle invalid inputs but is based on telegrams (trigger in this class)
                // An ON-trigger on input 1 turns OUTPUT to 1 (Set of FlipFlop)
                if ((BIT_EXT_INPUT_1 & pTriggerIO & lCurrentInputs) || (BIT_INT_INPUT_1 & pTriggerIO & lCurrentInputs))
                {
                    lNewOutput = true;
                    lValidOutput = true;
                }
                else if ((BIT_EXT_INPUT_2 & pTriggerIO & lCurrentInputs) || (BIT_INT_INPUT_2 & pTriggerIO & lCurrentInputs))
                {
                    lNewOutput = false;
                    lValidOutput = true;
                }
#if LOGIC_TRACE
                lDebugLogic = "SWITCH";
#endif
                break;
            case PT_Logic::TOR:
                // GATE works a little bit more complex
                // E1 OR I1 are the data inputs
                // E2 OR I2 are the gate inputs
                // Invalid data is handled as false
                // Invalid gate is handled as "force open/close"
                {
                    // remark: pCurrentIn & BIT_FIRST_PROCESSING == 0 means, first processing was NOT done
                    // Invalid gate is a closed gate (0), as described in app doc
                    // if the behaviour should be changed (invalid is open),
                    // just change the init (for gate and previous) to true.
                    bool lGate = false;
                    bool lPreviousGate = false;
                    // check if gate input is valid
                    if (lValidInputs & (BIT_EXT_INPUT_2 | BIT_INT_INPUT_2))
                    {
                        // get the current gate state
                        lGate = (lCurrentInputs & (BIT_EXT_INPUT_2 | BIT_INT_INPUT_2));
                        // get the previous gate state
                        lPreviousGate = pCurrentIn & BIT_PREVIOUS_GATE;
                        // set previous gate state for next roundtrip
                        pCurrentIn &= ~BIT_PREVIOUS_GATE;
                        // in case gate is closed again immediately we do not store the open state for next roundtrip...
                        bool lIsTriggeredGate = ParamLOG_fTGate;
                        if (lGate && !lIsTriggeredGate)
                            pCurrentIn |= BIT_PREVIOUS_GATE;
                        // ... and we delete the gate input
                        if (lIsTriggeredGate)
                            pCurrentIn &= ~(BIT_EXT_INPUT_2 | BIT_INT_INPUT_2);
                    }
                    uint8_t lGateState = 4 * ((pCurrentIn & BIT_INITIAL_GATE) > 0) + 2 * lPreviousGate + lGate;
                    bool lOnGateTriggerSet = false;
                    PT_GateTrigger lOnGateTrigger = PT_GateTrigger::None;
                    // delete the INITIAL_GATE marker
                    pCurrentIn &= ~BIT_INITIAL_GATE;
                    switch (lGateState)
                    {
                        case VAL_Gate_Closed_Open: // was closed and opens now
                        case VAL_Gate_Init_Open:   // was undefined and opens now
                            lOnGateTrigger = ParamLOG_fTriggerGateOpen;
                            lOnGateTriggerSet = true;
                        case VAL_Gate_Open_Close: // was open and closes now
                        case VAL_Gate_Init_Close: // was undefined and closes now
                        {
                            if (!lOnGateTriggerSet)
                                lOnGateTrigger = ParamLOG_fTriggerGateClose;
                            lValidOutput = true;
                            switch (lOnGateTrigger)
                            {
                                case PT_GateTrigger::Off:
                                    lNewOutput = false;
                                    break;
                                case PT_GateTrigger::On:
                                    lNewOutput = true;
                                    break;
                                case PT_GateTrigger::Input:
                                    lNewOutput = (lCurrentInputs & (BIT_EXT_INPUT_1 | BIT_INT_INPUT_1));
                                    break;
                                default: // same as PT_GateTrigger::None
                                    lValidOutput = false;
                                    break;
                            }
                        }
                        break;
                        case VAL_Gate_Open_Open: // was open and stays open
                            lNewOutput = (lCurrentInputs & (BIT_EXT_INPUT_1 | BIT_INT_INPUT_1));
                            lValidOutput = true;
                            break;
                        default: // same as VAL_Gate_Closed_Close
                            lValidOutput = false;
                            break;
                    }
#if LOGIC_TRACE
                    lDebugLogic = "TOR";
#endif
                }
                break;
            case PT_Logic::ZEITSCHALTUHR:
                lNewOutput = (lCurrentInputs & BIT_EXT_INPUT_2);
                lValidOutput = true;
#if LOGIC_TRACE
                lDebugLogic = "TIMER";
#endif
                break;
            default:
#if LOGIC_TRACE
                lDebugLogic = "Invalid Logic";
#endif
                break;
        }
        // now there is a new Output value and we know, if it is valid
        // lets check, if we send this value through the pipeline
        // and if not, we have to delete all trigger
        if (lValidOutput)
        {
            uint8_t lTrigger = ParamLOG_fTrigger;
            uint8_t lHandleFirstProcessing = (lTrigger & 0x30);
            lTrigger &= BIT_INPUT_MASK;
            if (lHandleFirstProcessing == 0)
                pCurrentIn |= BIT_FIRST_PROCESSING;
            if ((lTrigger == 0 && (lNewOutput != lCurrentOutput || lInitialOutput)) ||    /* Just Changes  */
                (lTrigger & pTriggerIO) > 0 ||                                            /* each telegram on specific input */
                (lHandleFirstProcessing > 0 && (pCurrentIn & BIT_FIRST_PROCESSING) == 0)) /* first processing */
            {
                // set the output value (first delete BIT_OUTPUT and then set the value
                // of lNewOutput)
                pCurrentOut = (pCurrentOut & ~BIT_OUTPUT_LOGIC) | (lNewOutput * BIT_OUTPUT_LOGIC);
                // in case that first processing should be skipped, this happens here
                if (pCurrentIn & BIT_FIRST_PROCESSING || lHandleFirstProcessing == BIT_FIRST_PROCESSING)
                {
#if LOGIC_TRACE
                    lDebugValid = true;
                    if (debugFilter())
                    {
                        logChannel("endedLogic: Logic %s, Value %i", lDebugLogic, lNewOutput);
                    }
#endif
                    // now we start stairlight processing
                    startStairlight(lNewOutput);
                }
                else
                {
                    // if first telegram is suppressed, we nevertheless
                    // remove the initial marker.
                    pCurrentOut &= ~BIT_OUTPUT_INITIAL;
                }
                pCurrentIn |= BIT_FIRST_PROCESSING; // first processing was done
            }
#if LOGIC_TRACE
            else
            {
                lDebugValid = true;
                if (debugFilter())
                {
                    if (lTrigger == 0 && lNewOutput == lCurrentOutput)
                    {
                        logChannel("endedLogic: No execution, Logic %s, Value %i (Value not changed)", lDebugLogic, lNewOutput);
                    }
                    else if ((lTrigger & pTriggerIO) == 0)
                    {
                        logChannel("endedLogic: No execution, Logic %s, Value %i (Input was not a trigger)", lDebugLogic, lNewOutput);
                    }
                    else if (lHandleFirstProcessing > 0 && (pCurrentIn & BIT_FIRST_PROCESSING) > 0)
                    {
                        logChannel("endedLogic: No execution, Logic %s, Value %i (Skipped first processing)", lDebugLogic, lNewOutput);
                    }
                }
            }
#endif
        }
    } // if we have no valid inputs, we do not execute the logic
    else if (lLogic == PT_Logic::TOR)
    {
        // special case for a GATE which reacts only on both inputs valid
        // we Open/Close the gate
        if (lValidInputs & (BIT_EXT_INPUT_2 | BIT_INT_INPUT_2))
        {
            // mark gate as used
            pCurrentIn &= ~BIT_INITIAL_GATE;
            pCurrentIn &= ~BIT_PREVIOUS_GATE; // gate is closed
            // get the current gate state
            bool lGate = (lCurrentInputs & (BIT_EXT_INPUT_2 | BIT_INT_INPUT_2));
            // in case gate is closed again immediately we do not store the open state for next roundtrip...
            bool lIsTriggeredGate = ParamLOG_fTGate;
            if (lGate && !lIsTriggeredGate)
                pCurrentIn |= BIT_PREVIOUS_GATE;
            // ... and we delete the gate input
            if (lIsTriggeredGate)
                pCurrentIn &= ~(BIT_EXT_INPUT_2 | BIT_INT_INPUT_2);
        }
    }
    
#if LOGIC_TRACE
    if (!lDebugValid && debugFilter())
    {
        logChannel("endedLogic: No execution, Logic %s", lDebugLogic);
    }
#endif
    pCurrentIODebug = (pCurrentIn & BIT_INPUT_MASK) | ((pCurrentOut & BIT_OUTPUT_LOGIC) ? BIT_OUTPUT_DEBUG : 0);
    // reset trigger as soon as this logic is executed
    pTriggerIO = 0;
}

void LogicChannel::startStairlight(bool iOutput)
{
    if (ParamLOG_fOStair)
    {
        if (iOutput)
        {
            // if stairlight is not running yet, we switch first the output to on
            if ((pCurrentPipeline & PIP_STAIRLIGHT) == 0)
                startOnDelay();
            // stairlight should also be switched on
            bool lRetrigger = ParamLOG_fORetrigger;
            if ((pCurrentPipeline & PIP_STAIRLIGHT) == 0 || lRetrigger)
            {
                // stairlight is not running or may be re-triggered
                // we init the stairlight timer
#if LOGIC_TRACE
                if (debugFilter())
                    logChannel(lRetrigger ? "retriggerStairlight: %s" : "startStairlight: %s", logTimeBase(LOG_fOStairtimeTime));
#endif
                pStairlightDelay = delayTimerInit();
                pCurrentPipeline |= PIP_STAIRLIGHT;
                startBlink();
            }
        }
        else
        {
            // if stairlight is not running yet, we switch the output to off
            if ((pCurrentPipeline & PIP_STAIRLIGHT) == 0)
                startOffDelay();
            // stairlight should be switched off
            bool lOff = ParamLOG_fOStairOff;
            if (lOff)
            {
                // stairlight might be switched off,
                // we set the timer to 0
                pStairlightDelay = 0;
#if LOGIC_TRACE
                if (debugFilter())
                    logChannel("turnOffStairlight: %s", logTimeBase(LOG_fOStairtimeTime));
#endif
            }
        }
    }
    else if (iOutput)
    {
        // an output without stairlight is forwarded to switch on processing
        startOnDelay();
    }
    else
    {
        startOffDelay();
    }
}

void LogicChannel::processStairlight()
{
    if (pStairlightDelay == 0 || delayCheck(pStairlightDelay, ParamLOG_fOStairtimeTimeMS))
    {
#if LOGIC_TRACE
        if (debugFilter())
        {
            if (pCurrentPipeline & PIP_BLINK)
                logChannel("endedBlink");
            logChannel("endedStairlight: %s", logTimeBase(LOG_fOStairtimeTime));
        }
#endif
        // stairlight time is over, we switch off, also potential blinking
        pCurrentPipeline &= ~(PIP_STAIRLIGHT | PIP_BLINK);
        // we start switchOffProcessing
        startOffDelay();
    }
}

void LogicChannel::startBlink()
{
    uint32_t lBlinkTime = ParamLOG_fOBlinkTimeMS;
    if (lBlinkTime > 0)
    {
#if LOGIC_TRACE
        if (debugFilter())
            logChannel("startBlink: BlinkTime %8.1f s", lBlinkTime / 10.0);
#endif
        pBlinkDelay = millis();
        pCurrentPipeline |= PIP_BLINK;
        pCurrentOut |= BIT_OUTPUT_BLINK;
    }
}

void LogicChannel::processBlink()
{
    uint32_t lBlinkTime = ParamLOG_fOBlinkTimeMS;
    if (delayCheck(pBlinkDelay, lBlinkTime))
    {
        bool lOn = (pCurrentOut & BIT_OUTPUT_BLINK);
        if (!lOn)
        {
#if LOGIC_TRACE
            if (debugFilter())
                logChannel("processBlink: On");
#endif
            pCurrentOut |= BIT_OUTPUT_BLINK;
            startOnDelay();
        }
        else
        {
#if LOGIC_TRACE
            if (debugFilter())
                logChannel("processBlink: Off");
#endif
            pCurrentOut &= ~BIT_OUTPUT_BLINK;
            startOffDelay();
        }
        pBlinkDelay = millis();
    }
}

// delays the on signal by defined duration
void LogicChannel::startOnDelay()
{
    // if on delay is already running, there are options:
    //    1. second on does nothing, the rest of delay time passes
    //    2. second on restarts delay time
    //    3. second on switches immediately on
    //    4. an off stops on delay
    PT_OnOffRepeat lOnDelayRepeat = ParamLOG_fODelayOnRepeat;
    if ((pCurrentPipeline & PIP_ON_DELAY) == 0)
    {
        // on delay is not running, we start it
        pOnDelay = ParamLOG_fODelay ? delayTimerInit() : 0;
        pCurrentPipeline |= PIP_ON_DELAY;
#if LOGIC_TRACE
        if (debugFilter())
            logChannel("startOnDelay: Time %s", logTimeBase(LOG_fODelayOnTime));
#endif
    }
    else
    {
        // we have a new on value, we look how to process in case of repetition
        switch (lOnDelayRepeat)
        {
            case PT_OnOffRepeat::Sofort_schalten_ohne_Verzoegerung:
                // end pipeline and switch immediately
                // cData->currentPipeline &= ~PIP_ON_DELAY;
                // StartOnOffRepeat(cData, iChannel, true);
                pOnDelay = 0;
#if LOGIC_TRACE
                if (debugFilter())
                    logChannel("startOnDelay: Second ON, turn on immediately");
#endif
                break;
            case PT_OnOffRepeat::Verzoegerung_wird_verlaengert:
                pOnDelay = delayTimerInit();
#if LOGIC_TRACE
                if (debugFilter())
                    logChannel("startOnDelay: Second ON, extend delay by %s", logTimeBase(LOG_fODelayOnTime));
#endif
                break;
            default:
#if LOGIC_TRACE
                if (debugFilter())
                    logChannel("startOnDelay: Second ON, simply continue, remaining %li ms", millis() - pOnDelay);
#endif
                break;
        }
    }
    PT_OnOffReset lOffDelayReset = ParamLOG_fODelayOffReset;
    // if requested, this on stops an off delay
    if ((lOffDelayReset == PT_OnOffReset::Verzoegerung_beenden_ohne_zu_schalten) && (pCurrentPipeline & PIP_OFF_DELAY) > 0)
    {
#if LOGIC_TRACE
        if (debugFilter())
            logChannel("endedOffDelay: ON during OffDelay");
#endif
        pCurrentPipeline &= ~PIP_OFF_DELAY;
        // there might be an additional option necessary:
        // - an additional ON stops processing
        // currently we do this by default
        // pCurrentPipeline &= ~PIP_ON_DELAY;
    }
}

void LogicChannel::processOnDelay()
{
    uint32_t lOnDelay = ParamLOG_fODelayOnTimeMS;
    if (pOnDelay == 0 || delayCheck(pOnDelay, lOnDelay))
    {
#if LOGIC_TRACE
        if (debugFilter())
            logChannel("endedOnDelay: Normal delay time %s", logTimeBase(LOG_fODelayOnTime));
#endif
        // delay time is over, we turn off pipeline
        pCurrentPipeline &= ~PIP_ON_DELAY;
        // we start repeatOnProcessing
        startOutputFilter(true);
    }
}

// delays the off signal by defined duration
void LogicChannel::startOffDelay()
{
    // if off delay is already running, there are options:
    //    1. second off switches immediately off
    //    2. second off restarts delay time
    //    3. an on stops off delay
    PT_OnOffRepeat lOffDelayRepeat = ParamLOG_fODelayOffRepeat;
    if ((pCurrentPipeline & PIP_OFF_DELAY) == 0)
    {
        pOffDelay = ParamLOG_fODelay ? delayTimerInit() : 0;
        pCurrentPipeline |= PIP_OFF_DELAY;
#if LOGIC_TRACE
        if (debugFilter())
            logChannel("startOffDelay: Time %s", logTimeBase(LOG_fODelayOffTime));
#endif
    }
    else
    {
        // we have a new off value, we look how to process in case of repetition
        switch (lOffDelayRepeat)
        {
            case PT_OnOffRepeat::Sofort_schalten_ohne_Verzoegerung:
                // end pipeline and switch immediately
                // cData->currentPipeline &= ~PIP_OFF_DELAY;
                // StartOnOffRepeat(cData, iChannel, false);
                pOffDelay = 0;
#if LOGIC_TRACE
                if (debugFilter())
                    logChannel("startOffDelay: Second OFF, turn off immediately");
#endif
                break;
            case PT_OnOffRepeat::Verzoegerung_wird_verlaengert:
                pOffDelay = delayTimerInit();
#if LOGIC_TRACE
                if (debugFilter())
                    logChannel("startOffDelay: Second OFF, extend delay by %s", logTimeBase(LOG_fODelayOffTime));
#endif
                break;
            default:
#if LOGIC_TRACE
                if (debugFilter())
                    logChannel("startOffDelay: Second OFF, simply continue, remaining %li ms", millis() - pOffDelay);
#endif
                break;
        }
    }
    PT_OnOffReset lOnDelayReset = ParamLOG_fODelayOnReset;
    // if requested, this off stops an on delay
    if ((lOnDelayReset == PT_OnOffReset::Verzoegerung_beenden_ohne_zu_schalten) && (pCurrentPipeline & PIP_ON_DELAY) > 0)
    {
#if LOGIC_TRACE
        if (debugFilter())
            logChannel("endedOnDelay: OFF during OnDelay");
#endif
        pCurrentPipeline &= ~PIP_ON_DELAY;
        // there might be an additional option necessary:
        // - an additional OFF stops processing
        // currently we do this by default
        // pCurrentPipeline &= ~PIP_OFF_DELAY;
    }
}

void LogicChannel::processOffDelay()
{
    uint32_t lOffDelay = ParamLOG_fODelayOffTimeMS;
    if (pOffDelay == 0 || delayCheck(pOffDelay, lOffDelay))
    {
#if LOGIC_TRACE
        if (debugFilter())
            logChannel("endedOffDelay: Normal delay time %s", logTimeBase(LOG_fODelayOffTime));
#endif
        // delay time is over, we turn off pipeline
        pCurrentPipeline &= ~PIP_OFF_DELAY;
        // we start repeatOffProcessing
        startOutputFilter(false);
    }
}

// Output filter prevents repetition of 0 or 1 values
void LogicChannel::startOutputFilter(bool iOutput)
{
    PT_OutputFilter lAllow = ParamLOG_fOOutputFilter;
    bool lLastOutput = (pCurrentOut & BIT_OUTPUT_PREVIOUS);
    bool lInitialOutput = (pCurrentOut & BIT_OUTPUT_INITIAL);
    bool lContinue = false;
    switch (lAllow)
    {
        case PT_OutputFilter::Alle_Wiederholungen_durchlassen:
            lContinue = true;
            break;
        case PT_OutputFilter::Nur_EIN_Wiederholungen_durchlassen:
            lContinue = (iOutput || (iOutput != lLastOutput) || lInitialOutput);
            break;
        case PT_OutputFilter::Nur_AUS_Wiederholungen_durchlassen:
            lContinue = (!iOutput || (iOutput != lLastOutput) || lInitialOutput);
            break;
        default: // keine Wiederholung durchlassen
            lContinue = ((iOutput != lLastOutput) || lInitialOutput);
            break;
    }
    if (lContinue)
    {
        pCurrentPipeline &= ~(PIP_OUTPUT_FILTER_OFF | PIP_OUTPUT_FILTER_ON);
        pCurrentPipeline |= iOutput ? PIP_OUTPUT_FILTER_ON : PIP_OUTPUT_FILTER_OFF;
        // pCurrentOut &= ~(BIT_OUTPUT_PREVIOUS | BIT_OUTPUT_INITIAL); // output is not initial anymore
        // if (iOutput)
        //     pCurrentOut |= BIT_OUTPUT_PREVIOUS;
    }
}
void LogicChannel::processOutputFilter()
{
    if (pCurrentPipeline & PIP_OUTPUT_FILTER_ON)
        startOnOffRepeat(true);
    else if (pCurrentPipeline & PIP_OUTPUT_FILTER_OFF)
        startOnOffRepeat(false);
    pCurrentPipeline &= ~(PIP_OUTPUT_FILTER_OFF | PIP_OUTPUT_FILTER_ON);
}

// starts On-Off-Repeat
void LogicChannel::startOnOffRepeat(bool iOutput)
{
    
    // with repeat, we first process the output and then we repeat the signal
    // if repeat is already active, we reset the cycle
    if (iOutput)
    {
        // turn off the  off-repeat
        pCurrentPipeline &= ~PIP_OFF_REPEAT;
        if (ParamLOG_fORepeat && ParamLOG_fORepeatOnTimeMS > 0)
        {
            pRepeatOnOffDelay = millis();
            pCurrentPipeline |= PIP_ON_REPEAT;
#if LOGIC_TRACE
            if (debugFilter())
                logChannel("startOnRepeat: Every %s", logTimeBase(LOG_fORepeatOnTime));
#endif
        }
    }
    else
    {
        // turn of the on-repeat
        pCurrentPipeline &= ~PIP_ON_REPEAT;
        if (ParamLOG_fORepeat && ParamLOG_fORepeatOffTimeMS > 0)
        {
            pRepeatOnOffDelay = millis();
            pCurrentPipeline |= PIP_OFF_REPEAT;
#if LOGIC_TRACE
            if (debugFilter())
                logChannel("startOffRepeat: Every %s", logTimeBase(LOG_fORepeatOffTime));
#endif
        }
    }
    // ensure, that the current trigger is forwarded through the pipeline
    processLock(iOutput);
}

void LogicChannel::processOnOffRepeat()
{
    uint32_t lRepeat = 0;
    bool lValue;

    // we can handle On/Off repeat in one method, because they are alternative and never
    // set both in parallel
    if (pCurrentPipeline & PIP_ON_REPEAT)
    {
        lRepeat = ParamLOG_fORepeatOnTimeMS;
        lValue = true;
    }
    if (pCurrentPipeline & PIP_OFF_REPEAT)
    {
        lRepeat = ParamLOG_fORepeatOffTimeMS;
        lValue = false;
    }

    if (delayCheck(pRepeatOnOffDelay, lRepeat))
    {
#if LOGIC_TRACE
        if (debugFilter())
        {
            if (lValue)
                logChannel("processOnRepeat: After %s", logTimeBase(LOG_fORepeatOnTime));
            else
                logChannel("processOffRepeat: After %s", logTimeBase(LOG_fORepeatOffTime));
        }
#endif
        // delay time is over, we repeat the output
        processLock(lValue);
        // and we restart repeat counter
        pRepeatOnOffDelay = millis();
    }
}

void LogicChannel::lockResetQueue(bool iLock, bool iOutput)
{
    bool lResetQueue = (iLock && ParamLOG_fOLockResetQueue == PT_LockResetQueue::ResetAfterLock) || (!iLock && ParamLOG_fOLockResetQueue == PT_LockResetQueue::ResetAfterUnlock);
    if (lResetQueue)
    {
        // set logic output to the same value als last ko output
        saveOutput(iOutput);
        if (iOutput)
            pCurrentOut |= BIT_OUTPUT_LOGIC;
        else
            pCurrentOut &= ~BIT_OUTPUT_LOGIC;
        // reset all pipeline timers and pipeline processing
        pCurrentPipeline &= ~(PIP_STAIRLIGHT | PIP_BLINK | PIP_ON_DELAY | PIP_OFF_DELAY | PIP_ON_REPEAT | PIP_OFF_REPEAT);
        pStairlightDelay = 0;
        pBlinkDelay = 0;
        pOnDelay = 0;
        pOffDelay = 0;
        pRepeatOnOffDelay = 0;
    }
}

bool LogicChannel::processLockTrigger(PT_LockTrigger iTrigger)
{
    bool lOutput = false;
    switch (iTrigger)
    {
    case PT_LockTrigger::On:
        lOutput = true;
        break;
    case PT_LockTrigger::Off:
        lOutput = false;
        break;
    default:
        lOutput = pCurrentOut & BIT_OUTPUT_PREVIOUS;
        break;
    }
    if (iTrigger > PT_LockTrigger::None)
        processOutput(lOutput);
    return lOutput;
};


void LogicChannel::startLock(bool iLock)
{
    bool lOutput = false;
    if (iLock)
    {
        if ((pCurrentPipeline & PIP_LOCK_ACTIVE) == 0)
        {
            pCurrentPipeline |= PIP_LOCK_ACTIVE;
            lOutput = processLockTrigger(ParamLOG_fOLockTriggerLock);
            lockResetQueue(iLock, lOutput);
        }
    }
    else
    {
        if (pCurrentPipeline & PIP_LOCK_ACTIVE)
        {
            pCurrentPipeline &= ~PIP_LOCK_ACTIVE;
            lOutput = processLockTrigger(ParamLOG_fOLockTriggerUnlock);
            lockResetQueue(iLock, lOutput);
        }
    }
}

void LogicChannel::processLock(bool iOutput)
{
    // save current output value
    saveOutput(iOutput);
    if ((pCurrentPipeline & PIP_LOCK_ACTIVE) == 0)
    {
        // if lock is not active, we process output as normal
        processOutput(iOutput);
    }
}

// we trigger according internal input with led state value
void LogicChannel::processInternalInput(uint8_t iIOIndex, bool iValue)
{
    uint16_t lParamIndex = (iIOIndex == BIT_INT_INPUT_1) ? LOG_fI1 : LOG_fI2;
    bool lAsTrigger = getByteParam(lParamIndex) & LOG_fI1AsTriggerMask;
    bool lValue = lAsTrigger ? true : iValue;
    startLogic(iIOIndex, lValue);
    // we also add that this input was used and is now valid
    pValidActiveIO |= iIOIndex;   
}

// we trigger all associated internal inputs with the new value
void LogicChannel::processInternalInputs(uint8_t iChannelIndex, bool iValue)
{
    // Internal input 1
    PT_InputEnable lInput1 = ParamLOG_fI1;
    if (lInput1 > PT_InputEnable::Inactive)
    {
        int8_t lFunction1 = ParamLOG_fI1Function;
        if (ParamLOG_fI1Kind == PT_KORelInput::Relative)
            lFunction1 += _channelIndex + 1;
        if (lFunction1 == (iChannelIndex + 1))
        {
#if LOGIC_TRACE
            if (debugFilter())
                logChannel("processInternalInputs: Input I1, Value %i", iValue);
#endif
            processInternalInput(BIT_INT_INPUT_1, iValue);
        }
    }
    // Internal Input 2
    PT_InputEnable lInput2 = ParamLOG_fI2;
    if (lInput2 > PT_InputEnable::Inactive)
    {
        int8_t lFunction2 = ParamLOG_fI2Function;
        if (ParamLOG_fI2Kind == PT_KORelInput::Relative)
            lFunction2 += _channelIndex + 1;
        if (lFunction2 == (iChannelIndex + 1))
        {
#if LOGIC_TRACE
            if (debugFilter())
                logChannel("processInternalInputs: Input I2, Value %i", iValue);
#endif
            processInternalInput(BIT_INT_INPUT_2, iValue);
        }
    }
    // Internal lock input
    PT_InputEnable lLockEnabled = ParamLOG_fOLockEnabled;
    if (lLockEnabled > PT_InputEnable::Inactive)
    {
        int8_t lLockFunction = ParamLOG_fOLockFunction;
        if (ParamLOG_fOLockKind == PT_KORelInput::Relative)
            lLockFunction += _channelIndex + 1;
        if (lLockFunction == (iChannelIndex + 1) && lLockFunction != _channelIndex + 1)
        {
            startLock(lLockEnabled == PT_InputEnable::ActiveNormal ? iValue : !iValue);
        }
    }
}

bool LogicChannel::processCommand(const std::string iCmd, bool iDebugKo)
{
    bool lResult = false;
    if (iCmd.substr(0, 8) != "logic ch" || iCmd.length() < 9)
        return lResult;

    if (iCmd.length() == 10)
        if (pLoadCounter >= LOAD_COUNTER_MAX)
        {
            logInfoP("This channel is disabled due to call limit");
            if (iDebugKo)
                openknx.console.writeDiagnoseKo("Dis call: yes");
            lResult = true;
        }
        else if (ParamLOG_fDisable)
        {
            logInfoP("This channel is disabled with test setting");
            if (iDebugKo)
                openknx.console.writeDiagnoseKo("Dis test: yes");
            lResult = true;
        }
        else
        {
            char v[5];
            // here we find the last IO state
            uint8_t lValidInput = pValidActiveIO & BIT_INPUT_MASK;
            uint8_t lCurrentIO = pCurrentIODebug & 0x1F;
            // input values
            for (uint8_t i = 0; i < 4; i++)
            {
                if (lValidInput & 1)
                {
                    // input is valid, we present its value
                    v[i] = (lCurrentIO & 1) ? '1' : '0';
                }
                else
                {
                    // invalid input
                    v[i] = 'x';
                }
                lValidInput >>= 1;
                lCurrentIO >>= 1;
            }
            // output value
            if ((pCurrentPipeline & PIP_RUNNING) && (pCurrentIn & BIT_FIRST_PROCESSING))
                v[4] = (lCurrentIO & 1) ? '1' : '0';
            else
                v[4] = 'x';
            // list state of logic of last execution
            logInfoP("Inputs: A%c B%c C%c D%c, Output: Q%c", v[0], v[1], v[2], v[3], v[4]);
            if (iDebugKo)
                openknx.console.writeDiagnoseKo("A%c B%c C%c D%c Q%c", v[0], v[1], v[2], v[3], v[4]);
            lResult = true;
        }
    else if (iCmd.length() > 11 && iCmd.substr(11, 1) == "l")
    {
        logInfoP("This channel is %sdisabled due to call limit", (pLoadCounter < LOAD_COUNTER_MAX) ? "not " : "");
        logInfoP("This channel is %sdisabled with test setting", (ParamLOG_fDisable) ? "" : "not ");
        if (iDebugKo)
        {
            openknx.console.writeDiagnoseKo("Dis call: %s", (pLoadCounter < LOAD_COUNTER_MAX) ? "no" : "yes");
            openknx.console.writeDiagnoseKo("");
            openknx.console.writeDiagnoseKo("Dis test: %s", (ParamLOG_fDisable) ? "yes" : "no");
        }
        lResult = true;
    }
    else if (iCmd.length() > 11 && iCmd.substr(11, 1) == "r")
    {
        pLoadCounter = 0;
        openknxLogic.initLoadCounter(false);
        logInfoP("Current counter was reset");
        if (iDebugKo)
            openknx.console.writeDiagnoseKo("Reset current");
        lResult = true;
    }

    return lResult;
}

// save output value
void LogicChannel::saveOutput(bool iValue)
{
    // logDebugP("Save output value %i", iValue);

    pCurrentOut &= ~(BIT_OUTPUT_PREVIOUS | BIT_OUTPUT_INITIAL); // output is not initial anymore
    if (iValue)
        pCurrentOut |= BIT_OUTPUT_PREVIOUS;
}    

// process the output itself
void LogicChannel::processOutput(bool iValue)
{
    bool lInternalInputs = ((iValue && ParamLOG_fOInternalOn) || (!iValue && ParamLOG_fOInternalOff));
    if (lInternalInputs)
        openknxLogic.processAllInternalInputs(this, iValue);
#if LOGIC_TRACE
    if (debugFilter())
    {
        logChannel("processOutput: Value %i", iValue);
    }
#endif
    if (iValue)
    {
        PT_OutputSend lOn = ParamLOG_fOOnAll;
        switch (lOn)
        {
            case PT_OutputSend::Constant:
                writeConstantValue(LOG_fOOnDpt1, iValue);
                break;
            case PT_OutputSend::ValueInput1:
                writeParameterValue(IO_Input1, iValue);
                break;
            case PT_OutputSend::ValueInput2:
                writeParameterValue(IO_Input2, iValue);
                break;
            case PT_OutputSend::OtherKo:
                writeOtherKoValue(LOG_fOOnKONumber, ParamLOG_fOOnKOKind == PT_KORelInput::Relative, LOG_fOOnKODpt, iValue);
                break;
            case PT_OutputSend::Function:
                writeFunctionValue(LOG_fOOnFunction, iValue);
                break;
            case PT_OutputSend::ReadRequest:
                knxRead(IO_Output);
                break;
            case PT_OutputSend::RestartDevice:
                knxResetDevice(LOG_fOOnDpt1);
                break;
            case PT_OutputSend::StatusLed:
                setStatusLed(LOG_fOOnDpt1);
                break;
            default:
                // there is no output parametrized
                break;
        }
    }
    else
    {
        PT_OutputSend lOff = ParamLOG_fOOffAll;
        switch (lOff)
        {
            case PT_OutputSend::Constant:
                writeConstantValue(LOG_fOOffDpt1, iValue);
                break;
            case PT_OutputSend::ValueInput1:
                writeParameterValue(IO_Input1, iValue);
                break;
            case PT_OutputSend::ValueInput2:
                writeParameterValue(IO_Input2, iValue);
                break;
            case PT_OutputSend::OtherKo:
                writeOtherKoValue(LOG_fOOffKONumber, ParamLOG_fOOffKOKind == PT_KORelInput::Relative, LOG_fOOffKODpt, iValue);
                break;
            case PT_OutputSend::Function:
                writeFunctionValue(LOG_fOOffFunction, iValue);
                break;
            case PT_OutputSend::ReadRequest:
                knxRead(IO_Output);
                break;
            case PT_OutputSend::RestartDevice:
                knxResetDevice(LOG_fOOffDpt1);
                break;
            case PT_OutputSend::StatusLed:
                setStatusLed(LOG_fOOffDpt1);
                break;
            default:
                // there is no output parametrized
                break;
        }
    }
}

bool LogicChannel::checkDpt(uint8_t iIOIndex, PT_LogicDpt iDpt)
{
    PT_LogicDpt lDpt;
    switch (iIOIndex)
    {
        case IO_Input1:
            lDpt = ParamLOG_fE1Dpt;
            break;
        case IO_Input2:
            lDpt = ParamLOG_fE2Dpt;
            break;
        case IO_Output:
            lDpt = ParamLOG_fODpt;
            break;
        default:
            return false;
    }
    return lDpt == iDpt;
}

bool LogicChannel::readOneInputFromFlash(uint8_t iIOIndex)
{
    // bool lResult = false;
    // const uint8_t *lFlashBuffer = sLogic->getFlash();
    // // first check, if Flash contains valid values
    // if (lFlashBuffer != nullptr)
    //     lResult = true;
    // // Now check, if the DPT for requested KO is valid
    // // DPT might have changed due to new programming after last save
    // uint16_t lAddress = USERDATA_DPT_OFFSET + channelIndex() * 2 + iIOIndex - 1;
    // if (lResult)
    //     lResult = checkDpt(iIOIndex, lFlashBuffer[lAddress]);
    // // if the dpt is ok, we get the ko value
    // if (lResult)
    // {
    //     lAddress = USERDATA_KO_OFFSET + channelIndex() * 8 + (iIOIndex - 1) * 4;
    //     GroupObject *lKo = getKo(iIOIndex);
    //     for (uint8_t lIndex = 0; lIndex < lKo->valueSize(); lIndex++)
    //         lKo->valueRef()[lIndex] = lFlashBuffer[lAddress + lIndex];
    //     // lKo->commFlag(ComFlag::Ok);
    //     lKo->objectWritten(); // we set the restored KO as valid for read (if L-Flat is set) and as sending (if Ü-Flag is set)
    // }
    // return lResult;
    return false;
}

void LogicChannel::restore()
{
    restore(IO_Input1);
    restore(IO_Input2);
}

void LogicChannel::restoreEmpty()
{
    // read from flash (stream) and ignore values
    openknx.flash.read(10);
}

void LogicChannel::restore(uint8_t iIOIndex)
{
    PT_LogicDpt lDpt = (PT_LogicDpt)openknx.flash.readByte();
    uint8_t *lValue = openknx.flash.read(4);

    bool lParInputEeprom = iIOIndex == IO_Input1 ? LOG_fE1DefaultEEPROM : LOG_fE2DefaultEEPROM;
    if (lParInputEeprom)
    {
        if (!checkDpt(iIOIndex, lDpt))
            return;

        logInfoP("      Input%i:  DPT: %s  DATA: %02X %02X %02X %02X", iIOIndex, Logic::toString(lDpt), lValue[0], lValue[1], lValue[2], lValue[3]);

        GroupObject *lKo = getKo(iIOIndex);
        lKo->recalculateDataLength(Logic::getDPT(lDpt));
        for (uint8_t lIndex = 0; lIndex < lKo->valueSize(); lIndex++)
            lKo->valueRef()[lIndex] = lValue[lIndex];
        lKo->commFlag(Ok);
        if (lDpt == PT_LogicDpt::DPT_9 || lDpt == PT_LogicDpt::DPT_14)
            logDebugP("       Restored Input%i: Value: %f", iIOIndex, (float)lKo->value(Logic::getDPT(lDpt)));
        else
            logDebugP("       Restored Input%i: Value: %i", iIOIndex, (int32_t)lKo->value(Logic::getDPT(lDpt)));
    }
}

void LogicChannel::saveEmpty()
{
    // Input 1
    openknx.flash.writeByte(0xFF); // empty DPT
    openknx.flash.writeInt(0x0); // 4 bytes
    // Input 2
    openknx.flash.writeByte(0xFF); // empty DPT
    openknx.flash.writeInt(0x0); // 4 bytes
}

void LogicChannel::save()
{
    uint8_t lValue[4];
    PT_LogicDpt lDpt = (PT_LogicDpt)saveKoDpt(IO_Input1);
    saveKoValue(IO_Input1, lValue);

    if ((uint8_t)lDpt < 0xFF)
        logInfoP("      Input1:  DPT: %s  DATA: %02X %02X %02X %02X", Logic::toString(lDpt), lValue[0], lValue[1], lValue[2], lValue[3]);

    lDpt = (PT_LogicDpt)saveKoDpt(IO_Input2);
    saveKoValue(IO_Input2, lValue);

    if ((uint8_t)lDpt < 0xFF)
        logInfoP("      Input2:  DPT: %s  DATA: %02X %02X %02X %02X", Logic::toString(lDpt), lValue[0], lValue[1], lValue[2], lValue[3]);
}

uint8_t LogicChannel::saveKoDpt(uint8_t iIOIndex)
{
    uint8_t lDpt = 0xFF;
    if (isInputActive(iIOIndex) && isInputValid(iIOIndex))
    {
        // now get input default value
        bool lParInputEeprom = iIOIndex == IO_Input1 ? LOG_fE1DefaultEEPROM : LOG_fE2DefaultEEPROM;
        if (lParInputEeprom)
        {
            // if the default is Flash, we get correct dpt
            lDpt = (uint8_t)(iIOIndex == IO_Input1 ? ParamLOG_fE1Dpt : ParamLOG_fE2Dpt);
        }
    }

    // logInfoP("%02X ", lDpt);
    openknx.flash.writeByte(lDpt);
    return lDpt;
}

void LogicChannel::saveKoValue(uint8_t iIOIndex, uint8_t *eValue)
{
    GroupObject *lKo = getKo(iIOIndex);
    eValue[0] = 0;
    eValue[1] = 0;
    eValue[2] = 0;
    eValue[3] = 0;
    if (lKo->valueSize() > 4)
    {
        openknx.flash.writeInt(0x0); // 4 bytes
        return;
    }

    openknx.flash.write(lKo->valueRef(), lKo->valueSize());
    for (uint8_t lIndex = 0; lIndex < lKo->valueSize(); lIndex++)
        eValue[lIndex]=lKo->valueRef()[lIndex];
    openknx.flash.write((uint8_t)0x0, (4 - lKo->valueSize()));
}

// returns true, if any DPT from Flash does not fit to according input DPT.
// in such a case the DPTs have to be written to Flash again
void LogicChannel::prepareChannel()
{
    // bool lResult = false;
    bool lInput1Flash = false;
    bool lInput2Flash = false;
    PT_Logic lLogicFunction = ParamLOG_fDisable ? PT_Logic::AUS : ParamLOG_fLogic;

    // logDebugP("prepareChannel %i", _channelIndex);
    if (lLogicFunction == PT_Logic::ZEITSCHALTUHR)
    {
        if (ParamLOG_fTYearDay >= PT_YearDay::Tagesschaltuhr_verbunden)
        {
            // prepare linked timer channels
            PT_KORelInput lAbsRel = ParamLOG_fI1Kind;
            int8_t lChannelIndex = ParamLOG_fI1FunctionRel;
            if (lAbsRel == PT_KORelInput::Relative)
                lChannelIndex += _channelIndex + 1;
            if (lAbsRel > PT_KORelInput::None && lChannelIndex > 0 && lChannelIndex < 100 && lChannelIndex != _channelIndex + 1)
            {
                LogicChannel *lLinkedChannel = openknxLogic.getChannel(lChannelIndex - 1);
                if (lLinkedChannel != nullptr)
                    lLinkedChannel->pLinkedTimerChannel = this;
            }
        } 
        else
        {
            // timer implementation, timer is on ext input 2
            pValidActiveIO |= BIT_EXT_INPUT_2 << 4;
            startStartup();
        }
    }
    else if (lLogicFunction > PT_Logic::AUS)
    {
        // function is active, we process input presets
        // external input 1
        if (isInputActive(IO_Input1))
        {
            // input is active, we set according flag
            pValidActiveIO |= BIT_EXT_INPUT_1 << 4;
            // prepare input for external KO
            PT_KORelInput lAbsRel = ParamLOG_fE1UseOtherKO;
            int16_t lExternalKo = ParamLOG_fE1OtherKORel;
            if (lAbsRel == PT_KORelInput::Relative)
                lExternalKo += calcKoNumber(IO_Input1);
            if (lAbsRel > PT_KORelInput::None && lExternalKo > 0 && lExternalKo <= MAIN_MaxKoNumber)
                openknxLogic.addKoLookup(lExternalKo, channelIndex(), IO_Input1);
            // prepare input for cyclic read
            pInputProcessing.repeatInput1Delay = ParamLOG_fE1RepeatTimeMS;
            if (pInputProcessing.repeatInput1Delay)
            {
                pInputProcessing.repeatInput1Delay = millis();
                pCurrentPipeline |= PIP_REPEAT_INPUT1;
            }
            // now set input default value
            PT_InputDefault lParInput = ParamLOG_fE1Default;
            bool lParInputEeprom = ParamLOG_fE1DefaultEEPROM;
            GroupObject *lKo = getKo(IO_Input1);
            // should default be fetched from Flash
            if (lParInputEeprom)
            {
                // we expect, that the KO was loaded from Flash, if applicable
                lInput1Flash = lKo->initialized();
                if (lInput1Flash)
                    lKo->objectWritten();
                else
                    lParInputEeprom = false;
            }
            if (!lParInputEeprom)
                switch (lParInput)
                {
                    case PT_InputDefault::Bus:
                        /* to read immediately we activate repeated read pipeline with 0 delay */
                        pInputProcessing.repeatInput1Delay = 0;
                        pCurrentPipeline |= PIP_REPEAT_INPUT1;
                        break;

                    case PT_InputDefault::Off:

                        /* we clear bit for E1 and mark this value as valid */
                        startLogic(BIT_EXT_INPUT_1, false);
                        // we also add that this input was used and is now valid
                        pValidActiveIO |= BIT_EXT_INPUT_1;
                        // for Formulas, we initialize the KO, too
                        // lKo->commFlag(Ok);
                        // lKo->value(false, getKoDPT(IO_Input1));
                        processInput(IO_Input1);
                        break;

                    case PT_InputDefault::On:
                        /* we set bit for E1 and mark this value as valid */
                        startLogic(BIT_EXT_INPUT_1, true);
                        // we also add that this input was used and is now valid
                        pValidActiveIO |= BIT_EXT_INPUT_1;
                        // for Formulas, we initialize the KO, too
                        // lKo->commFlag(Ok);
                        // lKo->value(true, getKoDPT(IO_Input1));
                        processInput(IO_Input1);
                        break;

                    default:
                        /* do nothing, value is invalid */
                        break;
                }
        }
        // external input 2
        if (isInputActive(IO_Input2))
        {
            // input is active, we set according flag
            pValidActiveIO |= BIT_EXT_INPUT_2 << 4;
            // prepare input for external KO
            PT_KORelInput lAbsRel = ParamLOG_fE2UseOtherKO;
            int16_t lExternalKo = ParamLOG_fE2OtherKORel;
            if (lAbsRel == PT_KORelInput::Relative)
                lExternalKo += calcKoNumber(IO_Input2);
            if (lAbsRel > PT_KORelInput::None && lExternalKo > 0 && lExternalKo <= MAIN_MaxKoNumber)
                openknxLogic.addKoLookup(lExternalKo, channelIndex(), IO_Input2);
            // prepare input for cyclic read
            pInputProcessing.repeatInput2Delay = ParamLOG_fE2RepeatTimeMS;
            if (pInputProcessing.repeatInput2Delay)
            {
                pInputProcessing.repeatInput2Delay = millis();
                pCurrentPipeline |= PIP_REPEAT_INPUT2;
            }
            PT_InputDefault lParInput = ParamLOG_fE2Default;
            bool lParInputEeprom = ParamLOG_fE2DefaultEEPROM;
            GroupObject *lKo = getKo(IO_Input2);
            // should default be fetched from Flash
            if (lParInputEeprom)
            {
                // we expect, that the KO was loaded from Flash, if applicable
                lInput2Flash = lKo->initialized();
                if (lInput2Flash)
                    lKo->objectWritten();
                else
                    lParInputEeprom = false;
            }
            if (!lParInputEeprom)
                switch (lParInput)
                {
                    case PT_InputDefault::Bus:
                        /* to read immediately we activate repeated read pipeline with 0 delay */
                        pInputProcessing.repeatInput2Delay = 0;
                        pCurrentPipeline |= PIP_REPEAT_INPUT2;
                        break;

                    case PT_InputDefault::Off:
                        /* we clear bit for E2 and mark this value as valid */
                        startLogic(BIT_EXT_INPUT_2, false);
                        // we also add that this input was used and is now valid
                        pValidActiveIO |= BIT_EXT_INPUT_2;
                        // for Formulas, we initialize the KO, too
                        // lKo->commFlag(Ok);
                        // lKo->value(false, getKoDPT(IO_Input2));
                        processInput(IO_Input2);
                        break;

                    case PT_InputDefault::On:
                        /* we set bit for E2 and mark this value as valid */
                        startLogic(BIT_EXT_INPUT_2, true);
                        // we also add that this input was used and is now valid
                        pValidActiveIO |= BIT_EXT_INPUT_2;
                        // for Formulas, we initialize the KO, too
                        // lKo->commFlag(Ok);
                        // lKo->value(true, getKoDPT(IO_Input2));
                        processInput(IO_Input2);
                        break;

                    default:
                        /* do nothing, value is invalid */
                        break;
                }
        }
        // Internal inputs are prepared during setup() of Logic 
        // // internal input 1
        // prepareInternalInput(BIT_INT_INPUT_1, LOG_fI1);
        // // internal input 2
        // prepareInternalInput(BIT_INT_INPUT_2, LOG_fI2);
        // we set the startup delay
        startStartup();
        // we trigger input processing, if there are values from Flash
        if (lInput1Flash)
            processInput(IO_Input1);
        if (lInput2Flash)
            processInput(IO_Input2);
    }
    // return lResult;
}

void LogicChannel::prepareInternalInput(uint8_t iIOindex, uint16_t iParamIndex)
{
    // first check, if channel is active
    if (ParamLOG_fLogic == PT_Logic::AUS || ParamLOG_fDisable)
        return;
    uint8_t lInputEnabled = (getByteParam(iParamIndex) & LOG_fI1Mask) >> LOG_fI1Shift;
    // now check, if input is active
    if (lInputEnabled > 0)
    {
        // input is active, we set according flag
        pValidActiveIO |= iIOindex << 4;
        PT_InternalInputType lInputType = (PT_InternalInputType)((getByteParam(iParamIndex) & LOG_fI1InternalInputTypeMask) >> LOG_fI1InternalInputTypeShift);
        // check if internal input is bound to a state channel
        if (lInputType == PT_InternalInputType::Statuskanal)
        {
            uint16_t lFunctionId = getWordParam(iParamIndex+(LOG_fI1StatusLed - LOG_fI1));
            LogicLed *lLed = new LogicLed(this, iIOindex);
            openknx.ledFunctions.assignLed2Function(lLed, lFunctionId);
        }
    }
}

void LogicChannel::loop()
{
    if (!knx.configured())
        return;

    if (pCurrentPipeline & PIP_STARTUP)
        processStartup();
    if (pCurrentPipeline & PIP_TIMER_RESTORE_STATE)
        processTimerRestoreState(sTimerRestore);

    // do no further processing until channel passed its startup time
    if (pCurrentPipeline & PIP_RUNNING)
    {
        if (pCurrentPipeline & PIP_TIMER_INPUT)
            processTimerInput();
        // repeat input pipeline
        if (pCurrentPipeline & PIP_REPEAT_INPUT1)
            processRepeatInput1();
        if (pCurrentPipeline & PIP_REPEAT_INPUT2)
            processRepeatInput2();
        // convert input pipeline
        if (pCurrentPipeline & PIP_CONVERT_INPUT1)
            processConvertInput(IO_Input1);
        if (pCurrentPipeline & PIP_CONVERT_INPUT2)
            processConvertInput(IO_Input2);
        // Logic execution pipeline
        if (pCurrentPipeline & PIP_LOGIC_EXECUTE)
            processLogic();
        // stairlight pipeline
        if (pCurrentPipeline & PIP_STAIRLIGHT)
            processStairlight();
        // blink pipeline (has to be "after" stairlight)
        if (pCurrentPipeline & PIP_BLINK)
            processBlink();
        // Off delay pipeline
        if (pCurrentPipeline & PIP_OFF_DELAY)
            processOffDelay();
        // On delay pipeline
        if (pCurrentPipeline & PIP_ON_DELAY)
            processOnDelay();
        // Output Filter pipeline
        if (pCurrentPipeline & (PIP_OUTPUT_FILTER_ON | PIP_OUTPUT_FILTER_OFF))
            processOutputFilter();
        // On/Off repeat pipeline
        if (pCurrentPipeline & (PIP_ON_REPEAT | PIP_OFF_REPEAT))
            processOnOffRepeat();
    }
}

// Start of Timer implementation
void LogicChannel::startTimerInput()
{
    PT_Logic lLogicFunction = ParamLOG_fDisable ? PT_Logic::AUS : ParamLOG_fLogic;
    if (lLogicFunction == PT_Logic::ZEITSCHALTUHR && sTimer.isTimerValid())
    {
        pCurrentPipeline |= PIP_TIMER_INPUT;
    }
}

// called every minute, finds the next timer to process and marks it
void LogicChannel::processTimerInput()
{
    bool lResult = false;
    bool lValue;
    uint8_t lValueNum = 0;
    bool lEvaluate = true;
    // first we process settings valid for whole timer
    // vacation
    bool lIsVacation = KoLOG_Vacation.value(Logic::getDPT(PT_LogicDpt::DPT_1));
    PT_Vacation lVacationSetting = ParamLOG_fTVacation;
    if (lVacationSetting == PT_Vacation::Bei_Urlaub_nicht_schalten && lIsVacation)
        lEvaluate = false;
    if (lVacationSetting == PT_Vacation::Urlaub_nicht_beachten || lVacationSetting == PT_Vacation::Urlaub_wie_Sonntag_behandeln)
        lEvaluate = true;
    if (lVacationSetting == PT_Vacation::Nur_bei_Urlaub_schalten)
        lEvaluate = lIsVacation;

    // holiday
    PT_Holiday lHolidaySetting = ParamLOG_fTHoliday;
    if (lEvaluate)
    {
        if (lHolidaySetting == PT_Holiday::An_Feiertagen_nicht_schalten && (sTimer.holidayToday() > 0))
            lEvaluate = false;
        if (lHolidaySetting == PT_Holiday::Feiertage_nicht_beachten || lHolidaySetting == PT_Holiday::Feiertage_wie_Sonntage_behandeln)
            lEvaluate = true;
        if (lHolidaySetting == PT_Holiday::Nur_an_Feiertagen_schalten)
            lEvaluate = (sTimer.holidayToday() > 0);
    }

    if (lEvaluate)
    {
        bool lHandleAsSunday = (lHolidaySetting == PT_Holiday::Feiertage_wie_Sonntage_behandeln && (sTimer.holidayToday() > 0)) ||
                               (lVacationSetting == PT_Vacation::Urlaub_wie_Sonntag_behandeln && lIsVacation);
        lResult = checkTimerAll(sTimer, lHandleAsSunday, &lValue, &lValueNum);
        if (lResult)
        {
#if LOGIC_TRACE
            if (debugFilter())
            {
                logChannel("startTimerInput: Value %i", lValue);
            }
#endif
            pCurrentTimerValueNum = lValueNum;
            startLogic(BIT_EXT_INPUT_2, lValue);
            // we also add that this input was used and is now valid
            pValidActiveIO |= BIT_EXT_INPUT_2;
            // if a timer is executed, it has not to be restored anymore
            pCurrentPipeline &= ~PIP_TIMER_RESTORE_STATE;
        }
    }
    // we wait for next timer execution
    pCurrentPipeline &= ~PIP_TIMER_INPUT;
}

bool LogicChannel::checkTimerAll(Timer &iTimer, bool iHandleAsSunday, bool *iValue, uint8_t *iValueNum)
{
    bool lResult = false;
    PT_YearDay lYearDay = ParamLOG_fTYearDay;
    bool lIsYearTimer = lYearDay == PT_YearDay::Jahresschaltuhr || lYearDay == PT_YearDay::Jahresschaltuhr_verbunden;
    uint8_t lCountTimer = lIsYearTimer ? VAL_Tim_YearTimerCount : VAL_Tim_DayTimerCount; // there are 4 year timer or 8 day timer
    bool lToday;                                                                         // if it is a day timer lToday=true
    // loop through all timer
    uint32_t lTimerFunctions = getIntParam(LOG_fTd1DuskDawn);
    for (uint8_t lTimerIndex = 0; lTimerIndex < lCountTimer; lTimerIndex++)
    {
        // get timer function code
        PT_DuskDawn lTimerFunction = (PT_DuskDawn)((lTimerFunctions >> (28 - lTimerIndex * 4)) & 0xF);
        if (lTimerFunction > PT_DuskDawn::Inactive)
        {
            // timer function is active
            lToday = !lIsYearTimer || checkTimerToday(sTimer, lTimerIndex, iHandleAsSunday);
            if (lToday)
            {
                uint16_t lBitfield = getWordParam(LOG_fTd1Value + 2 * lTimerIndex);
                *iValue = lBitfield & 0x8000;
                *iValueNum = getByteParam(LOG_fTd1ValueNum + lTimerIndex);
                switch (lTimerFunction)
                {
                    case PT_DuskDawn::PointInTime:
                        lResult = checkPointInTime(iTimer, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday);
                        break;
                    case PT_DuskDawn::Sunrise_Plus:
                        lResult = checkSunAbs(iTimer, SUN_SUNRISE, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, false);
                        break;
                    case PT_DuskDawn::Sunrise_Minus:
                        lResult = checkSunAbs(iTimer, SUN_SUNRISE, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, true);
                        break;
                    case PT_DuskDawn::Sunset_Plus:
                        lResult = checkSunAbs(iTimer, SUN_SUNSET, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, false);
                        break;
                    case PT_DuskDawn::Sunset_Minus:
                        lResult = checkSunAbs(iTimer, SUN_SUNSET, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, true);
                        break;
                    case PT_DuskDawn::Sunrise_Earliest:
                        lResult = checkSunLimit(iTimer, SUN_SUNRISE, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, false);
                        break;
                    case PT_DuskDawn::Sunrise_Latest:
                        lResult = checkSunLimit(iTimer, SUN_SUNRISE, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, true);
                        break;
                    case PT_DuskDawn::Sunset_Earliest:
                        lResult = checkSunLimit(iTimer, SUN_SUNSET, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, false);
                        break;
                    case PT_DuskDawn::Sunset_Latest:
                        lResult = checkSunLimit(iTimer, SUN_SUNSET, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, true);
                        break;
                    case PT_DuskDawn::Sunrise_DegreeUp:
                        lResult = checkSunDegree(iTimer, SUN_SUNRISE, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, false);
                        break;
                    case PT_DuskDawn::Sunset_DegreeUp:
                        lResult = checkSunDegree(iTimer, SUN_SUNSET, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, false);
                        break;
                    case PT_DuskDawn::Sunrise_DegreeDown:
                        lResult = checkSunDegree(iTimer, SUN_SUNRISE, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, true);
                        break;
                    case PT_DuskDawn::Sunset_DegreeDown:
                        lResult = checkSunDegree(iTimer, SUN_SUNSET, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, true);
                        break;
                    default:
                        break;
                }
            }
        }
        if (lResult)
        break;
    }
    // continue with linked timer channels
    if (!lResult && pLinkedTimerChannel != nullptr)
        lResult = pLinkedTimerChannel->checkTimerAll(iTimer, iHandleAsSunday, iValue, iValueNum);
    return lResult;
}

// checks if timer is valid today
// just called for year timer
bool LogicChannel::checkTimerToday(Timer &iTimer, uint8_t iTimerIndex, bool iHandleAsSunday)
{
    bool lResult = false;
    // check for valid index
    if (iTimerIndex < 4)
    {
        // now we check correct month
        uint8_t lMonth = (getByteParam(LOG_fTy1Month + 2 * iTimerIndex) >> 4) & 0xF;
        if (lMonth == 0 || lMonth == iTimer.getMonth())
        {
            // we have the correct month, check correct day
            uint8_t lDayWeekday = (getByteParam(LOG_fTy1Day + 2 * iTimerIndex));
            if (lDayWeekday & 1)
            {
                // Wochentag
                if (lDayWeekday == 0xFF)
                {
                    // shortcut for 'every day'
                    lResult = true;
                }
                else if (lDayWeekday > 1)
                {
                    for (uint8_t lWeekday = 1; lWeekday < 8; lWeekday++)
                    {
                        if (lDayWeekday & 0x80)
                        {
                            lResult = checkWeekday(iTimer, lWeekday, iHandleAsSunday);
                            if (lResult)
                                break;
                        };
                        lDayWeekday <<= 1;
                    }
                }
            }
            else
            {
                // Tag
                lDayWeekday >>= 1;
                lResult = (lDayWeekday == 0) || (lDayWeekday == iTimer.getDay());
            }
        }
    }
    return lResult;
}

// iWeekday is in our format (1=Monday, ..., 7 = Sunday, 0=any)
bool LogicChannel::checkWeekday(Timer &iTimer, uint8_t iWeekday, bool iHandleAsSunday)
{
    if (iWeekday > 7)
        return false;
    if (iWeekday == 0)
        return true;
    if (iHandleAsSunday)
        return iWeekday == 7;
    if (iWeekday == 7)
        iWeekday = 0; // getWeekday() liefert für Sonntag eine 0
    return iWeekday == iTimer.getWeekday();
}

bool LogicChannel::checkTimerTime(Timer &iTimer, uint8_t iTimerIndex, uint16_t iBitfield, int8_t iHour, int8_t iMinute, bool iSkipWeekday, bool iHandleAsSunday, bool iWithGenericTime)
{
    bool lResult = false;

    // check correct timer index
    if (iTimerIndex < 8)
    {
        if (iSkipWeekday || checkWeekday(iTimer, iBitfield & 0x7, iHandleAsSunday))
        {
            if (iMinute < 0)
            {
                iHour--;
                iMinute += 60;
            }
            if (iMinute > 59 && !iWithGenericTime)
            {
                iHour++;
                iMinute -= 60;
            }
            // check hour
            if ((iHour == 31 && iWithGenericTime) || iHour == iTimer.getHour())
            {
                // check minute
                if ((iMinute == 63 && iWithGenericTime) || iMinute == iTimer.getMinute())
                {
                    lResult = true;
                }
            }
        }
    }
    return lResult;
}

bool LogicChannel::checkPointInTime(Timer &iTimer, uint8_t iTimerIndex, uint16_t iBitfield, bool iSkipWeekday, bool iHandleAsSunday)
{
    int8_t lHour = (iBitfield & 0x3E00) >> 9;
    int8_t lMinute = (iBitfield & 0x01F8) >> 3;
    bool lResult = checkTimerTime(iTimer, iTimerIndex, iBitfield, lHour, lMinute, iSkipWeekday, iHandleAsSunday, true);
    return lResult;
}

bool LogicChannel::checkSunAbs(Timer &iTimer, uint8_t iSunInfo, uint8_t iTimerIndex, uint16_t iBitfield, bool iSkipWeekday, bool iHandleAsSunday, bool iMinus)
{
    int8_t lFactor = (iMinus) ? -1 : 1;
    int8_t lHour = (iTimer.getSunInfo(iSunInfo)->hour + ((iBitfield & 0x3E00) >> 9) * lFactor);
    int8_t lMinute = (iTimer.getSunInfo(iSunInfo)->minute + ((iBitfield & 0x01F8) >> 3) * lFactor);
    bool lResult = checkTimerTime(iTimer, iTimerIndex, iBitfield, lHour, lMinute, iSkipWeekday, iHandleAsSunday, false);
    return lResult;
}

bool LogicChannel::checkSunLimit(Timer &iTimer, uint8_t iSunInfo, uint8_t iTimerIndex, uint16_t iBitfield, bool iSkipWeekday, bool iHandleAsSunday, bool iLatest)
{
    int8_t lHour = ((iBitfield & 0x3E00) >> 9);
    int8_t lMinute = ((iBitfield & 0x01F8) >> 3);
    int8_t lCompare = iLatest ? -1 : 1; // else case means "Earliest"
    if ((iTimer.getSunInfo(iSunInfo)->hour - lHour) * lCompare > 0)
    {
        lHour = iTimer.getSunInfo(iSunInfo)->hour;
        lMinute = iTimer.getSunInfo(iSunInfo)->minute;
    }
    else if (iTimer.getSunInfo(iSunInfo)->hour == lHour && (iTimer.getSunInfo(iSunInfo)->minute - lMinute) * lCompare > 0)
    {
        lMinute = iTimer.getSunInfo(iSunInfo)->minute;
    }
    bool lResult = checkTimerTime(iTimer, iTimerIndex, iBitfield, lHour, lMinute, iSkipWeekday, iHandleAsSunday, false);
    return lResult;
}

bool LogicChannel::checkSunDegree(Timer &iTimer, uint8_t iSunInfo, uint8_t iTimerIndex, uint16_t iBitfield, bool iSkipWeekday, bool iHandleAsSunday, bool iDown)
{
    int8_t lDegree = ((iBitfield & 0x7E00) >> 9);
    int8_t lMinute = ((iBitfield & 0x01F8) >> 3);
    sTime lTime;
    iTimer.getSunDegree(iSunInfo, (lDegree + lMinute / 60.0) * (iDown ? -1.0 : 1.0), &lTime);
    bool lResult = checkTimerTime(iTimer, iTimerIndex, iBitfield, lTime.hour, lTime.minute, iSkipWeekday, iHandleAsSunday, false);
    return lResult;
}

// implementing timer startup, especially rerun of missed timers (called timer restore state)
void LogicChannel::startTimerRestoreState()
{
    // check if current logic channel is a timer channel
    PT_Logic lLogicFunction = ParamLOG_fDisable ? PT_Logic::AUS : ParamLOG_fLogic;
    if (lLogicFunction == PT_Logic::ZEITSCHALTUHR)
    {
        bool lShouldRestoreState = ParamLOG_fTRestoreState;
        if (lShouldRestoreState)
        {
            // Timers with vacation handling cannot be restored
            bool lIsUsingVacation = ParamLOG_fTVacation <= PT_Vacation::Bei_Urlaub_nicht_schalten;
            if (lIsUsingVacation)
            {
                pCurrentPipeline |= PIP_TIMER_RESTORE_STATE;
                pCurrentPipeline &= ~PIP_TIMER_RESTORE_STEP; // ensure first processing step is set to 1
            }
            logInfoP("TimerRestore activated for channel %d", channelIndex() + 1);
        }
    }
}

// remove timer restore flag
void LogicChannel::stopTimerRestoreState()
{
    pCurrentPipeline &= ~(PIP_TIMER_RESTORE_STATE | PIP_TIMER_RESTORE_STEP);
}

// Restores the value for this timer, if the day fits
void LogicChannel::processTimerRestoreState(TimerRestore &iTimer)
{
    int16_t lResult = -1;
    bool lValue = false;
    uint8_t lValueNum = 0;
    bool lEvaluate = false;

    if (iTimer.isTimerValid() != tmValid)
        return;

    // ensure, that this is just executed once per restore day
    // we flag the execution according to the last bit of iteration counter
    // as long as this is equal, the restore was already executed
    bool lStepMarker = (pCurrentPipeline & PIP_TIMER_RESTORE_STEP);
    bool lIterationIndicator = (iTimer.getDayIteration() & 1);
    if (lStepMarker == lIterationIndicator)
        return;

    // toggle restore step bit to indicate, that this timer was checked for this day
    pCurrentPipeline &= ~PIP_TIMER_RESTORE_STEP;
    if (lIterationIndicator)
        pCurrentPipeline |= PIP_TIMER_RESTORE_STEP;

    logInfoP("Processing TimerRestore on Channel %d for Day %02d.%02d.%02d", channelIndex() + 1, iTimer.getDay(), iTimer.getMonth(), iTimer.getYear());
    // first we process settings valid for whole timer
    // vacation is not processed (always skipped)

    // holiday
    PT_Holiday lHolidaySetting = ParamLOG_fTHoliday;
    if (lHolidaySetting == PT_Holiday::An_Feiertagen_nicht_schalten && (iTimer.holidayToday() > 0))
        lEvaluate = false;
    if (lHolidaySetting == PT_Holiday::Feiertage_nicht_beachten || lHolidaySetting == PT_Holiday::Feiertage_wie_Sonntage_behandeln)
        lEvaluate = true;
    if (lHolidaySetting == PT_Holiday::Nur_an_Feiertagen_schalten)
        lEvaluate = (iTimer.holidayToday() > 0);
    if (!lEvaluate)
        return;

    bool lHandleAsSunday = (lHolidaySetting == PT_Holiday::Feiertage_wie_Sonntage_behandeln && (iTimer.holidayToday() > 0));
    lResult = getTimerAll(iTimer, lHandleAsSunday, &lValue, &lValueNum);
    if (lResult > -1)
    {
        logInfoP("TimerRestore: Found timer %04d with value %d, starting processing", lResult, lValue);
        pCurrentTimerValueNum = lValueNum;
        startLogic(BIT_EXT_INPUT_2, lValue);
        // we also add that this input was used and is now valid
        pValidActiveIO |= BIT_EXT_INPUT_2;
        stopTimerRestoreState();
    }
    else
    {
        logInfoP("TimerRestore: There are no timers for this day");
    }
}

int16_t LogicChannel::getTimerAll(Timer &iTimer, bool iHandleAsSunday, bool *iValue, uint8_t *iValueNum)
{
    int16_t lResult = -1;
    PT_YearDay lYearDay = ParamLOG_fTYearDay;
    bool lIsYearTimer = lYearDay == PT_YearDay::Jahresschaltuhr || lYearDay == PT_YearDay::Jahresschaltuhr_verbunden;
    uint8_t lCountTimer = lIsYearTimer ? VAL_Tim_YearTimerCount : VAL_Tim_DayTimerCount; // there are 4 year timer or 8 day timer
    bool lToday;                                                                         // if it is a day timer lToday=true
    // loop through all timer
    uint32_t lTimerFunctions = getIntParam(LOG_fTd1DuskDawn);
    for (uint8_t lTimerIndex = 0; lTimerIndex < lCountTimer; lTimerIndex++)
    {
        // get timer function code
        PT_DuskDawn lTimerFunction = (PT_DuskDawn)((lTimerFunctions >> (28 - lTimerIndex * 4)) & 0xF);
        if (lTimerFunction > PT_DuskDawn::Inactive)
        {
            // timer function is active
            lToday = !lIsYearTimer || checkTimerToday(iTimer, lTimerIndex, iHandleAsSunday);
            if (lToday)
            {
                uint16_t lBitfield = getWordParam(LOG_fTd1Value + 2 * lTimerIndex);
                bool lCurrentValue = lBitfield & 0x8000;
                int16_t lCurrentResult = -1;

                // at this point we know, that this timer is valid for this day
                // now we get the right switch time for that day

                switch (lTimerFunction)
                {
                    case PT_DuskDawn::PointInTime:
                        lCurrentResult = getPointInTime(iTimer, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday);
                        if (lCurrentResult > -1)
                            logInfoP("TimerRestore: Found PointInTime %04d with value %d", lCurrentResult, lCurrentValue);
                        break;
                    case PT_DuskDawn::Sunrise_Plus:
                        lCurrentResult = getSunAbs(iTimer, SUN_SUNRISE, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, false);
                        if (lCurrentResult > -1)
                            logInfoP("TimerRestore: Found SunrisePlus %04d with value %d", lCurrentResult, lCurrentValue);
                        break;
                    case PT_DuskDawn::Sunrise_Minus:
                        lCurrentResult = getSunAbs(iTimer, SUN_SUNRISE, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, true);
                        if (lCurrentResult > -1)
                            logInfoP("TimerRestore: Found SunriseMinus %04d with value %d", lCurrentResult, lCurrentValue);
                        break;
                    case PT_DuskDawn::Sunset_Plus:
                        lCurrentResult = getSunAbs(iTimer, SUN_SUNSET, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, false);
                        if (lCurrentResult > -1)
                            logInfoP("TimerRestore: Found SunsetPlus %04d with value %d", lCurrentResult, lCurrentValue);
                        break;
                    case PT_DuskDawn::Sunset_Minus:
                        lCurrentResult = getSunAbs(iTimer, SUN_SUNSET, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, true);
                        if (lCurrentResult > -1)
                            logInfoP("TimerRestore: Found SunsetMinus %04d with value %d", lCurrentResult, lCurrentValue);
                        break;
                    case PT_DuskDawn::Sunrise_Earliest:
                        lCurrentResult = getSunLimit(iTimer, SUN_SUNRISE, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, false);
                        if (lCurrentResult > -1)
                            logInfoP("TimerRestore: Found SunriseEarliest %04d with value %d", lCurrentResult, lCurrentValue);
                        break;
                    case PT_DuskDawn::Sunrise_Latest:
                        lCurrentResult = getSunLimit(iTimer, SUN_SUNRISE, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, true);
                        if (lCurrentResult > -1)
                            logInfoP("TimerRestore: Found SunriseLatest %04d with value %d", lCurrentResult, lCurrentValue);
                        break;
                    case PT_DuskDawn::Sunset_Earliest:
                        lCurrentResult = getSunLimit(iTimer, SUN_SUNSET, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, false);
                        if (lCurrentResult > -1)
                            logInfoP("TimerRestore: Found SunsetEarliest %04d with value %d", lCurrentResult, lCurrentValue);
                        break;
                    case PT_DuskDawn::Sunset_Latest:
                        lCurrentResult = getSunLimit(iTimer, SUN_SUNSET, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, true);
                        if (lCurrentResult > -1)
                            logInfoP("TimerRestore: Found SunsetLatest %04d with value %d", lCurrentResult, lCurrentValue);
                        break;
                    case PT_DuskDawn::Sunrise_DegreeUp:
                        lCurrentResult = getSunDegree(iTimer, SUN_SUNRISE, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, false);
                        if (lCurrentResult > -1)
                            logInfoP("TimerRestore: Found SunriseDegreeUp %04d with value %d", lCurrentResult, lCurrentValue);
                        break;
                    case PT_DuskDawn::Sunset_DegreeUp:
                        lCurrentResult = getSunDegree(iTimer, SUN_SUNSET, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, false);
                        if (lCurrentResult > -1)
                            logInfoP("TimerRestore: Found SunsetDegreeUp %04d with value %d", lCurrentResult, lCurrentValue);
                        break;
                    case PT_DuskDawn::Sunrise_DegreeDown:
                        lCurrentResult = getSunDegree(iTimer, SUN_SUNRISE, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, true);
                        if (lCurrentResult > -1)
                            logInfoP("TimerRestore: Found SunriseDegreeDown %04d with value %d", lCurrentResult, lCurrentValue);
                        break;
                    case PT_DuskDawn::Sunset_DegreeDown:
                        lCurrentResult = getSunDegree(iTimer, SUN_SUNSET, lTimerIndex, lBitfield, lIsYearTimer, iHandleAsSunday, true);
                        if (lCurrentResult > -1)
                            logInfoP("TimerRestore: Found SunsetDegreeDown %04d with value %d", lCurrentResult, lCurrentValue);
                        break;
                    default:
                        break;
                }
                // the time found in timer is taken, if
                //   it is greater than the last found time
                //   and smaller than the time of the processed day
                // important: lDayTime is for today the current time, for any older day 2359 (End-Of-Day)
                int16_t lDayTime = iTimer.getHour() * 100 + iTimer.getMinute();
                if (lCurrentResult > lResult && lCurrentResult <= lDayTime)
                {
                    lResult = lCurrentResult;
                    *iValue = lCurrentValue;
                    *iValueNum = getByteParam(LOG_fTd1ValueNum + lTimerIndex);
                }
            }
        }
    }
    // continue with linked timer channels
    if (lResult == -1 && pLinkedTimerChannel != nullptr)
        lResult = pLinkedTimerChannel->getTimerAll(iTimer, iHandleAsSunday, iValue, iValueNum);
    return lResult;
}

int16_t LogicChannel::getTimerTime(Timer &iTimer, uint8_t iTimerIndex, uint16_t iBitfield, int8_t iHour, int8_t iMinute, bool iSkipWeekday, bool iHandleAsSunday)
{
    int16_t lResult = -1;

    // check correct timer index
    if (iTimerIndex < 8)
    {
        if (iSkipWeekday || checkWeekday(iTimer, iBitfield & 0x7, iHandleAsSunday))
        {
            if (iMinute < 0)
            {
                iHour--;
                iMinute += 60;
            }
            if (iMinute > 59)
            {
                iHour++;
                iMinute -= 60;
            }
            lResult = iHour * 100 + iMinute;
            if (lResult < 0 || lResult > 2359)
                lResult = -1;
        }
    }
    return lResult;
}

int16_t LogicChannel::getPointInTime(Timer &iTimer, uint8_t iTimerIndex, uint16_t iBitfield, bool iSkipWeekday, bool iHandleAsSunday)
{
    int8_t lHour = (iBitfield & 0x3E00) >> 9;
    int8_t lMinute = (iBitfield & 0x01F8) >> 3;
    if (lHour == 31)
        lHour = iTimer.getHour();
    if (lMinute == 63)
        lMinute = iTimer.getMinute();
    int16_t lResult = getTimerTime(iTimer, iTimerIndex, iBitfield, lHour, lMinute, iSkipWeekday, iHandleAsSunday);
    return lResult;
}

int16_t LogicChannel::getSunAbs(Timer &iTimer, uint8_t iSunInfo, uint8_t iTimerIndex, uint16_t iBitfield, bool iSkipWeekday, bool iHandleAsSunday, bool iMinus)
{
    int8_t lFactor = (iMinus) ? -1 : 1;
    int8_t lHour = (iTimer.getSunInfo(iSunInfo)->hour + ((iBitfield & 0x3E00) >> 9) * lFactor);
    int8_t lMinute = (iTimer.getSunInfo(iSunInfo)->minute + ((iBitfield & 0x01F8) >> 3) * lFactor);
    int16_t lResult = getTimerTime(iTimer, iTimerIndex, iBitfield, lHour, lMinute, iSkipWeekday, iHandleAsSunday);
    return lResult;
}

int16_t LogicChannel::getSunLimit(Timer &iTimer, uint8_t iSunInfo, uint8_t iTimerIndex, uint16_t iBitfield, bool iSkipWeekday, bool iHandleAsSunday, bool iLatest)
{
    int8_t lHour = ((iBitfield & 0x3E00) >> 9);
    int8_t lMinute = ((iBitfield & 0x01F8) >> 3);
    int8_t lCompare = iLatest ? -1 : 1; // else case means "Earliest"
    if ((iTimer.getSunInfo(iSunInfo)->hour - lHour) * lCompare > 0)
    {
        lHour = iTimer.getSunInfo(iSunInfo)->hour;
        lMinute = iTimer.getSunInfo(iSunInfo)->minute;
    }
    else if (iTimer.getSunInfo(iSunInfo)->hour == lHour && (iTimer.getSunInfo(iSunInfo)->minute - lMinute) * lCompare > 0)
    {
        lMinute = iTimer.getSunInfo(iSunInfo)->minute;
    }
    int16_t lResult = getTimerTime(iTimer, iTimerIndex, iBitfield, lHour, lMinute, iSkipWeekday, iHandleAsSunday);
    return lResult;
}

int16_t LogicChannel::getSunDegree(Timer &iTimer, uint8_t iSunInfo, uint8_t iTimerIndex, uint16_t iBitfield, bool iSkipWeekday, bool iHandleAsSunday, bool iDown)
{
    uint8_t lDegree = ((iBitfield & 0x7E00) >> 9);
    uint8_t lMinute = ((iBitfield & 0x01F8) >> 3);
    sTime lTime;
    iTimer.getSunDegree(iSunInfo, (lDegree + lMinute / 60.0) * (iDown ? -1.0 : 1.0), &lTime);
    int16_t lResult = getTimerTime(iTimer, iTimerIndex, iBitfield, lTime.hour, lTime.minute, iSkipWeekday, iHandleAsSunday);
    return lResult;
}

const std::string LogicChannel::name()
{
    return "LogicChannel";
}
#endif