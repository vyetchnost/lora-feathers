/* Milestone 2, sender: one LoRa packet every 2 s with the default settings
 * (915 MHz, SF7, 125 kHz, CR 4/5, 5 dBm). The payload is readable text:
 *   "<board> #<n> t=<ms>"
 * Prints each send with its time on air. The LED is on while transmitting. */
#include <SPI.h>
#include <lf_radio.h>
#include <lf_hal.h>
#include <lf_board.h>

static const lf_lora_cfg cfg = LF_LORA_DEFAULT;
static uint32_t n;

void setup()
{
    pinMode(LED_BUILTIN, OUTPUT);
    Serial.begin(115200);
    while (!Serial && millis() < 3000) { }
    if (lf_radio_begin() != SX1276_VERSION) {
        Serial.println(F("radio not found"));
        for (;;) { digitalWrite(LED_BUILTIN, !digitalRead(LED_BUILTIN)); delay(1000); }
    }
    lf_radio_lora(&cfg);
    Serial.print(F("beacon " BOARD_NAME ": Frf=0x"));
    Serial.print(lf_radio_frf(), HEX);
    Serial.println(F(" (915 MHz), SF7 BW125 CR4/5, 5 dBm"));
}

void loop()
{
    char msg[40];
    uint8_t len;
    uint32_t air;

    len = (uint8_t)snprintf(msg, sizeof msg, BOARD_NAME " #%lu t=%lu",
                            (unsigned long)n++, (unsigned long)millis());
    digitalWrite(LED_BUILTIN, HIGH);
    air = lf_radio_send((const uint8_t *)msg, len);
    digitalWrite(LED_BUILTIN, LOW);

    Serial.print(F("sent ")); Serial.print(len); Serial.print(F(" B in "));
    Serial.print(air); Serial.print(F(" ms: ")); Serial.println(msg);
    delay(2000);
}
