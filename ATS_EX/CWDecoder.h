#pragma once
// CW decoder by NikolaiRX on YouTube, Help of noaa-apt and Published to FP Systems.
// The ATS-20 does not wire receiver audio to the ATmega, so keying is
// detected from the Si473x signal strength RSSI reading.

void updateLowerDisplayLine();
bool g_cwShown = false;          //True while the decoder owns the bottom line

static uint32_t cwEdge;          //Time of last key up/down
static uint16_t cwDot = 100;     //Estimated dot length, ms so 100 ms = 12 WPM
static uint8_t cwLow, cwHigh;    //Tracked noise floor and signal peak
static uint8_t cwCode = 1;       //Leading 1, then 0 = dit, 1 = dah
static uint8_t cwCol, cwCount, cwChange;
static bool cwKey, cwSpaced = true;
static uint32_t cwChangeStart;

//Binary tree of Morse characters, index = cwCode
const char cwTable[] PROGMEM =
    "##ETIANMSURWDKGOHVF#L#PJBXCYZQ##54#3###2#######16=/#####7###8#90";

void cwReset()
{
    cwLow = 127;
    cwHigh = 0;
    cwCode = 1;
    cwKey = false;
    cwSpaced = true;
}

static void cwPut(char c)
{
    if (cwCol >= 16)
    {
        oledPrint(_literal_EmptyLine, 0, 2, DEFAULT_FONT);
        cwCol = 0;
    }
    char s[2] = { c, 0 };
    oledPrint(s, cwCol * 6, 2, DEFAULT_FONT);
    cwCol++;
}

void cwTask()
{
    static uint32_t lastSample;

    bool active = g_currentMode == CW && !g_settingsActive && !g_sMeterOn
        && !g_cmdStep && !g_cmdBand && g_displayOn;
    if (active != g_cwShown)
    {
        g_cwShown = active;
        if (active)
        {
            oledPrint(_literal_EmptyLine, 0, 2, DEFAULT_FONT);
            cwCol = 0;
            cwReset();
        }
        else if (!g_settingsActive && !g_sMeterOn)
            updateLowerDisplayLine();
    }

    uint32_t now = millis();
    if (!active || now - lastSample < 8)
        return;
    lastSample = now;

    if (now - g_lastFreqChange < 250) //Tuning: levels are no longer valid
    {
        cwReset();
        cwEdge = now;
        return;
    }

    g_si4735.getCurrentReceivedSignalQuality();
    uint8_t rssi = g_si4735.getCurrentRSSI();

    //Follow fading: floor creeps up, peak decays
    cwCount++;
    if (rssi < cwLow)
        cwLow = rssi;
    else if (!(cwCount & 63))
        cwLow++;
    if (rssi > cwHigh)
        cwHigh = rssi;
    else if (!(cwCount & 15) && cwHigh > rssi)
        cwHigh--;

    //Only listen when the keying stands well clear of the noise
    uint8_t range = cwHigh > cwLow ? cwHigh - cwLow : 0;
    //Key down above 5/8 of the range, key up below 3/8
    bool down = range >= 10 && rssi > cwLow + uint16_t(range) * (cwKey ? 3 : 5) / 8;

    //Noise blanker: a new state must last 1/6 dot plus 4 ms before it counts.
    //Times are taken from when the change started.
    if (down == cwKey)
        cwChange = 0;
    else if (!cwChange)
    {
        cwChange = 1;
        cwChangeStart = now;
    }
    else if (now - cwChangeStart >= cwDot / 6u + 4)
    {
        cwChange = 0;
        cwKey = down;
        uint16_t len = cwChangeStart - cwEdge > 2000 ? 2000 : cwChangeStart - cwEdge;
        now = cwChangeStart;
        cwEdge = now;
        if (!down && len >= 30) //Shorter is a static crash
        {
            bool dah = len > cwDot * 2;
            if (len < cwDot / 2)
                cwDot = len;            //Sender is much faster
            else if (len > cwDot * 5)
                cwDot = len / 3;        //Sender is much slower
            else
                cwDot = (cwDot * 3 + (dah ? len / 3 : len)) / 4;
            if (cwDot < 40)
                cwDot = 40;             //30 WPM
            else if (cwDot > 240)
                cwDot = 240;            //5 WPM
            cwCode = cwCode < 128 ? (cwCode << 1) | dah : 255;
            cwSpaced = false;
        }
    }

    if (cwKey)
        return;

    uint32_t gap = now - cwEdge;
    if (cwCode > 1 && gap > cwDot * 2)
    {
        char c = 0;
        if (cwCode < 64)
            c = pgm_read_byte(&cwTable[cwCode]);
        else if (cwCode == 76)
            c = '?';
        else if (cwCode == 85)
            c = '.';
        else if (cwCode == 115)
            c = ',';
        if (c && c != '#') //its like 7am and im writing bullshit comments for no reason i forgot what im writing
            cwPut(c);
        cwCode = 1;
    }
    else if (!cwSpaced && cwCode == 1 && gap > cwDot * 5)
    {
        cwPut(' ');
        cwSpaced = true;
    }
}
//thank fucking god it works
