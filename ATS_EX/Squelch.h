#pragma once
// Squelch and audio filter menu. Youd have to hold VOL+ and VOL- together to open.

#define EEPROM_SQUELCH_ADDRESS 997
#define EEPROM_SOUND_ADDRESS   998

#define SOUND_HP 1
#define SOUND_LP 2
#define SOUND_NR 4

void switchCommand(bool* b, void (*showFunction)());
void updateSSBCutoffFilter();
void showStatus(bool cleanFreq);

static uint8_t g_squelch = 0;           //0 = off, else minimum RSSI (dBuV)
static uint8_t g_sound = SOUND_HP;      //High pass on matches the previous AM audio
static bool g_sqMuted = false;
static bool g_sqMenu = false;
static uint8_t g_sqItem = 0;

void loadSound()
{
    g_squelch = EEPROM.read(EEPROM_SQUELCH_ADDRESS);
    if (g_squelch > 63)
        g_squelch = 0;
    g_sound = EEPROM.read(EEPROM_SOUND_ADDRESS);
    if (g_sound > 7)
        g_sound = SOUND_HP;
}

static void setMute(bool mute)
{
    g_sqMuted = mute;
    g_si4735.setProperty(0x4001, mute ? 3 : 0); //RX_HARD_MUTE
}

//Send the filter settings for the current mode to the radio chip
void applySound()
{
    setMute(false);
    bool hp = g_sound & SOUND_HP;
    bool lp = g_sound & SOUND_LP;
    bool nr = g_sound & SOUND_NR;

    if (g_currentMode == FM)
    {
        g_si4735.setProperty(0x1302, nr ? 30 : 16); //FM soft mute attenuation
        //Low pass On = 75 us de-emphasis (default), Off = 50 us (brighter).
        //The stored bit is inverted so that On is the default.
        g_si4735.setFMDeEmphasis(lp ? 1 : 2);
        return;
    }

    uint8_t softMute = g_Settings[SettingsIndex::SoftMute].param;
    if (nr && softMute < 16)
        softMute = 16;
    g_si4735.setProperty(0x3302, softMute);

    if (g_currentMode == AM)
    {
        g_si4735.setBandwidth(g_bandwidthAM[g_bwIndexAM].idx, hp); //Power line (hum) filter
        g_si4735.setProperty(0x3100, 0); //No low pass in AM
    }
    else
    {
        updateSSBCutoffFilter();
        if (hp)
            g_si4735.setSSBSidebandCutoffFilter(0); //Band pass
        g_si4735.setSSBAudioBandwidth(g_bandwidthSSB[activeSSBBandwidth()].idx);
    }
}

void squelchTask()
{
    static uint32_t last;
    if (millis() - last < 150)
        return;
    last = millis();

    bool mute = false;
    if (g_squelch)
    {
        g_si4735.getCurrentReceivedSignalQuality();
        //2 dB of hysteresis so it does not chatter
        mute = g_si4735.getCurrentRSSI() < g_squelch + (g_sqMuted ? 2 : 0);
    }
    if (mute != g_sqMuted)
        setMute(mute);
}

static void showSquelchMenu()
{
    static const char names[] PROGMEM = "SQUELCH   \0HIGH PASS \0LOW PASS  \0NOISE RED.";
    for (uint8_t row = 0; row < 3; row++)
    {
        uint8_t i = row + (g_sqItem > 2);
        char name[11];
        memcpy_P(name, names + i * 11, 11);
        oledPrint(i == g_sqItem ? ">" : " ", 0, row, DEFAULT_FONT);
        oledPrint(name);

        char val[4] = "Off";
        if (i == 0)
        {
            if (g_squelch)
                convertToChar(val, g_squelch, 3);
        }
        //"--" where the chip has no such filter in this mode
        else if ((i == 1 && g_currentMode == FM) || (i == 2 && g_currentMode != FM))
            strcpy(val, "-- ");
        else if (bool(g_sound & (1 << (i - 1))) != (i == 2))
            strcpy(val, "On ");
        oledPrint(val, 90, row, DEFAULT_FONT);
    }
}

//Returns true while the menu (or the two button press) owns the controls
bool squelchMenu()
{
    static uint32_t comboStart, released;
    static bool waitRelease;
    bool upDown = !(PIND & (1 << VOLUME_BUTTON));
    bool dnDown = !(PIND & (1 << AVC_BUTTON));

    if (!waitRelease && !g_sqMenu && upDown && dnDown && !g_settingsActive && !g_gainOpen)
    {
        waitRelease = true;
        comboStart = millis();
    }

    if (!waitRelease && !g_sqMenu)
        return false;

    uint8_t up = btn_VolumeUp.checkEvent();
    uint8_t dn = btn_VolumeDn.checkEvent();
    uint8_t knob = btn_Encoder.checkEvent();

    if (waitRelease)
    {
        if (upDown && dnDown && !g_sqMenu && millis() - comboStart > 500)
        {
            switchCommand(NULL, NULL);
            g_sqMenu = true;
            g_sqItem = 0;
            g_displayOn = true;
            oled.on();
            oled.clear();
            showSquelchMenu();
        }
        if (upDown || dnDown)
            released = millis();
        else if (millis() - released > 150)
            waitRelease = false;
        g_encoderCount = 0;
        return true;
    }

    squelchTask(); //Hear the effect while adjusting

    if (g_encoderCount)
    {
        g_sqItem = (g_sqItem + g_encoderCount) & 3;
        g_encoderCount = 0;
        showSquelchMenu();
    }

    int8_t dir = 0;
    if (up == BUTTONEVENT_SHORTPRESS || BUTTONEVENT_ISLONGPRESS(up))
        dir = 1;
    else if (dn == BUTTONEVENT_SHORTPRESS || BUTTONEVENT_ISLONGPRESS(dn))
        dir = -1;

    if (dir)
    {
        if (g_sqItem == 0)
        {
            int8_t level = g_squelch + dir;
            if (level >= 0 && level <= 63)
                g_squelch = level;
            EEPROM.update(EEPROM_SQUELCH_ADDRESS, g_squelch);
        }
        else
        {
            uint8_t bit = 1 << (g_sqItem - 1);
            bool set = (dir > 0) != (bit == SOUND_LP);
            g_sound = set ? (g_sound | bit) : (g_sound & ~bit);
            EEPROM.update(EEPROM_SOUND_ADDRESS, g_sound);
            applySound();
        }
        showSquelchMenu();
    }

    if (knob == BUTTONEVENT_SHORTPRESS)
    {
        g_sqMenu = false;
        g_displayRDS = false; //Redraw the bottom line from scratch
        g_cwShown = false;
        oled.clear();
        showStatus(false);
    }
    return true;
}
