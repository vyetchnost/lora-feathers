/* Milestone 1: talk to the radio without transmitting.
 * Resets the SX1276, reads RegVersion (expect 0x12) and a few power-on
 * defaults, and prints them once a second. LED 13 blinks fast if the
 * radio answered as expected, slowly if not. */
#include <SPI.h>
#include <lf_radio.h>
#include <lf_hal.h>

#if defined(ARDUINO_AVR_FEATHER32U4) || defined(__AVR_ATmega32U4__)
#define BOARD_NAME "Feather 32u4 RFM95"
#elif defined(ARDUINO_SAMD_FEATHER_M0) || defined(__SAMD21G18A__)
#define BOARD_NAME "Feather M0 RFM95"
#else
#define BOARD_NAME "unknown board"
#endif

static uint8_t version;

static void hex2(uint8_t v)
{
    if (v < 0x10) Serial.print('0');
    Serial.print(v, HEX);
}

void setup()
{
    pinMode(LED_BUILTIN, OUTPUT);
    Serial.begin(115200);
    while (!Serial && millis() < 5000) { }   /* give the host time to open the port */
    version = lf_radio_begin();
}

void loop()
{
    /* Power-on defaults (datasheet table 41): OpMode 0x01 (FSK standby),
     * Frf 0x6C8000 = 434 MHz, PaConfig 0x4F, sync word 0x12 after LoRa. */
    uint8_t opmode = lf_radio_read(REG_OP_MODE);
    uint32_t frf = ((uint32_t)lf_radio_read(REG_FRF_MSB) << 16) |
                   ((uint32_t)lf_radio_read(REG_FRF_MID) << 8) |
                    lf_radio_read(REG_FRF_LSB);

    Serial.print(F(BOARD_NAME " | RegVersion=0x")); hex2(version);
    Serial.print(version == SX1276_VERSION ? F(" (SX1276 ok)") : F(" (UNEXPECTED)"));
    Serial.print(F(" | OpMode=0x")); hex2(opmode);
    Serial.print(F(" | Frf=0x")); Serial.print(frf, HEX);
    Serial.print(F(" (")); Serial.print((float)frf * 32.0f / 524288.0f, 3); Serial.print(F(" MHz)"));
    Serial.print(F(" | DIO0=")); Serial.println(lf_hal_irq_pin());

    int fast = (version == SX1276_VERSION);
    for (int i = 0; i < (fast ? 5 : 1); i++) {
        digitalWrite(LED_BUILTIN, HIGH); delay(fast ? 100 : 500);
        digitalWrite(LED_BUILTIN, LOW);  delay(fast ? 100 : 500);
    }
}
