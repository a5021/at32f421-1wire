#ifndef OW_FAMILIES_H
#define OW_FAMILIES_H

/*
 * 1-Wire family codes published in the ROM table (REG_ROMS).  The Linux
 * consumer mirrors these as AT32_FAMILY_* through protocol/at32f421_manifest.json.
 */
#define OW_FAMILY_DS18B20       0x28u
#define OW_FAMILY_DS2431        0x2Du
#define OW_FAMILY_DS2413        0x3Au

#endif /* OW_FAMILIES_H */
