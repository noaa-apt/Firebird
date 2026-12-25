// ----------------------------------------------------------------------
// Firebird Firmware for the ATS-20+ Receivers.
// Based on PU2CLR sources & Based on ATS_EX by Goshante.
// Ver 13 as of 12.25.2026
// Original Project:
// http://github.com/goshante/ats20_ats_ex
// ----------------------------------------------------------------------

#include <SI4735.h>
#include <EEPROM.h>
#include <Tiny4kOLED.h>
#include <PixelOperatorBold.h> 

#include "font14x24sevenSeg.h"
#include "Rotary.h"
#include "SimpleButton.h"
#include "patch_ssb_compressed.h"

#include "defs.h"
#include "globals.h"
#include "Utils.h"
#include "CWDecoder.h"

bool g_gainOpen = false;
int8_t& activeSSBBandwidth();
#include "Squelch.h"
#include "Extras.h"

void showStatus(bool cleanFreq = false);
void applyBandConfiguration(bool extraSSBReset = false);

bool isSSB()
{
    return g_currentMode > AM && g_currentMode < FM;
}

int getSteps()
{
    if (isSSB())
    {
        if (g_stepIndex >= g_amTotalSteps)
            return g_tabStep[g_stepIndex];

        return g_tabStep[g_stepIndex] * 1000;
    }

    if (g_stepIndex >= g_amTotalSteps)
        g_stepIndex = 0;

    return g_tabStep[g_stepIndex];
}

int getLastStep()
{
    if (isSSB())
        return g_amTotalSteps + g_ssbTotalSteps - 1;

    return g_amTotalSteps - 1;
}

// --------------------------
// ------- Main logic -------
// --------------------------

#define APP_VERSION 119

//Initialize controller
void setup()
{
    //We need to save more space with this
    DDRB |=  (1 << DDB5);   //13 pin
    DDRD &= ~(1 << ENCODER_PIN_A);
    PORTD |= (1 << ENCODER_PIN_A);
    DDRD &= ~(1 << ENCODER_PIN_B);
    PORTD |= (1 << ENCODER_PIN_B);
    g_voltagePinConnnected = analogRead(BATTERY_VOLTAGE_PIN) > 300;

    oled.begin(128, 32, sizeof(tiny4koled_init_128x32br), tiny4koled_init_128x32br);
    oled.clear();
    oled.on();
    oled.setFont(DEFAULT_FONT);

    EICRA = (1 << ISC00) | (1 << ISC10); //Any edge on INT0 and INT1
    EIMSK = (1 << INT0) | (1 << INT1);
    loadClock();

    //Don't use digitalRead()
    //Registers save us more space
    if (!(PINC & (1 << (ENCODER_BUTTON - 14))))
    {
        saveAllReceiverInformation();
        oled.print("  EEPROM RESET");
        oled.setCursor(0, 2);
        for (uint8_t i = 0; i < 16; i++)
        {
            oled.print("-"); //Just fancy animation
            delay(60);
        }
    }
    else if (!(PIND & (1 << BANDWIDTH_BUTTON)))
        infoScreen();
    else if (!(PINB & (1 << (STEP_BUTTON - 8))))
        clockSetup();
    else
    {
        oledPrint("FIREBIRD Firmware", 13, 0, DEFAULT_FONT);
        oledPrint("www.ssb.surf/ats", 16, 1);
        oledPrint("by NikolaiRX", 28, 2);
        oledPrint("Version 13.0.0", 22, 3);
        delay(2000);
    }
    oled.clear();

    //Encoder interrupts

    g_si4735.getDeviceI2CAddress(RESET_PIN);
    g_si4735.setup(RESET_PIN, MW_BAND_TYPE);

    delay(500);

    //Load settings from EEPROM
    if (EEPROM.read(EEPROM_VERSION_ADDRESS) == APP_VERSION && EEPROM.read(EEPROM_APP_ID_ADDRESS) == EEPROM_APP_ID)
        readAllReceiverInformation();
    else
        saveAllReceiverInformation();

    loadSound();

    //Clock speed configuration
    noInterrupts(); //cli()
    CLKPR = 0x80;   //Allow edit CLKPR register
    CLKPR = g_Settings[SettingsIndex::CPUSpeed].param;
    interrupts();   //sei()

    //Initialize current band settings and read frequency
    applyBandConfiguration();
    g_currentFrequency = g_previousFrequency = g_si4735.getFrequency();
    g_si4735.setVolume(g_volume);

    //Draw main screen
    oled.clear();
    showStatus();
}

uint8_t volumeEvent(uint8_t event, uint8_t pin)
{
    if (g_muteVolume)
    {
        if (!BUTTONEVENT_ISDONE(event))
        {
            if ((BUTTONEVENT_SHORTPRESS != event) || (VOLUME_BUTTON == pin))
                doVolume(1);
        }
    }

    if (!g_muteVolume)
    {
#if (0 != VOLUME_DELAY)
#if (VOLUME_DELAY > 1)
        static uint8_t count;
        if (BUTTONEVENT_FIRSTLONGPRESS == event)
        {
            count = 0;
        }
#endif
        if (BUTTONEVENT_ISLONGPRESS(event))
            if (BUTTONEVENT_LONGPRESSDONE != event)
            {
#if (VOLUME_DELAY > 1)
                if (count++ == 0)
#endif
                    doVolume(VOLUME_BUTTON == pin ? 1 : -1);
#if (VOLUME_DELAY > 1)
                count = count % VOLUME_DELAY;
#endif
            }
#else
        if (BUTTONEVENT_FIRSTLONGPRESS == event)
            event = BUTTONEVENT_SHORTPRESS;
#endif
    }
    return event;
}

uint8_t simpleEvent(uint8_t event, uint8_t pin)
{
    if (BUTTONEVENT_FIRSTLONGPRESS == event)
        event = BUTTONEVENT_SHORTPRESS;
    return event;
}

uint8_t bandEvent(uint8_t event, uint8_t pin)
{
#if (0 != BAND_DELAY)
    static uint8_t count;
    if (BUTTONEVENT_ISLONGPRESS(event) && !g_settingsActive)
    {
        if (BUTTONEVENT_LONGPRESSDONE != event)
        {
            if (BUTTONEVENT_FIRSTLONGPRESS == event)
            {
                count = 0;
            }
            if (count++ == 0)
            {
                if (BAND_BUTTON == pin)
                {
                    if (g_bandIndex < g_lastBand)
                        bandSwitch(true);
                }
                else
                {
                    if (g_bandIndex)
                        bandSwitch(false);
                }
            }
            count = count % BAND_DELAY;
        }
    }
#else
    if (BUTTONEVENT_FIRSTLONGPRESS == event)
        event = BUTTONEVENT_SHORTPRESS;
#endif
    return event;
}

// Handle encoder direction
void rotaryEncoder()
{
    uint8_t encoderStatus = g_encoder.process();
    if (encoderStatus)
    {
        g_encoderCount = (encoderStatus == DIR_CW) ? 1 : -1;
        g_seekStop = true;
    }
}

ISR(INT0_vect)
{
    rotaryEncoder();
}
ISR(INT1_vect, ISR_ALIASOF(INT0_vect));

//CW has its own bandwidth selection, independent of LSB/USB
int8_t& activeSSBBandwidth()
{
    return g_currentMode == CW ? g_bwIndexCW : g_bwIndexSSB;
}

//Saves more flash image size
void updateSSBCutoffFilter()
{
    // Auto mode: If SSB bandwidth 2 KHz or lower - it's better to enable cutoff filter
    uint8_t idx = g_bandwidthSSB[activeSSBBandwidth()].idx;
    if (g_Settings[SettingsIndex::CutoffFilter].param == 0 || g_currentMode == CW)
        g_si4735.setSSBSidebandCutoffFilter((idx == 0 || idx == 4 || idx == 5) ? 0 : 1);
    else
        g_si4735.setSSBSidebandCutoffFilter(g_Settings[SettingsIndex::CutoffFilter].param - 1);
}

//EEPROM Save
void saveAllReceiverInformation()
{
    uint8_t addr = EEPROM_DATA_START_ADDRESS;
    EEPROM.update(EEPROM_VERSION_ADDRESS, APP_VERSION);
    EEPROM.update(EEPROM_APP_ID_ADDRESS, EEPROM_APP_ID);

    EEPROM.update(addr++, g_muteVolume > 0 ? g_muteVolume : g_si4735.getVolume());
    EEPROM.update(addr++, g_bandIndex);
    EEPROM.update(addr++, g_currentMode);
    EEPROM.update(addr++, g_currentBFO >> 8);
    EEPROM.update(addr++, g_currentBFO & 0XFF);
    EEPROM.update(addr++, g_FMStepIndex);
    EEPROM.update(addr++, g_prevMode); 
    EEPROM.update(addr++, g_bwIndexSSB);

    for (uint8_t i = 0; i <= g_lastBand; i++)
    {
        EEPROM.update(addr++, (g_bandList[i].currentFreq >> 8));
        EEPROM.update(addr++, (g_bandList[i].currentFreq & 0xFF));
        EEPROM.update(addr++, ((i != FM_BAND_TYPE && g_bandList[i].currentStepIdx >= g_amTotalSteps) ? 0 : g_bandList[i].currentStepIdx));
        EEPROM.update(addr++, g_bandList[i].bandwidthIdx);
    }

    for (uint8_t i = 0; i < SettingsIndex::SETTINGS_MAX; i++)
        EEPROM.update(addr++, g_Settings[i].param);

    EEPROM.update(EEPROM_CW_BW_ADDRESS, g_bwIndexCW);
}

//EEPROM Load
void readAllReceiverInformation()
{
    uint8_t addr = EEPROM_DATA_START_ADDRESS;
    int8_t bwIdx;
    g_volume = EEPROM.read(addr++);
    g_bandIndex = EEPROM.read(addr++);
    g_currentMode = EEPROM.read(addr++);
    g_currentBFO = (EEPROM.read(addr++) << 8) | EEPROM.read(addr++);
    g_FMStepIndex = EEPROM.read(addr++);
    g_prevMode = EEPROM.read(addr++);
    g_bwIndexSSB = EEPROM.read(addr++);
    g_bwIndexCW = EEPROM.read(EEPROM_CW_BW_ADDRESS);
    if (uint8_t(g_bwIndexCW) > g_bwSSBMaxIdx)
        g_bwIndexCW = 0; //500 Hz

    for (uint8_t i = 0; i <= g_lastBand; i++)
    {
        g_bandList[i].currentFreq = (EEPROM.read(addr++) << 8) | EEPROM.read(addr++);
        g_bandList[i].currentStepIdx = EEPROM.read(addr++);
        g_bandList[i].bandwidthIdx = EEPROM.read(addr++);
    }

    for (uint8_t i = 0; i < SettingsIndex::SETTINGS_MAX; i++)
        g_Settings[i].param = EEPROM.read(addr++);

    oled.setContrast(uint8_t(g_Settings[SettingsIndex::Brightness].param) * 2);

    g_previousFrequency = g_currentFrequency = g_bandList[g_bandIndex].currentFreq;
    if (g_bandIndex == FM_BAND_TYPE)
        g_FMStepIndex = g_bandList[g_bandIndex].currentStepIdx;
    else
        g_stepIndex = g_bandList[g_bandIndex].currentStepIdx;
    bwIdx = g_bandList[g_bandIndex].bandwidthIdx;
    if (g_stepIndex >= g_amTotalSteps)
        g_stepIndex = 0;

    if (isSSB())
    {
        loadSSBPatch();
        g_si4735.setSSBAudioBandwidth(g_bandwidthSSB[g_bwIndexSSB].idx);
        updateSSBCutoffFilter();
    }
    else if (g_currentMode == AM)
    {
        g_bwIndexAM = bwIdx;
        g_si4735.setBandwidth(g_bandwidthAM[g_bwIndexAM].idx, 1);
    }
    else
    {
        g_bwIndexFM = bwIdx;
        g_si4735.setFmBandwidth(g_bwIndexFM);
    }

    applyBandConfiguration();
}

//For saving features
void resetEepromDelay()
{
    g_storeTime = millis();
    g_previousFrequency = 0;
}

//Draw frequency. 
//BFO and main frequency produce actual frequency that is displayed on LCD
//Too sensitive logic, do not change
//Shortwave only: one space right, two from 10000 kHz up (6 px per space)
uint8_t swShift()
{
    if (g_bandIndex != SW_BAND_TYPE)
        return 0;
    return g_currentFrequency >= 10000 ? 12 : 6;
}

void showFrequency(bool cleanDisplay = false)
{
    if (g_settingsActive)
        return;

    char unit[4];
    char freqDisplay[7];
    char ssbSuffix[4];
    uint16_t khzBFO, tailBFO;
    static uint8_t prevOff = 0;
    uint8_t off = 40 + swShift();
    //FM stays on the second line, everything else sits on the top line
    uint8_t row = g_bandIndex == FM_BAND_TYPE ? 1 : 0;

    unit[0] = 'k';
    unit[1] = 'H';
    unit[2] = 'z';
    unit[3] = 0x0;

    ssbSuffix[0] = '.';
    ssbSuffix[1] = '0';
    ssbSuffix[2] = '0';
    ssbSuffix[3] = '\0';

    if (g_bandIndex == FM_BAND_TYPE)
    {
        convertToChar(freqDisplay, g_currentFrequency, 5, 3, '.', ' ');
        unit[0] = 'M';
    }
    else
    {
        if (g_bandIndex == SW_BAND_TYPE)
            showBandTag();

        if (!isSSB())
        {
            bool swMhz = g_Settings[SettingsIndex::SWUnits].param == 1;
            convertToChar(freqDisplay, g_currentFrequency, 5, (g_bandIndex == SW_BAND_TYPE && swMhz) ? 2 : 0, '.', ' ');
            if (g_bandIndex == SW_BAND_TYPE && swMhz)
                unit[0] = 'M';
        }
        else
        {
            splitFreq(khzBFO, tailBFO);
            //utoa(freqDisplay, khzBFO);
            convertToChar(freqDisplay, khzBFO, ilen(khzBFO));
        }
    }

    uint8_t len = isSSB() ? ilen(khzBFO) : ilen(g_currentFrequency);
    //Wipe the old text when it moves or changes length
    uint8_t layout = off + row + len * 16;
    if (cleanDisplay || layout != prevOff)
    {
        prevOff = layout;
        oledPrint(_literal_EmptyLine, 0, 1, BIG_FONT);
        oledPrint("           ", 40, 0, BIG_FONT); //Leaves mode and volume alone
    }

    oledPrint(freqDisplay, off, row, BIG_FONT);

    if (isSSB())
    {
        //utoa((ilen(tailBFO) == 1) ? &ssbSuffix[2] : &ssbSuffix[1], tailBFO);
        convertToChar((ilen(tailBFO) == 1) ? &ssbSuffix[2] : &ssbSuffix[1], tailBFO, ilen(tailBFO));
        ssbSuffix[3] = 0;
        oledPrint(ssbSuffix);
    }

    if (g_Settings[SettingsIndex::UnitsSwitch].param == 1 && (!isSSB() || isSSB() && len < 5))
        //On the top line the unit follows the number, clear of the volume
        oledPrint(unit, row ? 102 : off + (isSSB() ? 44 : 32), row, DEFAULT_FONT);
}

//This function is called by station seek logic
void showFrequencySeek(uint16_t freq)
{
    g_currentFrequency = freq;
    delay(10);
    if (g_currentMode == FM)
    {
        //Fix random 10th KHz fraction
        freq = (freq / 10) * 10;
        g_currentFrequency = freq;
        g_si4735.setFrequency(g_currentFrequency);
    }
    else
        g_currentFrequency = g_si4735.getFrequency();

    g_bandList[g_bandIndex].currentFreq = g_currentFrequency;
    showFrequency();
}

bool checkStopSeeking()
{
    return g_seekStop || !(PINC & (1 << (ENCODER_BUTTON - 14)));
}

void doSeek()
{
    if (g_seekDirection)
        g_si4735.frequencyUp();
    else
        g_si4735.frequencyDown();

#if USE_RDS
    if (g_displayRDS)
        oledPrint(_literal_EmptyLine, 0, 2, DEFAULT_FONT);
#endif
    g_seekStop = false;
    g_si4735.seekStationProgress(showFrequencySeek, checkStopSeeking, g_seekDirection);
}

//Update and draw main screen UI. 
//basicUpdate - update minimum as possible
//cleanFreq   - force clean frequency line
void showStatus(bool cleanFreq)
{
    showFrequency(cleanFreq);
    showModulation();
    showStep();
    showBandwidth();
    showCharge(true);
    showVolume();
    clockDraw();
}

void updateLowerDisplayLine()
{
    oledPrint(_literal_EmptyLine, 0, 2, DEFAULT_FONT);
    showModulation();
    showStep();
    showCharge(true);
}

//Converts settings value to UI value
const char uiText[] PROGMEM = "AUTOn OffLSBUSB50u75ukHzMHzRSSSNR10050%";
void SettingParamToUI(char* buf, uint8_t idx)
{
    int8_t param = g_Settings[idx].param;
    uint8_t type = g_Settings[idx].type;
    uint8_t text;
    if (type == SettingType::Num || (type == SettingType::ZeroAuto && param))
    {
        convertToChar(buf, abs(param), 3);
        if (param < 0)
            buf[0] = '-';
        return;
    }
    if (type == SettingType::ZeroAuto)
        text = 0;
    else if (type == SettingType::SwitchAuto)
        text = param;                       //AUT, On, Off
    else
    {
        if (idx == SettingsIndex::CWSwitch)
            text = 3;
        else if (idx == SettingsIndex::DeEmp)
            text = 5;
        else if (idx == SettingsIndex::SWUnits)
            text = 7;
        else if (idx == SettingsIndex::SSM)
            text = 9;
        else if (idx == SettingsIndex::CPUSpeed)
            text = 11;
        else
            text = param ? 1 : 2;           //On / Off
        if (text > 2)
            text += param;
    }
    memcpy_P(buf, uiText + text * 3, 3);
    buf[3] = 0;
}

// If full false - update only value
void DrawSetting(uint8_t idx, bool full)
{
    if (!g_settingsActive)
        return;

    char buf[5];
    uint8_t place = idx - ((g_SettingsPage - 1) * 6);
    uint8_t yOffset = place / 3;
    uint8_t xOffset = (place % 3) * 43;
    if (full)
        oledPrint(g_Settings[idx].name, xOffset, 1 + yOffset, DEFAULT_FONT, idx == g_SettingSelected && !g_SettingEditing);
    SettingParamToUI(buf, idx);
    oledPrint(buf, 20 + xOffset, 1 + yOffset, DEFAULT_FONT, idx == g_SettingSelected && g_SettingEditing);
}

//Update and draw settings UI
void showSettings()
{
    for (uint8_t i = 0; i < 6 && i + ((g_SettingsPage - 1) * 6) < SettingsIndex::SETTINGS_MAX; i++)
        DrawSetting(i + ((g_SettingsPage - 1) * 6), true);
}

void showSettingsTitle()
{
    oledPrint("   SETTINGS  ", 0, 0, DEFAULT_FONT, true);
    oled.invertOutput(true);
    char page[4] = "1/3";
    page[0] += g_SettingsPage - 1;
    oled.print(page);
    oled.invertOutput(false);
}

void switchSettingsPage()
{
    g_SettingsPage++;
    g_SettingsPage = (g_SettingsPage > g_SettingsMaxPages) ? 1 : g_SettingsPage;
    g_SettingSelected = 6 * (g_SettingsPage - 1);
    g_SettingEditing = false;
    oled.clear();
    showSettingsTitle();
    showSettings();
}

//Switch between main screen and settings mode
void switchSettings()
{
    oled.clear();
    if (g_settingsActive)
    {
        g_SettingsPage = 1;
        showSettingsTitle();
        g_SettingSelected = 0;
        g_SettingEditing = false;
        showSettings();
    }
    else
    {
        saveAllReceiverInformation();
        showStatus();
    }
}

//Draw curremt modulation
void showModulation()
{
    oledPrint(g_bandModeDesc[g_currentMode], 0, 0, DEFAULT_FONT, g_cmdBand && g_currentMode == FM);
    oled.print(" ");
    if (isSSB() && g_Settings[SettingsIndex::Sync].param == 1)
        oledPrint("S", -1, -1, LastFont, true);
    else
        oled.print(" ");

    showBandTag();
}

//Draw current band
//Ham bands (US limits): low kHz, high kHz, meters
const uint16_t hamBands[][3] PROGMEM = {
    { 1800, 2000, 160 }, { 3500, 4000, 80 }, { 5330, 5410, 60 }, { 7000, 7300, 40 },
    { 10100, 10150, 30 }, { 14000, 14350, 20 }, { 18068, 18168, 17 }, { 21000, 21450, 15 },
    { 24890, 24990, 12 }, { 28000, 29700, 10 },
};

void showBandTag()
{
    if (g_sMeterOn || g_displayRDS || g_cwShown)
        return;

    char tag[5];
    strcpy(tag, (g_currentFrequency >= CB_LIMIT_LOW && g_currentFrequency < CB_LIMIT_HIGH) ? "CB" : bandTags[g_bandIndex]);
    if (g_bandIndex == SW_BAND_TYPE)
    {
        for (uint8_t i = 0; i < sizeof(hamBands) / sizeof(hamBands[0]); i++)
        {
            if (g_currentFrequency >= pgm_read_word(&hamBands[i][0]) && g_currentFrequency <= pgm_read_word(&hamBands[i][1]))
            {
                uint8_t meters = pgm_read_word(&hamBands[i][2]);
                uint8_t n = ilen(meters);
                convertToChar(tag, meters, n);
                tag[n] = 'm';
                tag[n + 1] = 0;
            }
        }
    }
    for (uint8_t i = strlen(tag); i < 4; i++) //Pad to wipe a longer old label
        tag[i] = ' ';
    tag[4] = 0;
    oledPrint(tag, 0, 2, DEFAULT_FONT);
}

//Draw volume level
void showVolume()
{
    if (g_settingsActive)
        return;

    char buf[3];
    if (g_muteVolume == 0)
        convertToChar(buf, g_si4735.getCurrentVolume(), 2, 0, 0);
    else
    {
        buf[0] = ' ';
        buf[1] = 'M';
        buf[2] = 0;
    }

    oledPrint(buf, (128 - (8 * 2) + 2 - 6), 0, DEFAULT_FONT, g_cmdVolume);
}

//Draw battery charge
//This feature requires hardware mod
//Voltage divider made of two 10 KOhm resistors between + and GND of Li-Ion battery
//Solder it to A2 analog pin
void showCharge(bool forceShow)
{
    if (!g_voltagePinConnnected)
        return;

    static uint32_t lastChargeShow = 0;
    static int16_t averageSamples = 0;

    int sample = analogRead(BATTERY_VOLTAGE_PIN);
    if (sample < 0)
        sample = averageSamples;

    if ((millis() - lastChargeShow) > 10000 || forceShow)
    {
        char buf[4];
        buf[3] = 0;
        //496 = 3.2 V (empty), 643 = 4.15 V (full), in ADC units behind the divider
        uint8_t percents = averageSamples <= 496 ? 0 : averageSamples >= 643 ? 100 : uint8_t(averageSamples - 496) * 100U / 147;

        uint8_t il = ilen(percents) < 3 ? 2 : 3;
        convertToChar(buf, percents, il);

        if (il < 3)
            buf[2] = '%';

        if (!g_settingsActive && !g_sMeterOn && !g_displayRDS && !g_cwShown)
            oledPrint(buf, 102, 2, DEFAULT_FONT);
        lastChargeShow = millis();
        averageSamples = sample;
    }

    averageSamples = (averageSamples + sample) / 2;
}

#if USE_RDS
void clearRDS()
{
    memset(g_rdsPS, ' ', 8);
    memset(g_rdsRT, ' ', 64);
    g_rdsScroll = 0;
}

//Keep only characters that the OLED font has
char rdsChar(char c)
{
    return (c < ' ' || c > '~') ? ' ' : c;
}

//Own group decoder: reads one group at a time straight from the chip FIFO
void showRDS()
{
    static uint16_t lastFreq = 0;
    static uint32_t lastPoll = 0, lastDraw = 0;
    static uint8_t lastAB = 0;
    static char pending[8];

    bool want = g_currentMode == FM && g_rdsOn && !g_settingsActive && !g_sMeterOn && !g_cmdStep && !g_cmdBand;
    if (want != g_displayRDS)
    {
        g_displayRDS = want;
        lastDraw = 0;
        if (want)
            oledPrint(_literal_EmptyLine, 0, 2, DEFAULT_FONT);
        else if (!g_settingsActive && !g_sMeterOn)
            updateLowerDisplayLine();
    }
    if (!want)
        return;

    if (lastFreq != g_currentFrequency)
    {
        lastFreq = g_currentFrequency;
        clearRDS();
        memset(pending, 0, sizeof(pending));
        g_rdsShowText = true;
        lastDraw = 0;
    }

    if (g_rdsSwitchPressed)
    {
        g_rdsSwitchPressed = false;
        g_rdsShowText = !g_rdsShowText;
        g_rdsScroll = 0;
        lastDraw = 0;
    }

    uint32_t now = millis();
    if (now - lastPoll >= 80) //Groups arrive every ~87 ms
    {
        lastPoll = now;
        g_si4735.getRdsStatus();
        if (g_si4735.getRdsSync() && g_si4735.getNumRdsFifoUsed())
        {
            uint8_t type = g_si4735.getRdsGroupType();
            uint8_t addr = g_si4735.getRdsTextSegmentAddress();
            char c[4];
            if (type == 0) //Station name: show a pair only after it was received twice
            {
                g_si4735.getNext2Block(c);
                uint8_t pos = (addr & 3) * 2;
                for (uint8_t i = 0; i < 2; i++, pos++)
                {
                    char ch = rdsChar(c[i]);
                    if (pending[pos] == ch)
                        g_rdsPS[pos] = ch;
                    pending[pos] = ch;
                }
            }
            else if (type == 2) //RadioText
            {
                uint8_t ab = g_si4735.getRdsFlagAB();
                static uint8_t abSeen = 0;
                if (ab == lastAB)
                    abSeen = 0;
                else if (++abSeen >= 2) //One bad block must not wipe the text
                {
                    abSeen = 0;
                    lastAB = ab;
                    memset(g_rdsRT, ' ', 64);
                    g_rdsScroll = 0;
                }
                uint8_t n = 4, pos = addr * 4;
                if (g_si4735.getRdsVersionCode())
                {
                    n = 2;
                    pos = addr * 2;
                    g_si4735.getNext2Block(c);
                }
                else
                    g_si4735.getNext4Block(c);
                for (uint8_t i = 0; i < n; i++)
                    g_rdsRT[pos + i] = c[i] == '\r' ? '\0' : rdsChar(c[i]);
            }
        }
    }

    if (now - lastDraw < 400)
        return;
    lastDraw = now;

    char line[22];
    memset(line, ' ', 21);
    line[21] = 0;
    uint8_t len = strlen8(g_rdsRT); //g_rdsRT[64] is always 0
    while (len && g_rdsRT[len - 1] == ' ')
        len--;
    if (!g_rdsShowText || !len)
        memcpy(line + 6, g_rdsPS, 8);
    else
    {
        if (g_rdsScroll + 21 > len)
            g_rdsScroll = 0;
        for (uint8_t i = 0; i < 21 && i < len; i++)
            line[i] = g_rdsRT[g_rdsScroll + i];
        g_rdsScroll++;
    }
    uint8_t n = 0;
    while (n < 21 && line[n] == ' ')
        n++;
    if (n == 21) //Nothing decoded yet
        memset(line + 9, '.', 3);
    oledPrint(line, 0, 2, DEFAULT_FONT);
}
#endif

//Draw steps (with units)
uint32_t g_stepShown = 0;

void showStep()
{
    if (g_sMeterOn || g_displayRDS || g_cwShown)
        return;

    int value = g_currentMode == FM ? g_tabStepFM[g_FMStepIndex] * 10 : g_tabStep[g_stepIndex];
    char buf[7];
    uint8_t n = ilen(value);
    convertToChar(buf, value, n);
    if (!(isSSB() && g_stepIndex >= g_amTotalSteps)) //Fine SSB steps are in Hz
        buf[n++] = 'k';
    while (n < 5)
        buf[n++] = ' ';
    buf[n] = 0;

    uint8_t off = 50;
    if (g_currentMode != FM)
    {
        oledPrint("  ", off - 16, 2, DEFAULT_FONT);
        off += 12; //Two spaces further right
    }
    oledPrint("St:", off - 16, 2, DEFAULT_FONT, g_cmdStep);
    oledPrint(buf, off + 8, 2, DEFAULT_FONT, g_cmdStep);
}

void showSMeter()
{
    static uint32_t sMeterUpdated = 0;
    if (millis() - sMeterUpdated < 100)
        return;

    g_si4735.getCurrentReceivedSignalQuality();
    uint8_t rssi = g_si4735.getCurrentRSSI();
    rssi = rssi > 64 ? 64 : rssi;

    int sMeterValue = rssi / (64 / 16);
    char buf[17];
    for (uint8_t i = 0; i < sizeof(buf) - 1; i++)
        buf[i] = i < sMeterValue ? '|' : ' ';
    buf[sizeof(buf) - 1] = 0x0;

    oledPrint(buf, 0, 2, DEFAULT_FONT);
    sMeterUpdated = millis();
}

//Draw bandwidth (Ignored for CW mode)
void showBandwidth()
{
    char* bw;
    if (isSSB())
    {
        bw = (char*)g_bandwidthSSB[activeSSBBandwidth()].desc;
    }
    else if (g_currentMode == AM)
    {
        bw = (char*)g_bandwidthAM[g_bwIndexAM].desc;
    }
    else
    {
        bw = (char*)g_bandwidthFM[g_bwIndexFM];
    }

    //Bottom right corner, right aligned
    oledPrint("     ", 98, 3, DEFAULT_FONT);
    oledPrint(bw, 128 - 6 * strlen8(bw), 3, DEFAULT_FONT, g_cmdBw);
}

uint16_t getNextSWSuBband(bool up)
{
    uint16_t freq = g_currentFrequency;
    if (isSSB())
        freq += g_currentBFO / 1000;

    for (uint8_t i = 0; i < g_SWSubBandCount; i++)
    {
        uint8_t n = g_SWSubBandCount - 1 - i;
        if (!up && SWSubBands[n] < freq)
            return SWSubBands[n];
        else if (up && SWSubBands[i] > freq)
            return SWSubBands[i];
    }

    return 0;
}

void bandSwitch(bool up)
{
    uint16_t nextSW = getNextSWSuBband(up);
    
    if (g_bandIndex == SW_BAND_TYPE && nextSW != 0)
    {
        g_currentFrequency = nextSW;

        g_currentBFO = 0;
        if (isSSB())
            updateBFO();
        g_si4735.setFrequency(nextSW);
        agcSetFunc(); //Re-apply to remove noize
        showFrequency();
        showBandTag();
    }
    else
    {
        if (g_currentMode == FM)
            g_bandList[g_bandIndex].currentStepIdx = g_FMStepIndex;
        else
            g_bandList[g_bandIndex].currentStepIdx = g_stepIndex;

        if (up)
        {
            if (g_bandIndex < g_lastBand)
                g_bandIndex++;
            else
                g_bandIndex = 0;
        }
        else
        {
            if (g_bandIndex > 0)
                g_bandIndex--;
            else
                g_bandIndex = g_lastBand;
        }

        if (g_sMeterOn)
        {
            g_sMeterOn = false;
            oledPrint(_literal_EmptyLine, 0, 2, DEFAULT_FONT);
        }

#if USE_RDS
        if (g_displayRDS && g_currentMode != FM)
        {
            g_displayRDS = false;
            oledPrint(_literal_EmptyLine, 0, 2, DEFAULT_FONT);
        }
#endif

        g_currentBFO = 0;
        if (isSSB())
            updateBFO();
        applyBandConfiguration();
    }
}

// This function is required for using SSB. Si473x controllers do not support SSB by-default.
// But we can patch internal RAM of Si473x with special patch to make it work in SSB mode.
// Patch must be applied every time we enable SSB after AM or FM.
void loadSSBPatch()
{
    // This works, but i am not sure it's safe
    //g_si4735.setI2CFastModeCustom(700000);
    g_si4735.setI2CFastModeCustom(500000);
    g_si4735.queryLibraryId(); //Do we really need this? Research it.
    g_si4735.patchPowerUp();
    delay(50);
    g_si4735.downloadCompressedPatch(ssb_patch_content, sizeof(ssb_patch_content), cmd_0x15, sizeof(cmd_0x15));
    g_si4735.setSSBConfig(g_bandwidthSSB[g_bwIndexSSB].idx, 1, 0, 1, 0, 1);
    g_si4735.setI2CStandardMode();
    g_ssbLoaded = true;
    g_stepIndex = 0;
}

#if USE_RDS
void setRDSConfig(uint8_t bias)
{
    g_si4735.setRdsConfig(1, bias, bias, bias, bias);
}
#endif

//Update receiver settings after changing band and modulation
void applyBandConfiguration(bool extraSSBReset = false)
{
    if (g_bandIndex == FM_BAND_TYPE)
    {
        g_currentMode = FM;
        g_si4735.setFM(g_bandList[g_bandIndex].minimumFreq,
            g_bandList[g_bandIndex].maximumFreq,
            g_bandList[g_bandIndex].currentFreq,
            g_tabStepFM[g_bandList[g_bandIndex].currentStepIdx]);
        g_si4735.setSeekFmLimits(g_bandList[g_bandIndex].minimumFreq, g_bandList[g_bandIndex].maximumFreq);
        g_si4735.setSeekFmSpacing(1);
        g_ssbLoaded = false;
#if USE_RDS
        setRDSConfig(g_Settings[SettingsIndex::RDSError].param);
#endif
        g_si4735.setFifoCount(1);
        g_bwIndexFM = g_bandList[g_bandIndex].bandwidthIdx;
        g_si4735.setFmBandwidth(g_bwIndexFM);
        g_si4735.setFMDeEmphasis(g_Settings[SettingsIndex::DeEmp].param == 0 ? 1 : 2);
    }
    else
    {
        uint16_t minFreq = g_bandList[g_bandIndex].minimumFreq;
        uint16_t maxFreq = g_bandList[g_bandIndex].maximumFreq;
        if (g_bandIndex == SW_BAND_TYPE)
        {
            minFreq = SW_LIMIT_LOW;
            maxFreq = SW_LIMIT_HIGH;
        }

        if (g_ssbLoaded)
        {
            g_currentBFO = 0;
            if (extraSSBReset)
                loadSSBPatch();

            //Call this before to call crazy volume after AM when SVC is off
            g_si4735.setSSBAutomaticVolumeControl(g_Settings[SettingsIndex::SVC].param);
            g_si4735.setSSB(minFreq,
                maxFreq,
                g_bandList[g_bandIndex].currentFreq,
                g_bandList[g_bandIndex].currentStepIdx >= g_amTotalSteps ? 0 : g_tabStep[g_bandList[g_bandIndex].currentStepIdx],
                g_currentMode == CW ? g_Settings[SettingsIndex::CWSwitch].param + 1 : g_currentMode);
            updateSSBCutoffFilter();
            g_si4735.setSSBAutomaticVolumeControl(g_Settings[SettingsIndex::SVC].param);
            g_si4735.setSSBDspAfc(g_Settings[SettingsIndex::Sync].param == 1 ? 0 : 1);
            g_si4735.setSSBAvcDivider(g_Settings[SettingsIndex::Sync].param == 0 ? 0 : 3); //Set Sync mode
            g_si4735.setAmSoftMuteMaxAttenuation(g_Settings[SettingsIndex::SoftMute].param);
            g_si4735.setSSBAudioBandwidth(g_bandwidthSSB[activeSSBBandwidth()].idx);
            updateBFO();
            g_si4735.setSSBSoftMute(g_Settings[SettingsIndex::SSM].param);
        }
        else
        {
            g_currentMode = AM;
            g_si4735.setAM(minFreq,
                maxFreq,
                g_bandList[g_bandIndex].currentFreq,
                g_bandList[g_bandIndex].currentStepIdx >= g_amTotalSteps ? 0 : g_tabStep[g_bandList[g_bandIndex].currentStepIdx]);
            g_si4735.setAmSoftMuteMaxAttenuation(g_Settings[SettingsIndex::SoftMute].param);
            g_bwIndexAM = g_bandList[g_bandIndex].bandwidthIdx;
            g_si4735.setBandwidth(g_bandwidthAM[g_bwIndexAM].idx, 1);
        }

        g_si4735.setAvcAmMaxGain(g_Settings[SettingsIndex::AutoVolControl].param);
        g_si4735.setSeekAmLimits(minFreq, maxFreq);
        g_si4735.setSeekAmSpacing((g_bandList[g_bandIndex].currentStepIdx >= g_amTotalSteps) ? 1 : g_tabStep[g_bandList[g_bandIndex].currentStepIdx]);
    }

    //After the mode switch, otherwise FM->SW sends a wrong antenna capacitor value
    g_si4735.setTuneFrequencyAntennaCapacitor(uint16_t(g_bandIndex == SW_BAND_TYPE));
    agcSetFunc(); //Applies to FM too
    applySound();
    cwReset();

    g_currentFrequency = g_bandList[g_bandIndex].currentFreq;
    if (g_currentMode == FM)
        g_FMStepIndex = g_bandList[g_bandIndex].currentStepIdx;
    else
        g_stepIndex = g_bandList[g_bandIndex].currentStepIdx;

    if ((g_bandIndex == LW_BAND_TYPE || g_bandIndex == MW_BAND_TYPE)
        && g_stepIndex > g_amTotalStepsSSB)
        g_stepIndex = g_amTotalStepsSSB;

    if (!g_settingsActive)
        showStatus(true);
    resetEepromDelay();
}

//Step value regulation
void doStep(int8_t v)
{
    if (g_currentMode == FM)
    {
        g_FMStepIndex = (v == 1) ? g_FMStepIndex + 1 : g_FMStepIndex - 1;
        if (g_FMStepIndex > g_lastStepFM)
            g_FMStepIndex = 0;
        else if (g_FMStepIndex < 0)
            g_FMStepIndex = g_lastStepFM;

        g_si4735.setFrequencyStep(g_tabStepFM[g_FMStepIndex]);
        g_bandList[g_bandIndex].currentStepIdx = g_FMStepIndex;
        g_si4735.setSeekFmSpacing(1);
        showStep();
    }
    else
    {
        g_stepIndex = (v == 1) ? g_stepIndex + 1 : g_stepIndex - 1;
        if (g_stepIndex > getLastStep())
            g_stepIndex = 0;
        else if (g_stepIndex < 0)
            g_stepIndex = getLastStep();

        //SSB Step limit
        else if (isSSB() && g_stepIndex >= g_amTotalStepsSSB && g_stepIndex < g_amTotalSteps)
            g_stepIndex = v == 1 ? g_amTotalSteps : g_amTotalStepsSSB - 1;
        
        //LW/MW Step limit
        else if ((g_bandIndex == LW_BAND_TYPE || g_bandIndex == MW_BAND_TYPE)
            && v == 1 && g_stepIndex > g_amTotalStepsSSB && g_stepIndex < g_amTotalSteps)
            g_stepIndex = g_amTotalSteps;
        else if ((g_bandIndex == LW_BAND_TYPE || g_bandIndex == MW_BAND_TYPE)
            && v != 1 && g_stepIndex > g_amTotalStepsSSB && g_stepIndex < g_amTotalSteps)
            g_stepIndex = g_amTotalStepsSSB;

        if (!isSSB() || isSSB() && g_stepIndex < g_amTotalSteps)
        {
            g_si4735.setFrequencyStep(g_tabStep[g_stepIndex]);
            g_bandList[g_bandIndex].currentStepIdx = g_stepIndex;
        }

        if (!isSSB())
            g_si4735.setSeekAmSpacing((g_bandList[g_bandIndex].currentStepIdx >= g_amTotalSteps) ? 1 : g_tabStep[g_bandList[g_bandIndex].currentStepIdx]);
        showStep();
    }
}

void updateBFO()
{
    //Actually to move frequency forward you need to move BFO backwards, so just * -1
    g_si4735.setSSBBfo((g_currentBFO + (g_Settings[SettingsIndex::BFO].param * 10)) * -1);
}

//Volume control
void doVolume(int8_t v)
{
    if (g_muteVolume)
    {
        g_si4735.setVolume(g_muteVolume);
        g_muteVolume = 0;
    }
    else
    {
        if (v == 1)
            g_si4735.volumeUp();
        else
            g_si4735.volumeDown();
    }
    showVolume();
}

//Helps to save more flash image size
void doSwitchLogic(int8_t& param, int8_t low, int8_t high, int8_t step)
{
    param += step;
    if (param < low)
        param = high;
    else if (param > high)
        param = low;
}

void agcSetFunc()
{
    uint8_t att = g_Settings[SettingsIndex::ATT].param;
    if (att > maxAttenuation())
        att = maxAttenuation();
    uint8_t disableAgc = att > 0;
    uint8_t agcNdx;
    if (att > 1) 
        agcNdx = att - 1;
    else
        agcNdx = 0;
    g_si4735.setAutomaticGainControl(disableAgc, agcNdx);
}

//Highest ATT value the chip accepts in the current mode
uint8_t maxAttenuation()
{
    return g_currentMode == FM ? 27 : 37;
}

//Gain slider: right end of the bar is AUTO (AGC), left is maximum attenuation
void showGain()
{
    uint8_t maxAtt = maxAttenuation();
    int8_t att = g_Settings[SettingsIndex::ATT].param;
    if (att > maxAtt)
        att = maxAtt;
    uint8_t level = att ? maxAtt - att : maxAtt;

    char buf[17];
    uint8_t bars = uint16_t(level) * 16 / maxAtt;
    for (uint8_t i = 0; i < 16; i++)
        buf[i] = i < bars ? '|' : '.';
    buf[16] = 0;
    oledPrint(buf, 0, 1, DEFAULT_FONT);

    if (att)
        convertToChar(buf, level, 3);
    else
        strcpy(buf, "AUT");
    oledPrint(buf, 52, 2, DEFAULT_FONT);
}

void doGain(int8_t v)
{
    int8_t maxAtt = maxAttenuation();
    int8_t att = g_Settings[SettingsIndex::ATT].param;
    if (att > maxAtt)
        att = maxAtt;
    int8_t level = (att ? maxAtt - att : maxAtt) + v;
    if (level < 0)
        level = 0;
    else if (level > maxAtt)
        level = maxAtt;
    g_Settings[SettingsIndex::ATT].param = level == maxAtt ? 0 : maxAtt - level;
    agcSetFunc();
    showGain();
}

void toggleGain()
{
    g_gainOpen = !g_gainOpen;
    if (g_gainOpen)
        switchCommand(NULL, NULL);
    oled.clear();
    if (g_gainOpen)
    {
        oledPrint("    RF GAIN     ", 0, 0, DEFAULT_FONT, true);
        showGain();
    }
    else
    {
        saveAllReceiverInformation();
        g_cwShown = false;
        showStatus();
    }
}

//Settings: Attenuation
void doAttenuation(int8_t v)
{
    doSwitchLogic(g_Settings[SettingsIndex::ATT].param, 0, 37, v);
    agcSetFunc();
}

//Settings: Soft Mute
void doSoftMute(int8_t v)
{
    doSwitchLogic(g_Settings[SettingsIndex::SoftMute].param, 0, 32, v);

    if (g_currentMode != FM)
        applySound();
}

//Settings: Brightness
void doBrightness(int8_t v)
{
    doSwitchLogic(g_Settings[SettingsIndex::Brightness].param, 5, 125, v);
    oled.setContrast(uint8_t(g_Settings[SettingsIndex::Brightness].param) * 2);
}

//Settings: SSB AVC Switch
void doSSBAVC(int8_t v = 0)
{
    doSwitchLogic(g_Settings[SettingsIndex::SVC].param, 0, 1, v);

    if (isSSB())
    {
        g_si4735.setSSBAutomaticVolumeControl(g_Settings[SettingsIndex::SVC].param);
        applyBandConfiguration(true);
    }
}

//Settings: Automatic Volume Control
void doAvc(int8_t v)
{
    doSwitchLogic(g_Settings[SettingsIndex::AutoVolControl].param, 12, 90, v);

    if (g_currentMode != FM)
        g_si4735.setAvcAmMaxGain(g_Settings[SettingsIndex::AutoVolControl].param);
}

//Settings: Sync switch
void doSync(int8_t v = 0)
{
    doSwitchLogic(g_Settings[SettingsIndex::Sync].param, 0, 1, v);

    if (isSSB())
    {
        g_si4735.setSSBDspAfc(g_Settings[SettingsIndex::Sync].param == 1 ? 0 : 1);
        g_si4735.setSSBAvcDivider(g_Settings[SettingsIndex::Sync].param == 0 ? 0 : 3); //Set Sync mode
        applyBandConfiguration(true);
    }
}

//Settings: FM DeEmp switch (50 or 75)
void doDeEmp(int8_t v = 0)
{
    doSwitchLogic(g_Settings[SettingsIndex::DeEmp].param, 0, 1, v);

    if (g_currentMode == FM)
        g_si4735.setFMDeEmphasis(g_Settings[SettingsIndex::DeEmp].param == 0 ? 1 : 2);
    applySound();
}

//Settings: SW Units
void doSWUnits(int8_t v = 0)
{
    doSwitchLogic(g_Settings[SettingsIndex::SWUnits].param, 0, 1, v);
}

//Settings: SW Units
void doSSBSoftMuteMode(int8_t v = 0)
{
    doSwitchLogic(g_Settings[SettingsIndex::SSM].param, 0, 1, v);

    if (isSSB())
        g_si4735.setSSBSoftMute(g_Settings[SettingsIndex::SSM].param);
}

//Settings: SSB Cutoff filter
void doCutoffFilter(int8_t v)
{
    doSwitchLogic(g_Settings[SettingsIndex::CutoffFilter].param, 0, 2, v);

    if (isSSB())
        updateSSBCutoffFilter();
    applySound();
}

//Settings: CPU Frequency divider
void doCPUSpeed(int8_t v = 0)
{
    doSwitchLogic(g_Settings[SettingsIndex::CPUSpeed].param, 0, 1, v);

    noInterrupts();
    CLKPR = 0x80;
    CLKPR = g_Settings[SettingsIndex::CPUSpeed].param;
    interrupts();
}

//Settings: BFO Offset calibration
void doBFOCalibration(int8_t v)
{
    doSwitchLogic(g_Settings[SettingsIndex::BFO].param, -60, 60, v);

    if (isSSB())
    {
        updateBFO();
    }
}

//Settings: Tune Frequency Antenna Capacitor
void doUnitsSwitch(int8_t v)
{
    doSwitchLogic(g_Settings[SettingsIndex::UnitsSwitch].param, 0, 1, v);
}

//Settings: Scan button switch
void doScanSwitch(int8_t v = 0)
{
    doSwitchLogic(g_Settings[SettingsIndex::ScanSwitch].param, 0, 1, v);
}

//Settings: CW mode switch
void doCWSwitch(int8_t v = 0)
{
    doSwitchLogic(g_Settings[SettingsIndex::CWSwitch].param, 0, 1, v);

    if (g_currentMode == CW)
        applyBandConfiguration(true);
}

#if USE_RDS
//Settings: RDS Error Level
void doRDSErrorLevel(int8_t v)
{
    doSwitchLogic(g_Settings[SettingsIndex::RDSError].param, 0, 3, v);

    if (g_currentMode == FM)
        setRDSConfig(g_Settings[SettingsIndex::RDSError].param);
}


void doRDS()
{
    g_rdsOn = !g_rdsOn;
    g_sMeterOn = false;
    updateLowerDisplayLine();
}
#endif

//Prevents repeatable code for flash image size saving
void doBandwidthLogic(int8_t& bwIndex, uint8_t upperLimit, uint8_t v)
{
    doSwitchLogic(bwIndex, 0, upperLimit, v);
    g_bandList[g_bandIndex].bandwidthIdx = bwIndex;
}

//Bandwidth regulation logic
void doBandwidth(uint8_t v)
{
    if (isSSB())
    {
        int8_t& bw = activeSSBBandwidth();
        doSwitchLogic(bw, 0, g_bwSSBMaxIdx, v);
        applySound();
    }
    else if (g_currentMode == AM)
    {
        doBandwidthLogic(g_bwIndexAM, g_maxFilterAM, v);
        g_bandList[g_bandIndex].bandwidthIdx = g_bwIndexAM;
        applySound();
    }
    else
    {
        doBandwidthLogic(g_bwIndexFM, 4, v);
        g_bandList[g_bandIndex].bandwidthIdx = g_bwIndexFM;
        g_si4735.setFmBandwidth(g_bwIndexFM);
    }
    showBandwidth();
}

void switchCommand(bool* b, void (*showFunction)())
{
    static bool* prev = NULL;
    static void (*prevFunc)() = NULL;

    if (!b)
    {
        if (prev)
        {
            *prev = false;
            if (prevFunc)
                prevFunc();
            g_lastAdjustmentTime = 0;
            prev = NULL;
        }
        return;
    }

    bool last = *b;
    prev = b;
    prevFunc = showFunction;

    if (*b == false)
    {
        g_cmdVolume = false;
        g_cmdStep = false;
        g_cmdBw = false;
        g_cmdBand = false;
        g_lastAdjustmentTime = millis();
        showVolume();
        showStep();
        showBandwidth();
        showModulation();
    }
    else
        g_lastAdjustmentTime = 0;

    *b = !last;

    if (showFunction)
        showFunction();
}

bool clampSSBBand()
{
    uint16_t freq = g_currentFrequency + (g_currentBFO / 1000);
    auto bfoReset = [&]()
    {
        g_currentBFO = 0;
        updateBFO();
        showFrequency(true);
        showModulation();
    };

    bool upd = false;
    if (freq > g_bandList[g_bandIndex].maximumFreq)
    {
        g_currentFrequency = g_bandList[g_bandIndex].minimumFreq;
        upd = true;
    }
    else if (freq < g_bandList[g_bandIndex].minimumFreq)
    {
        g_currentFrequency = g_bandList[g_bandIndex].maximumFreq;
        upd = true;
    }

    if (upd)
    {
        g_bandList[g_bandIndex].currentFreq = g_currentFrequency;
        g_si4735.setFrequency(g_currentFrequency);
        bfoReset();
        return true;
    }

    return false;
}

void doFrequencyTune()
{
    g_seekDirection = g_encoderCount == 1 ? 1 : 0;

    //Update frequency
    g_previousFrequency = g_currentFrequency; //Force EEPROM update
    if (g_currentMode == FM)
    {
        g_currentFrequency += g_tabStepFM[g_FMStepIndex] * g_encoderCount; //g_si4735.getFrequency() is too slow
#if USE_RDS
        if (g_displayRDS)
            oledPrint(_literal_EmptyLine, 0, 2, DEFAULT_FONT);
#endif
    }
    else
        g_currentFrequency += g_tabStep[g_stepIndex] * g_encoderCount;
    uint16_t bMin = g_bandList[g_bandIndex].minimumFreq, bMax = g_bandList[g_bandIndex].maximumFreq;

    //Special logic for fast and responsive frequency surfing
    if (g_currentFrequency > bMax)
        g_currentFrequency = bMin;
    else if (g_currentFrequency < bMin)
        g_currentFrequency = bMax;

    g_bandList[g_bandIndex].currentFreq = g_currentFrequency;
    g_processFreqChange = true;
    g_lastFreqChange = millis();

    showFrequency();
}

void resetLowerLine()
{
    if (g_sMeterOn || g_displayRDS)
    {
        g_sMeterOn = false;
        g_displayRDS = false;
        updateLowerDisplayLine();
    }
}

//Special feature to make SSB feel like on expensive TECSUN receivers
//BFO is now part of main frequency in SSB mode
void doFrequencyTuneSSB()
{
    const int BFOMax = 16000;
    int step = g_encoderCount == 1 ? getSteps() : getSteps() * -1;
    int newBFO = g_currentBFO + step;
    int redundant = 0;

    if (newBFO > BFOMax)
    {
        redundant = (newBFO / BFOMax) * BFOMax;
        g_currentFrequency += redundant / 1000;
        newBFO -= redundant;
    }
    else if (newBFO < -BFOMax)
    {
        redundant = ((abs(newBFO) / BFOMax) * BFOMax);
        g_currentFrequency -= redundant / 1000;
        newBFO += redundant;
    }

    g_currentBFO = newBFO;
    updateBFO();

    if (redundant != 0)
    {
        g_si4735.setFrequency(g_currentFrequency);
        agcSetFunc();
        g_currentFrequency = g_si4735.getFrequency();
        g_bandList[g_bandIndex].currentFreq = g_currentFrequency;
    }

    g_bandList[g_bandIndex].currentFreq = g_currentFrequency + (g_currentBFO / 1000);
    g_lastFreqChange = millis();
    g_previousFrequency = 0; //Force the fucking EEPROM update
    if (!clampSSBBand())
        showFrequency();
}

void loop()
{
    clockTask();
    uint8_t x;
    bool skipButtonEvents = false;
    bool frequencyRecentlyUpdated = millis() - g_lastFreqChange < 70;

    //Faster frequency tune
    if (g_processFreqChange && !isSSB())
    {
        if (!frequencyRecentlyUpdated && g_encoderCount == 0)
        {
            g_si4735.setFrequency(g_currentFrequency);
            g_processFreqChange = false;
        }
        else if (frequencyRecentlyUpdated && g_encoderCount != 0)
        {
            doFrequencyTune();
            g_encoderCount = 0;
            return;
        }
    }
    
    if (g_gainOpen)
    {
        if (g_encoderCount)
        {
            doGain(g_encoderCount);
            g_encoderCount = 0;
        }
        uint8_t agc = btn_AGC.checkEvent();
        uint8_t enc = btn_Encoder.checkEvent();
        if (agc == BUTTONEVENT_SHORTPRESS || enc == BUTTONEVENT_SHORTPRESS)
            toggleGain();
        return;
    }

    if (squelchMenu())
        return;

    squelchTask();
    cwTask();
#if USE_RDS
    if (millis() - g_lastFreqChange >= 300)
        showRDS();
#endif

    if (millis() - g_lastFreqChange >= 1000)
    {
        if (g_sMeterOn && !g_settingsActive)
            showSMeter();

        showCharge(false);
    }

    if (g_lastAdjustmentTime != 0 && millis() - g_lastAdjustmentTime > ADJUSTMENT_ACTIVE_TIMEOUT)
        switchCommand(NULL, NULL);

    //Encoder rotation check
    if (g_encoderCount != 0)
    {
        if (g_lastAdjustmentTime != 0)
            g_lastAdjustmentTime = millis();

        if (isSSB())
        {
            doFrequencyTuneSSB();
            skipButtonEvents = true;
        }
        else
        {
            doFrequencyTune();
            skipButtonEvents = true;
        }
        g_encoderCount = 0;
        resetEepromDelay();
    }

    if (skipButtonEvents)
        goto saveAttempt;

    //Command-checkers
    if (BUTTONEVENT_SHORTPRESS == btn_Bandwidth.checkEvent(simpleEvent))
    {
        doBandwidth(1);
        resetEepromDelay();
    }
    //Click or hold BAND+ / BAND- to change band
    if (BUTTONEVENT_SHORTPRESS == btn_BandUp.checkEvent(bandEvent))
    {
        resetLowerLine();
        bandSwitch(true);
    }
    if (BUTTONEVENT_SHORTPRESS == btn_BandDn.checkEvent(bandEvent))
    {
        resetLowerLine();
        bandSwitch(false);
    }
    if (BUTTONEVENT_SHORTPRESS == btn_VolumeUp.checkEvent(volumeEvent))
        doVolume(1);
    if (BUTTONEVENT_SHORTPRESS == btn_VolumeDn.checkEvent(volumeEvent))
        doVolume(-1);
    //Knob click: switch between RadioText and station name
    if (BUTTONEVENT_SHORTPRESS == btn_Encoder.checkEvent(simpleEvent) && g_displayRDS)
        g_rdsSwitchPressed = true;
    if (g_cmdStep && millis() - g_stepShown > 1500)
    {
        g_cmdStep = false;
        showStep();
    }

    uint8_t agcPress = btn_AGC.checkEvent();
    if (BUTTONEVENT_SHORTPRESS == agcPress)
    {
        g_displayOn = !g_displayOn;
        if (g_displayOn)
            oled.on();
        else
            oled.off();
    }
    else if (BUTTONEVENT_FIRSTLONGPRESS == agcPress && !g_settingsActive)
    {
        g_displayOn = true;
        oled.on();
        toggleGain();
    }
    uint8_t stepPress = btn_Step.checkEvent();
    if (BUTTONEVENT_SHORTPRESS == stepPress)
    {
        resetLowerLine();
        g_cmdStep = true;
        g_stepShown = millis();
        doStep(1);
        resetEepromDelay();
    }
    if (BUTTONEVENT_LONGPRESSDONE == stepPress)
    {
        if (!g_settingsActive)
        {
            g_sMeterOn = !g_sMeterOn;
            if (g_sMeterOn)
            {
                g_displayRDS = false;
                g_cwShown = false;
                oledPrint(_literal_EmptyLine, 0, 2, DEFAULT_FONT);
                showSMeter();
            }
            else
                updateLowerDisplayLine();
        }
    }
    if (BUTTONEVENT_SHORTPRESS == btn_Mode.checkEvent(simpleEvent))
    {
        if (!g_settingsActive)
        {
            if (g_currentMode != FM)
            {
                g_bandList[g_bandIndex].currentFreq = g_currentFrequency;
                g_prevMode = g_currentMode;
                switch (g_currentMode)
                {
                case AM:
                    //Patch Si473x memory every time when enabling SSB
                    loadSSBPatch();
                    g_processFreqChange = false;
                    //Allow pass through

                case LSB:
                    g_currentMode++;
                    g_bandList[g_bandIndex].currentFreq += g_currentBFO / 1000;
                    break;

                case USB:
                    g_currentMode++;
                    g_cmdBw = false;
                    g_bandList[g_bandIndex].currentFreq += g_currentBFO / 1000;
                    break;

                case CW:
                    g_currentMode = AM;
                    g_ssbLoaded = false;
                    if (g_stepIndex >= g_amTotalSteps)
                        g_stepIndex = 0;

                    g_currentFrequency += (g_currentBFO / 1000);
                    break;
                }

                g_bandList[g_bandIndex].currentStepIdx = g_stepIndex;
                applyBandConfiguration();
            }
#if USE_RDS
            else
                doRDS();
#endif
        }
    }

saveAttempt:
    if (g_currentFrequency != g_previousFrequency)
    {
        if ((millis() - g_storeTime) > STORE_TIME)
        {
            saveAllReceiverInformation();
            g_storeTime = millis();
            g_previousFrequency = g_currentFrequency;
        }
    }
}
int main(void)
{
    init();
    setup();
    while(1)
        loop();
    return 0;
}
