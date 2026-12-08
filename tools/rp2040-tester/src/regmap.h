#ifndef TESTER_REGMAP_H
#define TESTER_REGMAP_H

#include <stdint.h>
#include "manager.h"

/* AT32F421 1-Wire bridge, I2C slave 0x42. Register, command, family and
 * status definitions come from the shared protocol header so the tester and
 * the firmware cannot drift. */
#define BRIDGE_ADDR             I2C_ADDR7
#define BRIDGE_VERSION          BRIDGE_MAP_VERSION

#define CMD_STALL_RESET         CMD_CLEAR_STALL

#define FAMILY_DS18B20          OW_FAMILY_DS18B20
#define FAMILY_DS2431           OW_FAMILY_DS2431
#define FAMILY_DS2413           OW_FAMILY_DS2413

/* ow_status_t values published in REG_TEMP_STATUS / REG_EEPROM_STATUS. */
#define ST_OK                   OW_OK
#define ST_BUSY                 OW_BUSY
#define ST_NO_PRESENCE          OW_NO_PRESENCE
#define ST_CRC_ERROR            OW_CRC_ERROR
#define ST_PARAM                OW_PARAM
#define ST_BUS_ERROR            OW_BUS_ERROR
#define ST_END                  OW_END
#define ST_TIMEOUT              OW_TIMEOUT
#define ST_INVALID              0xFFu

#define INVALID_TEMP            0x8000

#endif /* TESTER_REGMAP_H */
