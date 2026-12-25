#pragma once
// Boot screens (hold BW for info, hold STEP for the clock setup) and the clock.
// !!! time only advances while powered !!!

#define EEPROM_CLOCK_ADDRESS 990   //hour, minute, 12h flag

static uint8_t g_hour, g_minute, g_clock12;
static uint32_t g_minuteStart;

void loadClock()
{
    g_hour = EEPROM.read(EEPROM_CLOCK_ADDRESS);
    g_minute = EEPROM.read(EEPROM_CLOCK_ADDRESS + 1);
    g_clock12 = EEPROM.read(EEPROM_CLOCK_ADDRESS + 2);
    if (g_hour > 23 || g_minute > 59 || g_clock12 > 1)
    {
        g_hour = 12;
        g_minute = 0;
        g_clock12 = 1;
    }
}

static void saveClock()
{
    EEPROM.update(EEPROM_CLOCK_ADDRESS, g_hour);
    EEPROM.update(EEPROM_CLOCK_ADDRESS + 1, g_minute);
    EEPROM.update(EEPROM_CLOCK_ADDRESS + 2, g_clock12);
}

static void twoDigits(char* p, uint8_t v)
{
    p[0] = '0' + v / 10;
    p[1] = '0' + v % 10;
}

static uint8_t hour12()
{
    uint8_t h = g_hour % 12;
    return h ? h : 12;
}

//Bottom line, every band except FM
void clockDraw()
{
    if (g_gainOpen || g_sqMenu)
        return;

    char buf[10] = "         ";
    if (g_currentMode != FM)
    {
        twoDigits(buf, g_hour);
        buf[2] = ':';
        twoDigits(buf + 3, g_minute);
        memcpy(buf + 6, "UTC", 3);
    }
    oledPrint(buf, 37, 3, DEFAULT_FONT);
}

void clockTask()
{
    if (millis() - g_minuteStart < 60000)
        return;
    g_minuteStart += 60000;

    if (++g_minute > 59)
    {
        g_minute = 0;
        if (++g_hour > 23)
            g_hour = 0;
    }
    if (g_minute % 10 == 0) //Not every minute, to spare the EEPROM
        saveClock();
    clockDraw();
}

//1 = VOL+, -1 = VOL-, 0 = nothing
static int8_t volumeDirection()
{
    uint8_t up = btn_VolumeUp.checkEvent();
    uint8_t dn = btn_VolumeDn.checkEvent();
    if (up == BUTTONEVENT_SHORTPRESS || BUTTONEVENT_ISLONGPRESS(up))
        return 1;
    if (dn == BUTTONEVENT_SHORTPRESS || BUTTONEVENT_ISLONGPRESS(dn))
        return -1;
    return 0;
}

static void waitRelease()
{
    //BW, STEP and the knob must all be up
    while (!(PIND & (1 << BANDWIDTH_BUTTON)) || !(PINB & (1 << (STEP_BUTTON - 8)))
        || !(PINC & (1 << (ENCODER_BUTTON - 14))))
        ;
    delay(50);
    g_encoderCount = 0;
}

static bool knobClicked()
{
    return btn_Encoder.checkEvent() == BUTTONEVENT_SHORTPRESS;
}

void clockSetup()
{
    g_clock12 = 0;
    bool draw = true;
    waitRelease();
    while (!knobClicked())
    {
        int8_t dir = volumeDirection();
        if (g_encoderCount || dir)
        {
            g_hour = (g_hour + 24 + g_encoderCount) % 24;
            g_minute = (g_minute + 60 + dir) % 60;
            g_encoderCount = 0;
            draw = true;
        }
        if (!draw)
            continue;
        draw = false;
        char buf[10] = "00:00 UTC";
        twoDigits(buf, g_hour);
        twoDigits(buf + 3, g_minute);
        oledPrint(buf, 37, 1, DEFAULT_FONT);
    }
    saveClock();
    g_minuteStart = millis();
    waitRelease();
}

//Lines are at most 21 characters
static const char infoText[] PROGMEM =
    "Firebird Firmware\0"
    "Web: ssb.surf/ats\0"
    "Mod by: NikolaiRX\0"
    "Base: ATS_EX 1.18\0"
    "Base by: Goshante\0"
    "DSP: Si473x\0"
    "MCU: ATmega328P\0"
    "\x01\0"                  //Battery, filled in live
    "LW 153-520 kHz\0"
    "MW 520-1710 kHz\0"
    "SW 1.71-30 MHz\0"
    "FM 64-108 MHz\0"
    "Hold AGC: gain\0"
    "Hold VOL+ -: squelch\0"
    "Boot+BW: this info\0"
    "Boot+STEP: clock\0"
    "Boot+knob: RESET\0"
    "Click knob to exit\0";
#define INFO_LINES 18

void infoScreen()
{
    int8_t top = 0;
    bool draw = true;
    waitRelease();

    while (!knobClicked())
    {
        if (g_encoderCount)
        {
            top += g_encoderCount;
            g_encoderCount = 0;
            if (top < 0)
                top = 0;
            else if (top > INFO_LINES - 4)
                top = INFO_LINES - 4;
            draw = true;
        }

        if (!draw)
            continue;
        draw = false;

        PGM_P p = infoText;
        for (uint8_t i = 0; i < top; i++)
            p += strlen_P(p) + 1;

        for (uint8_t row = 0; row < 4; row++)
        {
            char line[22];
            memset(line, ' ', 21);
            line[21] = 0;
            uint8_t len = strlen_P(p);
            memcpy_P(line, p, len);
            p += len + 1;

            if (line[0] == 1)
            {
                memcpy_P(line, PSTR("Battery: no sensor"), 18);
                if (g_voltagePinConnnected)
                {
                    //496 = 3.2 V (empty), 643 = 4.15 V (full)
                    int sample = analogRead(BATTERY_VOLTAGE_PIN);
                    uint8_t pct = sample <= 496 ? 0 : sample >= 643 ? 100 : uint8_t(sample - 496) * 100U / 147;
                    memset(line + 9, ' ', 9);
                    convertToChar(line + 9, pct, 3);
                    line[12] = '%';
                }
            }
            oledPrint(line, 0, row, DEFAULT_FONT);
        }
    }
    waitRelease();
}
