/* Milestone 2, receiver: continuous receive with the default settings,
 * one line per packet:
 *   rx len=<n> rssi=<dBm> snr=<dB> crc=<ok|BAD|none> | <text> | <hex>
 * The LED flashes for each packet. */
#include <SPI.h>
#include <lf_radio.h>
#include <lf_hal.h>
#include <lf_board.h>

static const lf_lora_cfg cfg = LF_LORA_DEFAULT;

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
    lf_radio_rx_start();
    Serial.print(F("listen " BOARD_NAME ": Frf=0x"));
    Serial.print(lf_radio_frf(), HEX);
    Serial.println(F(" (915 MHz), SF7 BW125 CR4/5"));
}

void loop()
{
    uint8_t buf[64];
    lf_rx_info info;
    int n = lf_radio_rx_poll(buf, sizeof buf, &info);
    if (n < 0) return;

    digitalWrite(LED_BUILTIN, HIGH);
    Serial.print(F("rx len=")); Serial.print(info.len);
    Serial.print(F(" rssi=")); Serial.print(info.rssi_dbm);
    Serial.print(F(" snr=")); Serial.print(info.snr_q4 / 4.0f, 2);
    Serial.print(F(" crc="));
    Serial.print(!info.crc_present ? F("none") : info.crc_ok ? F("ok") : F("BAD"));
    Serial.print(F(" | "));
    for (int i = 0; i < n; i++) Serial.write(buf[i] >= 32 && buf[i] < 127 ? buf[i] : '.');
    Serial.print(F(" |"));
    for (int i = 0; i < n; i++) {
        Serial.print(' ');
        if (buf[i] < 0x10) Serial.print('0');
        Serial.print(buf[i], HEX);
    }
    Serial.println();
    digitalWrite(LED_BUILTIN, LOW);
}
