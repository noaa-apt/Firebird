# Firebird Firmware for ATS-20 DSP Receiver

## Basic description
This is advanced firmware for **ATS-20** that is working on **Arduino Nano** and **Si473x** DSP receiver chip.
Firebird is created by [NikolaiRX](https://youtube.com/@NikolaiRX), and the help of [noaa-apt](https://github.com/noaa-apt). based on **PU2CLR** firmware and inspired by **swling.ru** firmware with closed source, Firebird is forked from Goshante.


**Latest version:** v13 (12.25.2026)

**Download binary .hex link:** [>>> Click here <<<](https://furpri.de/src/firebirdv13.hex)


<p align="center">
    <img src="https://furpri.de/src/ats.jpg" alt="Icon" />
</p>

# Features

 - Fully **reworked RDS**. If you noticed on Factory Firmware, RDS Test jumbles up a ton.
 - **LW** Band: From **153** KHz to **520** KHz 
 - **MW** Band: From **520** to **1710** KHz
 - **SW** Band: From **1710** to **30000** KHz (With a lot of sub-bands)
 - **FM** Band: From **64** to **108** MHz.
 - **Dynamic RDS** for **FM** radio stations with an option to switch RDS information lines (Displays UP to 16 characters).
 - Added **CW modulation**.
 - Added UTC Clock & Clock Settings
 - Fixed some bugs

 If you want to add something new you can try it yourself. All source code is available and present in this repository.

 # How to flash it on my receiver?
You can use any software capable of flashing a .hex firmware file to Arduino. You will only need a Micro USB cable and a **USB UART driver** (most likely, it will be the driver for the **CH341** controller). I recommend using **AVRDUDESS** if you are on Windows. It's a simple tool with a GUI that can dump and flash firmware files onto Atmel microcontrollers (Arduino). 

**There are two types of ATS-20 receivers**: Those on **Arduino Nano** and those on **Arduino Uno**. They are quite easy to distinguish. You need to disassemble and look. The ones on Nano have the Arduino soldered as a separate board onto the main board. If inside there isn't a soldered board and the ATMega368 chip is directly soldered with all components on one board, then you have the Uno revision. This is important to know before flashing. 

You need to select from the **Presets** section either **"Arduino Nano (ATmega328P)"** or **"Arduino Uno (ATmega328P)"**, then select your actual **COM port** and in the **"Flash"** section specify **the path to the .hex firmware file**. Choose the **Write** mode and press the **Go** button next to it. After this, the flashing will start.

Alternatively, you can compile the firmware yourself from the sources that are in this repository. I use Visual Studio 2022 with the VSMicro extension, which uses Arduino IDE 1.8. You can simply use Arduino IDE, compile the sketch yourself, and upload it to the controller directly from the IDE.

## My receiver fails to flash, what should I do?
This can happen if you're flashing through a USB port that's not capable of supplying sufficient current to power the controller along with the entire device. If you turn on the receiver before connecting it to the PC and connect it to a **USB 3.0 port**, your chances of success will be much higher. Yes, the receiver does not use USB 3.0, it has version 2.0, but the third version ports can supply **more current**. And if it still doesn't help, try to reflash the receiver through the Arduino IDE with a **dummy firmware** (empty programm), build an empty new project without any logic, and flash it into the receiver. If you flashing Arduino Nano version make sure you selected **"Old Bootloader"** board version. After that, try to flash the actual firmware into it again.

# User manual
**ATTENTION:** After flashing it's strongly **recommended to reset EEPROM memory**. To do this just hold the **Encoder Button** while turning receiver on.

# WARNING.

Firebird is extremely __EXPERIMENTAL.__ SOME parts may break and will hopefully fixed in the next version.

See full [Downloads Page](https://ssb.surf/ats), for More Information.
