/* Which Feather this build is for (from the core's board macros). */
#if defined(ARDUINO_AVR_FEATHER32U4) || defined(__AVR_ATmega32U4__)
#define BOARD_NAME "32u4"
#elif defined(ARDUINO_SAMD_FEATHER_M0) || defined(__SAMD21G18A__)
#define BOARD_NAME "m0"
#else
#define BOARD_NAME "?"
#endif
